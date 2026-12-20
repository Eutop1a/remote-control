cmake_minimum_required(VERSION 3.15)
project(MySocket LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)

# 公共宏定义
add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    _WINSOCK_DEPRECATED_NO_WARNINGS
    _CRT_SECURE_NO_WARNINGS
    UNICODE
    _UNICODE
)

# 公共链接库
set(COMMON_LIBS ws2_32 user32 gdi32 advapi32)

# ============================================================
#  Client.dll
# ============================================================
add_library(Client SHARED
    Client/pch.cpp
    Client/dllmain.cpp
    Client/MyClient.cpp
    Client/Utility.cpp
)
target_include_directories(Client PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(Client PRIVATE ${COMMON_LIBS})

# ============================================================
#  Loader.exe
# ============================================================
add_executable(Loader
    MySocket/Client_Loader.cpp
)
target_include_directories(Loader PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(Loader PRIVATE ${COMMON_LIBS})

# 把 Client.dll 复制到 Loader 同目录，方便 LoadLibrary 找到
add_dependencies(Loader Client)
add_custom_command(TARGET Loader POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:Client>
        $<TARGET_FILE_DIR:Loader>
)

# ============================================================
#  Server.exe
# ============================================================
add_executable(Server
    Server/entry.cpp
    Server/MyServer.cpp
)
target_include_directories(Server PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(Server PRIVATE ${COMMON_LIBS})

# ============================================================
#  Lab-safe Qt server console (optional)
#  Requires Qt 6 (Widgets). Enable with -DBUILD_SERVER_UI=ON.
# ============================================================
option(BUILD_SERVER_UI "Build the lab-safe Qt server console" OFF)
if(BUILD_SERVER_UI)
    add_subdirectory(ServerUI)
endif()
