#pragma once

#include "pch.h"
#include "../Common/Protocol.h"

class MySocket {
private:
    CRITICAL_SECTION cs;
    SOCKET sock;

    SOCKET GetConn() { return sock; }
    CRITICAL_SECTION* GetCS() { return &cs; }

public:
    bool SocketInit(CRITICAL_SECTION critSec);
    MySocket* New();
    void FreeCopy();
    void Free();
    bool Connect(const char* host, u_short port);

    // Delegated protocol
    bool SendUint32(UINT32 v)                       { return Protocol::SendUint32(GetConn(), GetCS(), v); }
    bool RecvUint32(UINT32* v)                      { return Protocol::RecvUint32(GetConn(), GetCS(), v); }
    bool SendPacket(const char* d, UINT32 len)      { return Protocol::SendPacket(GetConn(), GetCS(), d, len); }
    bool RecvPacket(char** d, UINT32* len)          { return Protocol::RecvPacket(GetConn(), GetCS(), d, len); }
    bool SendString(const wchar_t* s)               { return Protocol::SendString(GetConn(), GetCS(), s); }
    bool RecvString(wchar_t** s)                    { return Protocol::RecvString(GetConn(), GetCS(), s); }
    bool SendStatus(bool ok, const wchar_t* e = 0)  { return Protocol::SendStatus(GetConn(), GetCS(), ok, e); }

    // High-level
    PCMsg* GetPCMsg();
    bool SendMsg(PCMsg* msg);
    bool SendHeartBeat();

    // File
    bool SendFileFromDisk(const wchar_t* path, wchar_t* err, int errLen);
    bool RecvFileToDisk(const wchar_t* path, wchar_t* err, int errLen);

    // Screenshot
    bool CaptureAndSendScreenshot();
};
