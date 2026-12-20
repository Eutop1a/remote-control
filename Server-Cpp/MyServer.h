#pragma once

#include "../Common/Protocol.h"

#define MaxCount 10

class MySocket {
private:
    CRITICAL_SECTION cs;
    SOCKET sClient;
    SOCKET sock;

    SOCKET GetConn() { return sClient; }
    CRITICAL_SECTION* GetCS() { return &cs; }

public:
    bool SocketInit(CRITICAL_SECTION critSec);
    bool InitFromClientSocket(CRITICAL_SECTION critSec, SOCKET clientSock);
    MySocket* New();
    void FreeCopy();
    void Free();

    bool Listen(u_short port);                       // loopback only (127.0.0.1)
    bool Listen(u_short port, const char* host);     // explicit bind address
    bool Accept(SOCKET* outClient, sockaddr_in* outAddr = nullptr);
    void CloseClient();

    // Delegated protocol
    bool SendUint32(UINT32 v)                       { return Protocol::SendUint32(GetConn(), GetCS(), v); }
    bool RecvUint32(UINT32* v)                      { return Protocol::RecvUint32(GetConn(), GetCS(), v); }
    bool SendPacket(const char* d, UINT32 len)      { return Protocol::SendPacket(GetConn(), GetCS(), d, len); }
    bool RecvPacket(char** d, UINT32* len)          { return Protocol::RecvPacket(GetConn(), GetCS(), d, len); }
    bool SendString(const wchar_t* s)               { return Protocol::SendString(GetConn(), GetCS(), s); }
    bool RecvString(wchar_t** s)                    { return Protocol::RecvString(GetConn(), GetCS(), s); }
    bool SendStatus(bool ok, const wchar_t* e = 0)  { return Protocol::SendStatus(GetConn(), GetCS(), ok, e); }
    bool RecvStatus(wchar_t** e)                    { return Protocol::RecvStatus(GetConn(), GetCS(), e); }

    // High-level
    bool RecvMsg(PCMsg* outMsg);
    bool RecvHeartBeat();
    bool RecvFileToDisk(const wchar_t* path, wchar_t* err, int errLen);
    bool SendFileFromDisk(const wchar_t* path, wchar_t* err, int errLen);
};

// ===== Multi-client management =====

struct ClientInfo {
    int            id;
    MySocket*      socket;
    PCMsg          msg;          // PC name, user, IP
    volatile bool  alive;        // heartbeat status
    HANDLE         hHeartBeat;   // heartbeat thread handle
};
