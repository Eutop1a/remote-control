#pragma once

// Header-only reliable TCP protocol layer.
// Eliminates duplicated send/recv logic between Server and Client.

#define WIN32_LEAN_AND_MEAN
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS

#include <Windows.h>
#include <WinSock2.h>
#include <ws2tcpip.h>
#include <cstdio>

#define PACKET_MAGIC     0xdeadbeef
#define PCMSGSIZE        50
#define CMDSIZE          8192
#define MAX_PACKET_SIZE  (100 * 1024 * 1024) // 100MB

// Status codes used in the error-reporting protocol.
// After each operation the client sends: SendUint32(status).
// If status != STATUS_OK, client also sends SendString(errorMessage).
enum Status {
    STATUS_OK,
    STATUS_ERR
};

struct PCMsg {
    char PCName[PCMSGSIZE];
    char UserName[PCMSGSIZE];
    char IP[PCMSGSIZE];
};

namespace Protocol {

// ==================== Reliable low-level I/O ====================

inline bool SendAll(SOCKET sock, const char* buf, int len) {
    int sent = 0;
    while (sent < len) {
        int ret = send(sock, buf + sent, len - sent, 0);
        if (ret <= 0) return false;
        sent += ret;
    }
    return true;
}

inline bool RecvAll(SOCKET sock, char* buf, int len) {
    int recvd = 0;
    while (recvd < len) {
        int ret = recv(sock, buf + recvd, len - recvd, 0);
        if (ret <= 0) return false;
        recvd += ret;
    }
    return true;
}

// ==================== Protocol primitives ====================

inline bool SendUint32(SOCKET sock, CRITICAL_SECTION* cs, UINT32 val) {
    UINT32 net = htonl(val);
    EnterCriticalSection(cs);
    bool ok = SendAll(sock, (const char*)&net, 4);
    LeaveCriticalSection(cs);
    return ok;
}

inline bool RecvUint32(SOCKET sock, CRITICAL_SECTION* cs, UINT32* val) {
    UINT32 net = 0;
    EnterCriticalSection(cs);
    bool ok = RecvAll(sock, (char*)&net, 4);
    LeaveCriticalSection(cs);
    if (ok) *val = ntohl(net);
    return ok;
}

inline bool SendPacket(SOCKET sock, CRITICAL_SECTION* cs, const char* data, UINT32 len) {
    EnterCriticalSection(cs);
    UINT32 netLen = htonl(len);
    bool ok = SendAll(sock, (const char*)&netLen, 4);
    if (ok && len > 0)
        ok = SendAll(sock, data, len);
    LeaveCriticalSection(cs);
    return ok;
}

inline bool RecvPacket(SOCKET sock, CRITICAL_SECTION* cs, char** data, UINT32* len) {
    EnterCriticalSection(cs);
    UINT32 netLen = 0;
    bool ok = RecvAll(sock, (char*)&netLen, 4);
    if (!ok) { LeaveCriticalSection(cs); return false; }
    *len = ntohl(netLen);
    if (*len > MAX_PACKET_SIZE) { LeaveCriticalSection(cs); return false; }
    *data = new char[*len + 1];
    if (*len > 0)
        ok = RecvAll(sock, *data, *len);
    (*data)[*len] = '\0';
    LeaveCriticalSection(cs);
    if (!ok) { delete[] *data; *data = nullptr; return false; }
    return true;
}

// ==================== String (wchar_t <-> UTF-8) ====================

inline bool SendString(SOCKET sock, CRITICAL_SECTION* cs, const wchar_t* str) {
    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, str, -1, NULL, 0, NULL, NULL);
    char* buf = new char[utf8Len];
    WideCharToMultiByte(CP_UTF8, 0, str, -1, buf, utf8Len, NULL, NULL);
    bool ok = SendPacket(sock, cs, buf, utf8Len - 1); // exclude null
    delete[] buf;
    return ok;
}

inline bool RecvString(SOCKET sock, CRITICAL_SECTION* cs, wchar_t** str) {
    char* data = nullptr;
    UINT32 len = 0;
    if (!RecvPacket(sock, cs, &data, &len)) return false;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, data, len, NULL, 0);
    *str = new wchar_t[wlen + 1];
    MultiByteToWideChar(CP_UTF8, 0, data, len, *str, wlen);
    (*str)[wlen] = L'\0';
    delete[] data;
    return true;
}

// ==================== Status + error message ====================
// Unified error reporting: sender calls SendStatus after every operation.
// If status != STATUS_OK, an error description string follows.

inline bool SendStatus(SOCKET sock, CRITICAL_SECTION* cs, bool success, const wchar_t* errMsg = nullptr) {
    if (success)
        return SendUint32(sock, cs, STATUS_OK);
    if (!SendUint32(sock, cs, STATUS_ERR)) return false;
    const wchar_t* msg = errMsg ? errMsg : L"Unknown error";
    return SendString(sock, cs, msg);
}

// Returns true if remote reported success.
// If remote reported error, *errMsg is filled (caller must delete[]).
// If network failure, returns false and *errMsg is nullptr.
inline bool RecvStatus(SOCKET sock, CRITICAL_SECTION* cs, wchar_t** errMsg) {
    *errMsg = nullptr;
    UINT32 status = STATUS_ERR;
    if (!RecvUint32(sock, cs, &status)) return false;
    if (status == STATUS_OK) return true;
    // Read error message
    RecvString(sock, cs, errMsg);
    return false;
}

// ==================== File helpers ====================

inline bool SendFileFromDisk(SOCKET sock, CRITICAL_SECTION* cs, const wchar_t* path, wchar_t* errBuf, int errBufLen) {
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        swprintf(errBuf, errBufLen, L"Cannot open file (error=%lu): %s", GetLastError(), path);
        return false;
    }
    DWORD fileSize = GetFileSize(hFile, NULL);
    if (fileSize == INVALID_FILE_SIZE || fileSize > MAX_PACKET_SIZE) {
        swprintf(errBuf, errBufLen, L"File too large or unreadable (size=0x%X): %s", fileSize, path);
        CloseHandle(hFile);
        return false;
    }
    char* buf = new char[fileSize];
    DWORD bytesRead;
    if (!ReadFile(hFile, buf, fileSize, &bytesRead, NULL)) {
        swprintf(errBuf, errBufLen, L"ReadFile failed (error=%lu): %s", GetLastError(), path);
        CloseHandle(hFile);
        delete[] buf;
        return false;
    }
    CloseHandle(hFile);
    bool ok = SendPacket(sock, cs, buf, bytesRead);
    delete[] buf;
    if (!ok) swprintf(errBuf, errBufLen, L"Network error while sending file data");
    return ok;
}

inline bool RecvFileToDisk(SOCKET sock, CRITICAL_SECTION* cs, const wchar_t* path, wchar_t* errBuf, int errBufLen) {
    char* data = nullptr;
    UINT32 len = 0;
    if (!RecvPacket(sock, cs, &data, &len)) {
        swprintf(errBuf, errBufLen, L"Network error while receiving file data");
        return false;
    }
    HANDLE hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        swprintf(errBuf, errBufLen, L"Cannot create local file (error=%lu): %s", GetLastError(), path);
        delete[] data;
        return false;
    }
    DWORD written;
    if (!WriteFile(hFile, data, len, &written, NULL)) {
        swprintf(errBuf, errBufLen, L"WriteFile failed (error=%lu): %s", GetLastError(), path);
        CloseHandle(hFile);
        delete[] data;
        return false;
    }
    CloseHandle(hFile);
    delete[] data;
    return true;
}

} // namespace Protocol
