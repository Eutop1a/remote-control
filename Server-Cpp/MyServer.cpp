#include "MyServer.h"
#include <cstdio>

#pragma comment(lib, "ws2_32.lib")

bool MySocket::SocketInit(CRITICAL_SECTION critSec) {
    this->cs = critSec;
    this->sClient = INVALID_SOCKET;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { this->sock = INVALID_SOCKET; return false; }
    this->sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (this->sock == INVALID_SOCKET) { WSACleanup(); return false; }
    return true;
}

bool MySocket::InitFromClientSocket(CRITICAL_SECTION critSec, SOCKET clientSock) {
    this->cs = critSec;
    this->sock = INVALID_SOCKET;
    this->sClient = clientSock;
    return true;
}

MySocket* MySocket::New() {
    MySocket* c = new MySocket;
    c->cs = this->cs; c->sock = this->sock; c->sClient = this->sClient;
    return c;
}

void MySocket::FreeCopy() { sock = INVALID_SOCKET; sClient = INVALID_SOCKET; }

void MySocket::Free() {
    CloseClient();
    if (sock != INVALID_SOCKET) { closesocket(sock); sock = INVALID_SOCKET; }
    WSACleanup();
}

void MySocket::CloseClient() {
    if (sClient != INVALID_SOCKET) { shutdown(sClient, SD_BOTH); closesocket(sClient); sClient = INVALID_SOCKET; }
}

bool MySocket::Listen(u_short port) {
    // Lab-safe default: never expose the listener to the network.
    return Listen(port, "127.0.0.1");
}

bool MySocket::Listen(u_short port, const char* host) {
    if (sock == INVALID_SOCKET && !SocketInit(cs)) return false;
    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.S_un.S_addr = inet_addr(host ? host : "127.0.0.1");
    if (bind(sock, (LPSOCKADDR)&addr, sizeof(addr)) == SOCKET_ERROR) return false;
    if (listen(sock, MaxCount) == SOCKET_ERROR) return false;
    return true;
}

bool MySocket::Accept(SOCKET* outClient, sockaddr_in* outAddr) {
    if (sock == INVALID_SOCKET) return false;

    // Non-blocking wait so the accept thread can observe a stop flag.
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(sock, &readSet);
    timeval tv = { 0, 200000 };  // 200 ms
    int ready = select(0, &readSet, nullptr, nullptr, &tv);
    if (ready <= 0 || !FD_ISSET(sock, &readSet)) return false;

    sockaddr_in ra; int n = sizeof(ra);
    SOCKET c = accept(sock, (sockaddr*)&ra, &n);
    if (c == SOCKET_ERROR || c == INVALID_SOCKET) return false;
    if (outClient) *outClient = c;
    if (outAddr) *outAddr = ra;
    return true;
}

bool MySocket::RecvMsg(PCMsg* outMsg) {
    PCMsg m = {};
    EnterCriticalSection(&cs);
    bool ok = Protocol::RecvAll(sClient, m.PCName, PCMSGSIZE)
        && Protocol::RecvAll(sClient, m.UserName, PCMSGSIZE)
        && Protocol::RecvAll(sClient, m.IP, PCMSGSIZE);
    LeaveCriticalSection(&cs);
    if (!ok) return false;
    if (outMsg) *outMsg = m;
    return true;
}

bool MySocket::RecvHeartBeat() {
    UINT32 magic = 0;
    if (!RecvUint32(&magic)) return false;
    return magic == PACKET_MAGIC;
}

bool MySocket::SendFileFromDisk(const wchar_t* path, wchar_t* err, int errLen) {
    return Protocol::SendFileFromDisk(GetConn(), GetCS(), path, err, errLen);
}

bool MySocket::RecvFileToDisk(const wchar_t* path, wchar_t* err, int errLen) {
    return Protocol::RecvFileToDisk(GetConn(), GetCS(), path, err, errLen);
}
