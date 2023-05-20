#include "MyServer.h"
#include "../Common/Command.h"
#include <iostream>
#include <string>
#include <vector>
#include <io.h>
#include <fcntl.h>

#define PORT           65533
#define HEARTBEAT_TIME 30000

static MySocket* svr = nullptr;
static CRITICAL_SECTION critSec;
static CRITICAL_SECTION g_clientsCS;
static std::vector<ClientInfo*> g_clients;
static volatile LONG g_nextClientId = 0;
static volatile bool g_running = true;

static std::wstring ToWide(const char* s) {
    if (!s) return L"";
    int len = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len - 1, L'\0');
    MultiByteToWideChar(CP_ACP, 0, s, -1, &out[0], len);
    return out;
}

static std::wstring ReadLine(const wchar_t* prompt) {
    std::wstring line;
    while (true) {
        std::wcout << prompt;
        if (!std::getline(std::wcin, line)) { std::wcin.clear(); continue; }
        auto s = line.find_first_not_of(L" \t");
        if (s == std::wstring::npos) continue;
        auto e = line.find_last_not_of(L" \t");
        line = line.substr(s, e - s + 1);
        if (!line.empty()) return line;
    }
}

static const int BACK = KILL + 1;  // server-only, not sent to client

static int ReadCommand() {
    while (true) {
        std::wcout << L"\n[*] Enter command (0=Help): ";
        std::wstring line;
        if (!std::getline(std::wcin, line)) { std::wcin.clear(); continue; }
        try { int c = std::stoi(line); if (c >= HELP && c <= BACK) return c; }
        catch (...) {}
        std::wcout << L"[!] Invalid. Enter 0 for help.\n";
    }
}

static void PrintHelp() {
    std::wcout <<
        L"\n  ===== Remote Control =====\n"
        L"  0 - Help\n"
        L"  1 - Execute CMD (e.g. cmd.exe /c dir C:\\)\n"
        L"  2 - Upload file to client\n"
        L"  3 - Download file from client\n"
        L"  4 - Screenshot\n"
        L"  5 - Disconnect (client goes dormant)\n"
        L"  6 - Kill (terminate + delete files)\n"
        L"  7 - Back to main menu\n"
        L"  ==========================\n\n";
}

// Show client error: receive and display the error string from client
static void ShowClientError(MySocket* s) {
    wchar_t* errMsg = nullptr;
    s->RecvStatus(&errMsg);
    if (errMsg) {
        std::wcout << L"[!] Client: " << errMsg << L"\n";
        delete[] errMsg;
    }
    else {
        std::wcout << L"[!] Client reported error (no details).\n";
    }
}

static void PrintClients() {
    EnterCriticalSection(&g_clientsCS);
    std::wcout << L"\n==== Clients ====\n";
    if (g_clients.empty()) {
        std::wcout << L"(none)\n";
    }
    else {
        for (auto* c : g_clients) {
            std::wcout << L"[" << c->id << L"] "
                << ToWide(c->msg.PCName) << L" | "
                << ToWide(c->msg.UserName) << L" | "
                << ToWide(c->msg.IP) << L" | "
                << (c->alive ? L"online" : L"dormant") << L"\n";
        }
    }
    std::wcout << L"=================\n";
    LeaveCriticalSection(&g_clientsCS);
}

static ClientInfo* FindClientById(int id) {
    ClientInfo* found = nullptr;
    EnterCriticalSection(&g_clientsCS);
    for (auto* c : g_clients) {
        if (c->id == id) { found = c; break; }
    }
    LeaveCriticalSection(&g_clientsCS);
    return found;
}

static DWORD WINAPI HeartBeatThread(LPVOID p) {
    ClientInfo* info = (ClientInfo*)p;
    while (info->alive) {
        if (!info->socket->RecvHeartBeat()) {
            info->alive = false;
            std::wcout << L"[!] Client disconnected: id=" << info->id << L" "
                << ToWide(info->msg.PCName) << L"\n";
            info->socket->CloseClient();
            return 1;
        }
        Sleep(HEARTBEAT_TIME);
    }
    return 0;
}

static DWORD WINAPI AcceptThread(LPVOID) {
    while (g_running) {
        SOCKET clientSock = INVALID_SOCKET;
        sockaddr_in ra = {};
        if (!svr->Accept(&clientSock, &ra)) {
            Sleep(200);
            continue;
        }

        MySocket* client = new MySocket;
        client->InitFromClientSocket(critSec, clientSock);

        PCMsg msg = {};
        if (!client->RecvMsg(&msg)) {
            client->CloseClient();
            delete client;
            continue;
        }

        ClientInfo* info = new ClientInfo;
        info->id = (int)InterlockedIncrement(&g_nextClientId);
        info->socket = client;
        info->msg = msg;
        info->alive = true;
        info->hHeartBeat = CreateThread(NULL, 0, HeartBeatThread, info, 0, NULL);

        EnterCriticalSection(&g_clientsCS);
        g_clients.push_back(info);
        LeaveCriticalSection(&g_clientsCS);

        std::wcout << L"[+] Client connected: id=" << info->id << L" "
            << ToWide(info->msg.PCName) << L" "
            << ToWide(info->msg.UserName) << L" "
            << ToWide(info->msg.IP) << L"\n";
    }
    return 0;
}

static void ControlClient(ClientInfo* info) {
    if (!info || !info->alive) {
        std::wcout << L"[!] Client not available.\n";
        return;
    }

    PrintHelp();
    bool alive = true;
    while (alive && info->alive) {
        int cmd = ReadCommand();

        // BACK is server-only, don't send to client
        if (cmd == BACK) break;

        if (!info->socket->SendUint32((UINT32)cmd)) {
            std::wcout << L"[!] Send failed\n";
            break;
        }

        switch (cmd) {
        case HELP:
            PrintHelp();
            break;

        case CMD: {
            std::wstring inst = ReadLine(L"[CMD] > ");
            if (!info->socket->SendString(inst.c_str())) { alive = false; break; }

            // Client sends status + result
            wchar_t* errMsg = nullptr;
            if (!info->socket->RecvStatus(&errMsg)) {
                if (errMsg) { std::wcout << L"[!] Client: " << errMsg << L"\n"; delete[] errMsg; }
                else { std::wcout << L"[!] Network error receiving CMD result.\n"; alive = false; }
                break;
            }
            // Success: receive result string
            wchar_t* result = nullptr;
            if (!info->socket->RecvString(&result)) { alive = false; break; }

            UINT origCP = GetConsoleOutputCP();
            SetConsoleOutputCP(CP_UTF8);
            int prevMode = _setmode(_fileno(stdout), _O_U16TEXT);
            std::wcout << L"\n" << result << L"\n";
            _setmode(_fileno(stdout), prevMode);
            SetConsoleOutputCP(origCP);

            delete[] result;
            break;
        }

        case UPLOAD: {
            std::wstring localPath = ReadLine(L"[UPLOAD] Local file path: ");
            std::wstring remotePath = ReadLine(L"[UPLOAD] Client dest path: ");

            if (!info->socket->SendString(remotePath.c_str())) { alive = false; break; }

            // Read and send local file
            wchar_t err[512] = {};
            if (!info->socket->SendFileFromDisk(localPath.c_str(), err, 512)) {
                std::wcout << L"[!] " << err << L"\n";
                // We already sent the remote path but can't send file data,
                // connection is now desynchronized.
                alive = false; break;
            }

            // Client reports status + error string
            wchar_t* errMsg = nullptr;
            if (info->socket->RecvStatus(&errMsg)) {
                std::wcout << L"[*] Upload successful!\n";
            }
            else {
                if (errMsg) { std::wcout << L"[!] Client: " << errMsg << L"\n"; delete[] errMsg; }
                else { alive = false; }
            }
            break;
        }

        case DOWNLOAD: {
            std::wstring remotePath = ReadLine(L"[DOWNLOAD] Client file path: ");
            if (!info->socket->SendString(remotePath.c_str())) { alive = false; break; }

            // Client reports status
            wchar_t* errMsg = nullptr;
            if (!info->socket->RecvStatus(&errMsg)) {
                if (errMsg) { std::wcout << L"[!] Client: " << errMsg << L"\n"; delete[] errMsg; }
                else { std::wcout << L"[!] Network error.\n"; alive = false; }
                break;
            }

            // Success: receive file
            std::wstring savePath = ReadLine(L"[DOWNLOAD] Save as: ");
            wchar_t err[512] = {};
            if (!info->socket->RecvFileToDisk(savePath.c_str(), err, 512)) {
                std::wcout << L"[!] " << err << L"\n";
                alive = false; break;
            }
            std::wcout << L"[*] Downloaded to: " << savePath << L"\n";
            break;
        }

        case SCREENSHOT: {
            wchar_t* errMsg = nullptr;
            if (!info->socket->RecvStatus(&errMsg)) {
                if (errMsg) { std::wcout << L"[!] Client: " << errMsg << L"\n"; delete[] errMsg; }
                else { std::wcout << L"[!] Network error.\n"; alive = false; }
                break;
            }
            wchar_t err[512] = {};
            if (!info->socket->RecvFileToDisk(L"screenshot.bmp", err, 512)) {
                std::wcout << L"[!] " << err << L"\n"; alive = false; break;
            }
            std::wcout << L"[*] Screenshot saved to screenshot.bmp\n";
            break;
        }

        case SUICIDE:
            alive = false;
            break;

        case KILL:
            std::wcout << L"[*] Kill signal sent. Client will self-destruct.\n";
            alive = false;
            info->alive = false;
            info->socket->CloseClient();
            break;
        }
    }

    std::wcout << L"[*] Return to client list.\n";
}

#define WAKE_PORT 65534

static bool WakeClient(ClientInfo* info) {
    if (!info || info->alive) return false;

    std::string ip(info->msg.IP);
    std::wcout << L"[*] Waking client id=" << info->id << L" at " << ToWide(info->msg.IP) << L"...\n";

    SOCKET wakeSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (wakeSock == INVALID_SOCKET) {
        std::wcout << L"[!] socket() failed.\n";
        return false;
    }

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(WAKE_PORT);
    addr.sin_addr.S_un.S_addr = inet_addr(ip.c_str());

    if (connect(wakeSock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        std::wcout << L"[!] Cannot reach client (connect failed). Is it dormant?\n";
        closesocket(wakeSock);
        return false;
    }

    UINT32 netMagic = htonl(PACKET_MAGIC);
    int sent = send(wakeSock, (const char*)&netMagic, 4, 0);
    closesocket(wakeSock);

    if (sent != 4) {
        std::wcout << L"[!] Failed to send wake signal.\n";
        return false;
    }

    std::wcout << L"[*] Wake signal sent. Client will reconnect shortly.\n";
    return true;
}

int main() {
    svr = new MySocket;
    InitializeCriticalSection(&critSec);
    InitializeCriticalSection(&g_clientsCS);

    if (!svr->SocketInit(critSec)) { std::wcout << L"[!] SocketInit failed\n"; return 0; }
    if (!svr->Listen(PORT)) { std::wcout << L"[!] Listen failed\n"; return 0; }

    HANDLE hAccept = CreateThread(NULL, 0, AcceptThread, NULL, 0, NULL);

    while (true) {
        PrintClients();
        std::wstring menu = ReadLine(
            L"\n[*] Menu: 1=Select client  2=Refresh  3=Wake dormant  4=Quit\n[Menu] > ");
        if (menu == L"1") {
            std::wstring idStr = ReadLine(L"[Select] Client id: ");
            int id = 0;
            try { id = std::stoi(idStr); }
            catch (...) { std::wcout << L"[!] Invalid id.\n"; continue; }

            ClientInfo* info = FindClientById(id);
            if (!info) {
                std::wcout << L"[!] Client not found.\n";
                continue;
            }
            if (!info->alive) {
                std::wcout << L"[!] Client is dormant. Use option 3 to wake it first.\n";
                continue;
            }
            ControlClient(info);
        }
        else if (menu == L"2") {
            continue;
        }
        else if (menu == L"3") {
            std::wstring idStr = ReadLine(L"[Wake] Client id: ");
            int id = 0;
            try { id = std::stoi(idStr); }
            catch (...) { std::wcout << L"[!] Invalid id.\n"; continue; }

            ClientInfo* info = FindClientById(id);
            if (!info) {
                std::wcout << L"[!] Client not found.\n";
                continue;
            }
            if (info->alive) {
                std::wcout << L"[!] Client is already alive. Use option 1 to select it.\n";
                continue;
            }
            WakeClient(info);
        }
        else if (menu == L"4") {
            break;
        }
        else {
            std::wcout << L"[!] Invalid menu option.\n";
        }
    }

    g_running = false;
    svr->Free();
    if (hAccept) { WaitForSingleObject(hAccept, INFINITE); CloseHandle(hAccept); }

    EnterCriticalSection(&g_clientsCS);
    for (auto* c : g_clients) {
        c->alive = false;
        c->socket->CloseClient();
        if (c->hHeartBeat) { WaitForSingleObject(c->hHeartBeat, INFINITE); CloseHandle(c->hHeartBeat); }
        delete c->socket;
        delete c;
    }
    g_clients.clear();
    LeaveCriticalSection(&g_clientsCS);

    DeleteCriticalSection(&g_clientsCS);
    DeleteCriticalSection(&critSec);
    delete svr;
    return 0;
}
