# ============================================================
#  MySocket - Makefile (MSVC cl.exe)
#
#  Usage:
#    在 "Developer Command Prompt for VS" 或
#    "x64 Native Tools Command Prompt" 中运行:
#
#    nmake              # 编译全部 (Release)
#    nmake DEBUG=1      # 编译全部 (Debug)
#    nmake Client.dll   # 只编译 DLL
#    nmake Loader.exe   # 只编译 Loader
#    nmake Server.exe   # 只编译 Server
#    nmake clean        # 清理
# ============================================================

OUTDIR = build
CC     = cl.exe
LINK   = link.exe

# ---------- 公共编译选项 ----------
CFLAGS_COMMON = /nologo /EHsc /W3 /std:c++17 \
    /D WIN32_LEAN_AND_MEAN \
    /D _WINSOCK_DEPRECATED_NO_WARNINGS \
    /D _CRT_SECURE_NO_WARNINGS \
    /D UNICODE /D _UNICODE \
    /I .

!IFDEF DEBUG
CFLAGS  = $(CFLAGS_COMMON) /Od /Zi /D _DEBUG /MDd
LDFLAGS = /nologo /DEBUG
!ELSE
CFLAGS  = $(CFLAGS_COMMON) /O2 /DNDEBUG /MD
LDFLAGS = /nologo
!ENDIF

LIBS = ws2_32.lib user32.lib gdi32.lib advapi32.lib

# ============================================================
#  目标文件
# ============================================================

# --- Client.dll ---
CLIENT_SRC = Client\pch.cpp Client\dllmain.cpp Client\MyClient.cpp Client\Utility.cpp
CLIENT_OBJ = $(OUTDIR)\pch.obj $(OUTDIR)\dllmain.obj $(OUTDIR)\MyClient.obj $(OUTDIR)\Utility.obj

# --- Loader.exe ---
LOADER_SRC = MySocket\Client_Loader.cpp
LOADER_OBJ = $(OUTDIR)\Client_Loader.obj

# --- Server.exe ---
SERVER_SRC = Server\entry.cpp Server\MyServer.cpp
SERVER_OBJ = $(OUTDIR)\entry.obj $(OUTDIR)\MyServer.obj

# ============================================================
#  默认目标: 编译全部
# ============================================================
all: $(OUTDIR) $(OUTDIR)\Client.dll $(OUTDIR)\Loader.exe $(OUTDIR)\Server.exe
    @echo.
    @echo ===== Build complete =====
    @echo   $(OUTDIR)\Client.dll
    @echo   $(OUTDIR)\Loader.exe
    @echo   $(OUTDIR)\Server.exe

$(OUTDIR):
    @if not exist $(OUTDIR) mkdir $(OUTDIR)

# ============================================================
#  Client.dll
# ============================================================
$(OUTDIR)\Client.dll: $(CLIENT_OBJ)
    $(LINK) /DLL /OUT:$@ $(LDFLAGS) $** $(LIBS)

$(OUTDIR)\pch.obj: Client\pch.cpp Client\pch.h
    $(CC) $(CFLAGS) /c /Fo$@ Client\pch.cpp

$(OUTDIR)\dllmain.obj: Client\dllmain.cpp Client\pch.h Client\MyClient.h Client\Utility.h Common\Command.h
    $(CC) $(CFLAGS) /c /Fo$@ Client\dllmain.cpp

$(OUTDIR)\MyClient.obj: Client\MyClient.cpp Client\pch.h Client\MyClient.h Common\Protocol.h
    $(CC) $(CFLAGS) /c /Fo$@ Client\MyClient.cpp

$(OUTDIR)\Utility.obj: Client\Utility.cpp Client\pch.h Client\Utility.h
    $(CC) $(CFLAGS) /c /Fo$@ Client\Utility.cpp

# ============================================================
#  Loader.exe
# ============================================================
$(OUTDIR)\Loader.exe: $(LOADER_OBJ)
    $(LINK) /OUT:$@ /SUBSYSTEM:CONSOLE $(LDFLAGS) $** $(LIBS)

$(OUTDIR)\Client_Loader.obj: MySocket\Client_Loader.cpp
    $(CC) $(CFLAGS) /c /Fo$@ MySocket\Client_Loader.cpp

# ============================================================
#  Server.exe
# ============================================================
$(OUTDIR)\Server.exe: $(SERVER_OBJ)
    $(LINK) /OUT:$@ /SUBSYSTEM:CONSOLE $(LDFLAGS) $** $(LIBS)

$(OUTDIR)\entry.obj: Server\entry.cpp Server\MyServer.h Common\Protocol.h Common\Command.h
    $(CC) $(CFLAGS) /c /Fo$@ Server\entry.cpp

$(OUTDIR)\MyServer.obj: Server\MyServer.cpp Server\MyServer.h Common\Protocol.h
    $(CC) $(CFLAGS) /c /Fo$@ Server\MyServer.cpp

# ============================================================
#  清理
# ============================================================
clean:
    @if exist $(OUTDIR) rd /s /q $(OUTDIR)
    @echo Cleaned.

.PHONY: all clean
