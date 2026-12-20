#include "pch.h"
#include "MyClient.h"
#include "../Common/Command.h"
#include "Utility.h"

#include <atomic>
#include <cstdio>

// Lab-safe build:
//  - connects only to the configured host (loopback by default)
//  - shows a visible session indicator on the endpoint
//  - never deletes files or hides its wake state
//  - KILL terminates the process only, with no cleanup script

#define SERVER_HOST    "127.0.0.1"
#define PORT           65533
#define HEARTBEAT_TIME 30000
#define RECONNECT_TIME 3000

static CRITICAL_SECTION critSec;
static HMODULE g_hModule = NULL;

static HANDLE hHBThread = NULL;
static HANDLE hStopHB = NULL;
static std::atomic_bool g_commandActive{ false };

static HANDLE g_indicatorThread = NULL;

// ---------------------------------------------------------------------------
// Visible endpoint indicator: makes an active lab session obvious to the user.
// ---------------------------------------------------------------------------
static LRESULT CALLBACK IndicatorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        const wchar_t* text =
            L"LAB SESSION ACTIVE - remote control in progress\r\n"
            L"Disconnect from the server console to end this session.";
        SetTextColor(hdc, RGB(255, 255, 255));
        SetBkColor(hdc, RGB(24, 28, 36));
        DrawTextW(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static DWORD WINAPI IndicatorThread(LPVOID) {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = IndicatorWndProc;
    wc.hInstance = g_hModule;
    wc.lpszClassName = L"LabRemoteIndicator";
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return 1;
    }

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"LabRemoteIndicator", L"",
        WS_VISIBLE | WS_POPUP | WS_BORDER,
        20, 20, 520, 72,
        NULL, NULL, g_hModule, NULL
    );
    if (!hwnd) return 1;

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

static void ShowIndicator() {
    if (g_indicatorThread) return;
    g_indicatorThread = CreateThread(NULL, 0, IndicatorThread, NULL, 0, NULL);
}

static void HideIndicator() {
    if (!g_indicatorThread) return;

    HWND hwnd = FindWindowExW(NULL, NULL, L"LabRemoteIndicator", NULL);
    if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);

    WaitForSingleObject(g_indicatorThread, 2000);
    CloseHandle(g_indicatorThread);
    g_indicatorThread = NULL;
}

// ---------------------------------------------------------------------------
// Heartbeat: suppressed while a command is in flight to avoid framing races.
// ---------------------------------------------------------------------------
static DWORD WINAPI HeartBeatThread(LPVOID p) {
    MySocket* copy = ((MySocket*)p)->New();
    while (true) {
        if (WaitForSingleObject(hStopHB, HEARTBEAT_TIME) == WAIT_OBJECT_0) break;
        if (g_commandActive.load()) continue;
        if (!copy->SendHeartBeat()) {
            copy->FreeCopy();
            delete copy;
            return 1;
        }
    }
    copy->FreeCopy();
    delete copy;
    return 0;
}

// ---------------------------------------------------------------------------
// Main session loop
// ---------------------------------------------------------------------------
static DWORD WINAPI MainThread(LPVOID p) {
    MySocket* s = (MySocket*)p;

    while (true) {
        while (!s->Connect(SERVER_HOST, PORT)) {
            Sleep(RECONNECT_TIME);
        }

        PCMsg* msg = s->GetPCMsg();
        if (!msg || !s->SendMsg(msg)) {
            delete msg;
            s->Free();
            if (!s->SocketInit(critSec)) return 1;
            Sleep(RECONNECT_TIME);
            continue;
        }
        delete msg;

        ShowIndicator();

        hStopHB = CreateEventW(NULL, TRUE, FALSE, NULL);
        hHBThread = CreateThread(NULL, 0, HeartBeatThread, s, 0, NULL);
        Sleep(500);

        UINT32 cmd = 0;
        bool session = true;
        bool terminateProcess = false;

        while (session) {
            if (!s->RecvUint32(&cmd)) break;

            g_commandActive = true;
            switch (cmd) {
            case HELP:
                break;

            case CMD: {
                wchar_t* inst = nullptr;
                if (!s->RecvString(&inst)) { session = false; break; }

                wchar_t* result = new wchar_t[CMDSIZE];
                ZeroMemory(result, CMDSIZE * sizeof(wchar_t));

                if (!PipeCmd(inst, result, true)) {
                    wchar_t errBuf[512];
                    swprintf(errBuf, 512, L"Command execution failed: %s", inst);
                    s->SendStatus(false, errBuf);
                }
                else {
                    s->SendStatus(true);
                    s->SendString(result);
                }
                delete[] inst;
                delete[] result;
                break;
            }

            case UPLOAD: {
                wchar_t* path = nullptr;
                if (!s->RecvString(&path)) { session = false; break; }

                wchar_t err[512] = {};
                if (s->RecvFileToDisk(path, err, 512)) {
                    s->SendStatus(true);
                }
                else {
                    wchar_t emsg[1024];
                    swprintf(emsg, 1024, L"Upload write failed for '%s': %s", path, err);
                    s->SendStatus(false, emsg);
                }
                delete[] path;
                break;
            }

            case DOWNLOAD: {
                wchar_t* path = nullptr;
                if (!s->RecvString(&path)) { session = false; break; }

                HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
                if (hFile == INVALID_HANDLE_VALUE) {
                    wchar_t emsg[512];
                    swprintf(emsg, 512, L"File not found or access denied (error=%lu): %s", GetLastError(), path);
                    s->SendStatus(false, emsg);
                    delete[] path;
                    break;
                }

                DWORD fileSize = GetFileSize(hFile, NULL);
                if (fileSize == INVALID_FILE_SIZE || fileSize > MAX_PACKET_SIZE) {
                    wchar_t emsg[512];
                    swprintf(emsg, 512, L"File too large (size=%lu): %s", fileSize, path);
                    CloseHandle(hFile);
                    s->SendStatus(false, emsg);
                    delete[] path;
                    break;
                }

                char* buf = new char[fileSize];
                DWORD bytesRead = 0;
                if (!ReadFile(hFile, buf, fileSize, &bytesRead, NULL)) {
                    wchar_t emsg[512];
                    swprintf(emsg, 512, L"ReadFile failed (error=%lu): %s", GetLastError(), path);
                    CloseHandle(hFile);
                    delete[] buf;
                    s->SendStatus(false, emsg);
                    delete[] path;
                    break;
                }
                CloseHandle(hFile);

                s->SendStatus(true);
                s->SendPacket(buf, bytesRead);
                delete[] buf;
                delete[] path;
                break;
            }

            case SCREENSHOT:
                s->CaptureAndSendScreenshot();
                break;

            case SUICIDE:
                session = false;
                break;

            case KILL:
                // Lab-safe: terminate only. No file deletion, no hidden cleanup script.
                terminateProcess = true;
                session = false;
                break;
            }
            g_commandActive = false;
        }

        if (hStopHB) SetEvent(hStopHB);
        if (hHBThread) {
            WaitForSingleObject(hHBThread, 2000);
            CloseHandle(hHBThread);
            hHBThread = NULL;
        }
        if (hStopHB) {
            CloseHandle(hStopHB);
            hStopHB = NULL;
        }

        HideIndicator();
        s->Free();

        if (terminateProcess) {
            TerminateProcess(GetCurrentProcess(), 0);
        }

        if (!s->SocketInit(critSec)) return 1;
        Sleep(RECONNECT_TIME);
    }

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        InitializeCriticalSection(&critSec);
        MySocket* c = new MySocket;
        if (!c->SocketInit(critSec)) {
            delete c;
            return FALSE;
        }
        CreateThread(NULL, 0, MainThread, c, 0, NULL);
    }
    return TRUE;
}
