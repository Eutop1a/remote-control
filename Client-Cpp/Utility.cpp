#include "pch.h"
#include "Utility.h"
#include <iostream>

bool PipeCmd(wchar_t* pszCmd, wchar_t* recvbuf, bool wait) {
    memset(recvbuf, 0, CMDSIZE * sizeof(wchar_t));

    if (pszCmd == NULL || wcslen(pszCmd) == 0) {
        wcscpy(recvbuf, L"[Error] Empty command.\r\n");
        return false;
    }

    HANDLE hReadPipe = NULL;
    HANDLE hWritePipe = NULL;
    SECURITY_ATTRIBUTES sa = { 0 };
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
        wcscpy(recvbuf, L"[Error] CreatePipe failed.\r\n");
        return false;
    }

    STARTUPINFOW si = { 0 };
    PROCESS_INFORMATION pi = { 0 };
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdError = hWritePipe;
    si.hStdOutput = hWritePipe;

    BOOL bRet = CreateProcessW(
        NULL, pszCmd, NULL, NULL, TRUE,
        CREATE_NO_WINDOW, NULL, NULL, &si, &pi
    );

    if (!bRet) {
        DWORD err = GetLastError();
        CloseHandle(hReadPipe);
        CloseHandle(hWritePipe);
        swprintf(recvbuf, CMDSIZE,
            L"[Error] CreateProcess failed (error=%lu). Check command syntax.\r\n", err);
        return false;
    }

    // Close write end so ReadFile will eventually return 0
    CloseHandle(hWritePipe);
    hWritePipe = NULL;

    if (wait) {
        // Wait with timeout (30 seconds)
        DWORD waitResult = WaitForSingleObject(pi.hProcess, 30000);
        if (waitResult == WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            CloseHandle(hReadPipe);
            wcscpy(recvbuf, L"[Error] Command timed out (30s).\r\n");
            return false;
        }

        // Read all output from pipe
        char* utf8buf = new char[CMDSIZE];
        memset(utf8buf, 0, CMDSIZE);
        DWORD totalRead = 0;
        DWORD bytesRead = 0;

        while (totalRead < (DWORD)(CMDSIZE - 1)) {
            BOOL readOk = ReadFile(hReadPipe, utf8buf + totalRead,
                CMDSIZE - 1 - totalRead, &bytesRead, NULL);
            if (!readOk || bytesRead == 0) break;
            totalRead += bytesRead;
        }
        utf8buf[totalRead] = '\0';

        if (totalRead > 0) {
            int wlen = MultiByteToWideChar(CP_ACP, 0, utf8buf, totalRead, NULL, 0);
            if (wlen > 0 && wlen < CMDSIZE) {
                MultiByteToWideChar(CP_ACP, 0, utf8buf, totalRead, recvbuf, wlen);
                recvbuf[wlen] = L'\0';
            }
        }
        else {
            wcscpy(recvbuf, L"(no output)\r\n");
        }

        delete[] utf8buf;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hReadPipe);
    return true;
}
