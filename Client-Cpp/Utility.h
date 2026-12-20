#pragma once
#include "MyClient.h"

// Execute a cmd command via pipe and capture output
bool PipeCmd(wchar_t* pszCmd, wchar_t* recvbuf, bool wait);
