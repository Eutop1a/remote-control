#include "pch.h"
#include "MyClient.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "gdi32.lib")

bool MySocket::SocketInit(CRITICAL_SECTION critSec) {
    this->cs = critSec;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { sock = INVALID_SOCKET; return false; }
    sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) { WSACleanup(); return false; }
    return true;
}

MySocket* MySocket::New() {
    MySocket* c = new MySocket;
    c->cs = cs; c->sock = sock;
    return c;
}

void MySocket::FreeCopy() { sock = INVALID_SOCKET; }

void MySocket::Free() {
    // cs is owned by DllMain; never delete it from an instance.
    if (sock != INVALID_SOCKET) {
        shutdown(sock, SD_BOTH);
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
    WSACleanup();
}

bool MySocket::Connect(const char* host, u_short port) {
    if (sock == INVALID_SOCKET && !SocketInit(cs)) return false;

    // Use getaddrinfo: resolves both domain names and raw IP addresses
    char portStr[8];
    sprintf(portStr, "%u", port);

    addrinfo hints = {};
    hints.ai_family   = AF_INET;      // IPv4
    hints.ai_socktype = SOCK_STREAM;   // TCP
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* result = nullptr;
    if (getaddrinfo(host, portStr, &hints, &result) != 0 || !result) {
        return false;
    }

    // Try each resolved address (DNS may return multiple A records)
    bool ok = false;
    for (addrinfo* ptr = result; ptr; ptr = ptr->ai_next) {
        if (connect(sock, ptr->ai_addr, (int)ptr->ai_addrlen) != SOCKET_ERROR) {
            ok = true;
            break;
        }
    }

    freeaddrinfo(result);
    return ok;
}

PCMsg* MySocket::GetPCMsg() {
    PCMsg* m = new PCMsg;
    ZeroMemory(m, sizeof(PCMsg));
    if (gethostname(m->PCName, PCMSGSIZE) == SOCKET_ERROR) { delete m; return nullptr; }
    hostent* p = gethostbyname(m->PCName);
    if (!p) { delete m; return nullptr; }
    for (int i = 0; p->h_addr_list[i]; i++) {
        in_addr in; memcpy(&in, p->h_addr_list[i], sizeof(in));
        strcpy(m->IP, inet_ntoa(in));
    }
    DWORD len = PCMSGSIZE; TCHAR uname[PCMSGSIZE] = {};
    if (!GetUserName(uname, &len)) { delete m; return nullptr; }
    WideCharToMultiByte(CP_ACP, 0, uname, -1, m->UserName, PCMSGSIZE, NULL, NULL);
    return m;
}

bool MySocket::SendMsg(PCMsg* msg) {
    EnterCriticalSection(&cs);
    bool ok = Protocol::SendAll(sock, msg->PCName, PCMSGSIZE)
        && Protocol::SendAll(sock, msg->UserName, PCMSGSIZE)
        && Protocol::SendAll(sock, msg->IP, PCMSGSIZE);
    LeaveCriticalSection(&cs);
    return ok;
}

bool MySocket::SendHeartBeat() { return SendUint32(PACKET_MAGIC); }

bool MySocket::SendFileFromDisk(const wchar_t* path, wchar_t* err, int errLen) {
    return Protocol::SendFileFromDisk(GetConn(), GetCS(), path, err, errLen);
}

bool MySocket::RecvFileToDisk(const wchar_t* path, wchar_t* err, int errLen) {
    return Protocol::RecvFileToDisk(GetConn(), GetCS(), path, err, errLen);
}

bool MySocket::CaptureAndSendScreenshot() {
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    HDC hScreen = GetDC(NULL);
    if (!hScreen) {
        SendStatus(false, L"GetDC failed");
        return false;
    }
    HDC hMem = CreateCompatibleDC(hScreen);
    HBITMAP hBmp = CreateCompatibleBitmap(hScreen, w, h);
    HBITMAP hOld = (HBITMAP)SelectObject(hMem, hBmp);
    BitBlt(hMem, 0, 0, w, h, hScreen, 0, 0, SRCCOPY);

    BITMAPINFOHEADER bi = {};
    bi.biSize = sizeof(bi); bi.biWidth = w; bi.biHeight = h;
    bi.biPlanes = 1; bi.biBitCount = 24; bi.biCompression = BI_RGB;

    DWORD rowSz = ((w * 24 + 31) / 32) * 4;
    DWORD bmpSz = rowSz * h;
    DWORD totalSz = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + bmpSz;

    BITMAPFILEHEADER bf = {};
    bf.bfType = 0x4D42; bf.bfSize = totalSz;
    bf.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);

    char* buf = new char[totalSz];
    memcpy(buf, &bf, sizeof(bf));
    memcpy(buf + sizeof(bf), &bi, sizeof(bi));
    GetDIBits(hMem, hBmp, 0, h, buf + sizeof(bf) + sizeof(bi), (BITMAPINFO*)&bi, DIB_RGB_COLORS);

    SelectObject(hMem, hOld); DeleteObject(hBmp); DeleteDC(hMem); ReleaseDC(NULL, hScreen);

    SendStatus(true);
    bool ok = SendPacket(buf, totalSz);
    delete[] buf;
    return ok;
}
