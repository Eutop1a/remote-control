# Lab Remote Console

> 一个面向**授权实验环境**的远程管理研究项目。仓库内同时保留 **C++17**、**Go**、**Rust** 三种语言的实现：**两套服务端、两套客户端、两套 Loader**，全部遵循同一套自定义 TCP 线协议，可交叉组合。目录按开源惯例采用「短名 = 主实现、`-<语言>` 后缀 = 其他语言实现」：`Client`(Rust)、`Server`(Go)、`Client-Cpp`、`Server-Cpp`。用于学习网络协议设计、跨语言互操作、Web 控制台与系统级编程。

[![Platform](https://img.shields.io/badge/platform-Windows-0078D6?style=flat-square)](https://www.microsoft.com/windows)
[![Go](https://img.shields.io/badge/Go-1.26%2B-00ADD8?style=flat-square&logo=go)](https://go.dev)
[![Rust](https://img.shields.io/badge/Rust-1.70%2B-DEA584?style=flat-square&logo=rust)](https://www.rust-lang.org)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square&logo=cplusplus)](https://isocpp.org)
[![License](https://img.shields.io/badge/license-Study%20Only-gray?style=flat-square)](#license)

---

## ⚠️ 使用范围与伦理声明

本项目是**安全研究与 CTF 学习**用途的远程管理原型，**仅限用于你自己拥有或已获得明确书面授权的设备**（实验机、CTF 靶机、个人虚拟机）。

设计上刻意保留了以下约束，请在使用中一并遵守：

- **回环默认**：服务端与客户端默认只连接/监听 `127.0.0.1`，不主动暴露到公网地址；
- **端点可见**：被控端会常驻显示一个"远程会话进行中"的提示窗，会话期间无法被远程单独关闭；
- **不破坏数据**：终止会话只结束进程，**不删除任何文件**；
- **无隐蔽机制**：不含自删除、隐藏端口、静默唤醒等规避检测的行为。

> 说明：C++ 原版 CLI 仍保留一个**操作员手动触发**的显式"唤醒"选项（端口 `65534`），需人工在菜单中选择，不属于隐蔽机制；Go / Rust 链路完全不含该逻辑。另外，C++ CLI 菜单里 "Kill (terminate + delete files)" 是遗留文案，实际实现已改为**仅终止进程、不删文件**（见 `Common/Command.h` 与 `Client-Cpp/dllmain.cpp`）。

作者不对任何未经授权的使用负责。使用者需自行确保符合所在地法律法规。

---

## 目录

- [项目简介](#项目简介)
- [命名约定](#命名约定)
- [组件、语言与对应关系](#组件语言与对应关系)
- [功能特性](#功能特性)
- [仓库结构](#仓库结构)
- [系统架构](#系统架构)
- [通信协议](#通信协议)
- [快速开始](#快速开始)
- [组件说明](#组件说明)
- [安全设计](#安全设计)
- [测试](#测试)
- [从 C++ 到 Rust：内存安全改造](#从-c-到-rust内存安全改造)
- [构建前置条件](#构建前置条件)
- [常见问题](#常见问题)
- [License](#license)

---

## 项目简介

项目最初是一个 Windows 平台下的 **C++17 / WinSock2** 程序（VS2022，`Server.exe` + `Client.dll` + `Loader.exe`），服务端是命令行菜单，客户端以 DLL 形式由 Loader 加载。

在此基础上演进出现代实现：**Go** 写的 Web 控制台服务端 + **Rust** 写的内存安全客户端。原版 C++ 代码完整保留作为对照基线，因此仓库里同时存在两套服务端、两套客户端、两套 Loader，以及三份等价的协议实现。

**关键：所有组件共用同一套线协议，因此"哪个服务端配哪个客户端"不是固定绑定，而是可以自由组合的 2×2 矩阵**（详见[组件、语言与对应关系](#组件语言与对应关系)）。

---

## 命名约定

多语言开源仓库常见的两种组织方式：按语言分目录（`go/`、`rust/`、`cpp/`），或按「角色-语言」命名（`grpc-go`、`grpc-cpp`、`grpc-java`，以及各类 `*-cpp` bindings）。本项目采用后者的变体：

> **无后缀的短名 = 当前推荐的主实现；`-Cpp` 后缀 = 等价的 C++ 对照实现。**

| 目录 | 语言 | 角色 | 命名理由 |
| --- | --- | --- | --- |
| `Client/` | **Rust** | 主客户端 | 推荐实现，占用最短、最直观的名字 |
| `Server/` | **Go** | 主服务端 + Web 控制台 | 推荐实现，占用最短、最直观的名字 |
| `Client-Cpp/` | **C++17** | 原版客户端 | 角色与主实现相同，用语言后缀区分 |
| `Server-Cpp/` | **C++17** | 原版 CLI 服务端 | 同上 |

`-<Lang>` 后缀与 `grpc-go` / `grpc-cpp`、`*-cpp` bindings 的惯例一致：读者看目录名就能判断**角色**与**语言**，不必打开源码；主实现路径最短，文档与命令行引用也更简洁。

**两个刻意不遵循该约定的历史目录**

| 目录 | 语言 | 内容 | 为何保留原名 |
| --- | --- | --- | --- |
| `Common/` | C++ 头文件 | `Protocol.h`、`Command.h`，仅 C++ 两端引用 | 是共享头文件而非某个实现；改名会波及多处 `#include "../Common/..."` |
| `MySocket/` | C++17 | `Client_Loader.cpp` 与 VS `.vcxproj` 工程 | VS 工程遗留目录名，与仓库根同名，属历史包袱；改名需同步 `CMakeLists.txt` 与 `MySocket.sln` |

> 注：`Server/` 是 Go 写的**独立服务端实现**（自带 TCP 监听与浏览器控制台），不是 `Server-Cpp/`（C++）的图形界面。`go.mod` 的 module 名为 `mysocket-labui`，也不随目录名变化。

---

## 组件、语言与对应关系

这一章是理解整个仓库的核心。先看总表，再看链路与组合矩阵。

### 1. 全部组件一览

| 类别 | 目录 / 文件 | 语言 | 产物 | 入口 / 关键文件 | 作用 |
| --- | --- | --- | --- | --- | --- |
| **服务端（主）** | `Server/` | **Go**（仅标准库）<br>前端 HTML/CSS/JS | 单个可执行文件（`go:embed` 内嵌前端） | `main.go`、`server.go`、`api.go`、`web/` | Web 控制台：HTTP `:8080` + TCP 后端 `:65533` |
| **服务端（C++ 对照）** | `Server-Cpp/` | **C++17** / WinSock2 | `Server.exe` | `entry.cpp`、`MyServer.cpp` | 原始 CLI 菜单式服务端，监听 `127.0.0.1:65533` |
| **客户端（主）** | `Client/`（Cargo workspace） | **Rust**（std + 手写 Win32 FFI，零依赖） | `lab_client.dll`（`cdylib`）、`lab-loader.exe` | `client/src/lib.rs`、`loader/src/main.rs` | 内存安全重写版客户端 |
| **客户端（C++ 对照）** | `Client-Cpp/` | **C++17** / WinSock2 | `Client.dll` | `dllmain.cpp`、`MyClient.cpp`、`Utility.cpp` | 原始客户端 DLL，`DllMain` 内启动会话线程 |
| **Loader（Rust）** | `Client/loader/` | **Rust** | `lab-loader.exe` | `src/main.rs` | `LoadLibraryW` + `GetProcAddress` 显式调用导出函数 |
| **Loader（C++）** | `MySocket/Client_Loader.cpp` | **C++17** | `Loader.exe` | 单文件 | `LoadLibraryA("Client.dll")`，依赖 `DllMain` 副作用启动会话 |
| 协议 / 共享 | `Common/` | **C++ 头文件**（无产物） | — | `Protocol.h`、`Command.h` | 仅 C++ 两端共用 |
| 协议 / 共享 | `Server/protocol.go` | **Go** | — | — | Go 版线协议实现 |
| 协议 / 共享 | `Client/client/src/protocol.rs` | **Rust** | — | — | Rust 版线协议实现 |
| 构建 | `CMakeLists.txt`、`MySocket.sln` | CMake / VS 工程 | — | — | 只构建 C++ 部分 |

> CMake 的 target 名 `Server` / `Client` / `Loader` 指的是**产物名**（`Server.exe`、`Client.dll`、`Loader.exe`），与目录 `Server/`（Go）、`Client/`（Rust）同名但含义不同，请勿混淆。

### 2. 两条完整链路

**链路 A — 原版全 C++**（`Server-Cpp/` + `Client-Cpp/` + `MySocket/Client_Loader.cpp`）

```
[管理端] Server.exe            [C++17]  来自 Server-Cpp/，CLI 菜单
              │  TCP 127.0.0.1:65533
              ▼
[被控端] Loader.exe            [C++17]  来自 MySocket/，LoadLibraryA("Client.dll")
              └─▶ Client.dll  [C++17]  来自 Client-Cpp/，DllMain 启动会话线程 + 可见提示窗
```

**链路 B — 现代组合（推荐）**（`Server/` + `Client/`）

```
[管理端] 浏览器                 [HTML/CSS/JS]
              │  HTTP / SSE :8080
              ▼
         Server/               [Go]     Web 控制台 + TCP 后端
              │  TCP 127.0.0.1:65533
              ▼
[被控端] lab-loader.exe        [Rust]   来自 Client/loader/
              └─▶ lab_client.dll [Rust]  来自 Client/client/，显式导出函数启动会话 + 可见提示窗
```

### 3. 交叉组合矩阵（服务端 × 客户端）

由于三份协议实现**字节级兼容**（大端 `u32`、长度前缀 `Packet`、UTF-8 `String`、150 字节 `PCMsg`），任意服务端都能对接任意客户端：

| 服务端 ＼ 客户端 | `Client-Cpp/`（**C++** `Client.dll`） | `Client/`（**Rust** `lab_client.dll`） |
| --- | --- | --- |
| `Server/`（**Go** Web 控制台） | ✅ Go 控制台 + C++ 客户端 | ✅ 链路 B：推荐组合 |
| `Server-Cpp/`（**C++** CLI `Server.exe`） | ✅ 链路 A：原版全 C++ | ✅ C++ 服务端 + Rust 客户端 |

唯一例外：C++ CLI 的"唤醒休眠客户端"选项（`WAKE_PORT 65534`）依赖 C++ 客户端的休眠行为；Rust 客户端不实现休眠，因此该菜单项只对 `Client-Cpp/` 有意义。

### 4. 协议实现的语言分布

| 实现 | 语言 | 被谁使用 |
| --- | --- | --- |
| `Common/Protocol.h` + `Common/Command.h` | C++ 头文件 | `Server-Cpp/MyServer.h`、`Client-Cpp/MyClient.h` |
| `Server/protocol.go` | Go | `Server/server.go`、`Server/api.go` |
| `Client/client/src/protocol.rs` | Rust | `Client/client/src/session.rs`、`commands.rs` |

`Common/` **不被 Go / Rust 使用**——两端各自内建等价实现（含命令码常量），因此 Go 与 Rust 工程可以完全脱离 C++ 头文件独立构建。

---

## 功能特性

- **客户端管理**：上线/离线状态、心跳保活（30 秒）、PC 名称/用户名/IP 信息展示
- **远程命令**：下发 CMD 指令并回传输出（支持 UTF-8 中文，自动处理 GBK 控制台编码）
- **文件传输**：上传 / 下载，采用**流式分块**（1 MiB），文件上限 4 GiB，内存占用恒定
- **屏幕截图**：请求被控端桌面截图（BMP），控制台内预览与保存
- **会话控制**：断开会话、终止客户端（二次确认）
- **审计日志**：所有操作写入日志，Web 界面通过 SSE 实时推送事件
- **安全约束**：回环绑定默认、端点可见提示、危险操作确认、无文件删除

上述特性主要由 **Go 控制台（`Server/`）+ Rust 客户端（`Client/`）**（链路 B）提供；C++ 链路（链路 A）提供等价的基础命令集，但没有 Web 界面、SSE 事件与流式大文件传输。Go 控制台界面采用 RustDesk 风格的深色主题：左侧图标导航、状态徽章、统计卡片、设备卡片列表。

---

## 仓库结构

```
MySocket/
│
├── ── 共享协议 ────────────────────────────────────────────────
├── Common/                      [C++ headers] 仅 C++ 两端使用（历史目录名）
│   ├── Protocol.h               线协议原语：Uint32 / Packet / String / Status / PCMsg
│   └── Command.h                命令码枚举 (HELP..KILL)
│
├── ── 链路 A：原版全 C++（-Cpp 后缀 = 对照实现）─────────────────
├── Server-Cpp/                  [C++17] 服务端，CLI 菜单 → Server.exe
│   ├── entry.cpp                入口 / 交互菜单 / 客户端管理 / 唤醒
│   └── MyServer.cpp/.h          监听 / accept / 命令分发 / 协议委托
├── Client-Cpp/                  [C++17] 客户端 → Client.dll
│   ├── dllmain.cpp              DllMain 启动会话线程 / 心跳 / 提示窗
│   ├── MyClient.cpp/.h          Socket 封装
│   ├── Utility.cpp/.h           工具函数
│   ├── ReadWriteFile.cpp/.h     文件读写
│   └── Client.vcxproj           VS 工程
├── MySocket/                    [C++17] 原始 Loader（VS 工程遗留目录名）
│   ├── Client_Loader.cpp        LoadLibraryA("Client.dll") + pause
│   └── MySocket.vcxproj
├── CMakeLists.txt               [CMake] 只构建上述 C++ 部分
├── MySocket.sln                 [VS] 解决方案
│
├── ── 链路 B：Go 服务端 + Rust 客户端（短名 = 主实现）───────────
├── Server/                      [Go] 服务端 + Web 控制台（推荐）
│   ├── main.go                  入口，默认 127.0.0.1:8080
│   ├── protocol.go              线协议 Go 实现（含流式文件传输）
│   ├── server.go                客户端管理 / 心跳 / 命令分发
│   ├── api.go                   HTTP API + SSE
│   ├── web/                     [HTML/CSS/JS] 前端，go:embed 内嵌
│   │   ├── index.html
│   │   ├── style.css
│   │   └── app.js
│   └── go.mod                   module mysocket-labui
├── Client/                      [Rust] 客户端 workspace（推荐）
│   ├── Cargo.toml               workspace: members = ["client","loader"]
│   ├── client/                  crate → lab_client.dll (cdylib)
│   │   ├── Cargo.toml           name = "lab-client"
│   │   └── src/
│   │       ├── lib.rs           DLL 导出入口
│   │       ├── protocol.rs      线协议 Rust 实现
│   │       ├── session.rs       会话循环 / 心跳 / 命令分发
│   │       ├── commands.rs      CMD / 文件 / 截图
│   │       ├── indicator.rs     端点可见提示窗
│   │       └── win32.rs         最小 Win32 FFI 封装
│   └── loader/                  crate → lab-loader.exe
│       ├── Cargo.toml           name = "lab-loader"
│       └── src/main.rs
│
└── README.md
```

---

## 系统架构

```
┌────────────────────────────────────────────────────────────────┐
│                      管理端 (Operator)                        │
│                                                                │
│   浏览器 [HTML/CSS/JS] ──HTTP/SSE :8080──┐                    │
│                                          ▼                    │
│   ┌────────────────────────────────────────────────────────┐  │
│   │  两种服务端（二选一，都监听 127.0.0.1:65533）          │  │
│   │  A) Server/      [Go]     Web 控制台 + TCP 后端  ★主   │  │
│   │  B) Server-Cpp/  [C++17]  CLI 菜单                  │  │
│   └───────────────────────────┬────────────────────────────┘  │
└───────────────────────────────┼────────────────────────────────┘
                                │  Lab Protocol（自定义 TCP）
                                │  三份实现：C++ / Go / Rust，字节级兼容
                                ▼
┌────────────────────────────────────────────────────────────────┐
│                      被控端 (Endpoint)                        │
│  ┌────────────────────────────────────────────────────────┐  │
│  │  两种客户端（二选一）                                  │  │
│  │  A) Client/      [Rust] → lab_client.dll       ★主     │  │
│  │  B) Client-Cpp/  [C++]  → Client.dll                  │  │
│  │                                    │                   │  │
│  │                          ┌─────────▼─────────┐         │  │
│  │                          │ 会话循环 + 心跳    │         │  │
│  │                          │ 可见提示窗常驻     │         │  │
│  │                          └───────────────────┘         │  │
│  └────────────────────────────────────────────────────────┘  │
└────────────────────────────────────────────────────────────────┘
```

**数据流（链路 B）**：浏览器通过 HTTP 调用 `Server/`（Go）的 API → 通过 TCP 下发命令 → `Client/`（Rust）执行并回传状态与数据 → Go 侧经 SSE 推送事件更新界面。链路 A 则把这条链换成 `Server-Cpp/`（C++ CLI）+ `Client-Cpp/`（C++ DLL），中间的 TCP 协议不变。

---

## 通信协议

协议有**三份等价实现**，分别用三种语言写成，字节级兼容：

| 语言 | 文件 | 使用者 |
| --- | --- | --- |
| C++ | `Common/Protocol.h` | `Server-Cpp/`、`Client-Cpp/` |
| Go | `Server/protocol.go` | `Server/` |
| Rust | `Client/client/src/protocol.rs` | `Client/` |

三者的 `String` 均为 **UTF-8**：C++ 侧用 `WideCharToMultiByte(CP_UTF8)` / `MultiByteToWideChar(CP_UTF8)` 在 `wchar_t*` 与 UTF-8 之间转换，并排除尾随 NUL；Go 用原生 `string`，Rust 用 `String::from_utf8`。命令码在 `Common/Command.h` 定义，Go / Rust 侧各自内建等价常量。

### 基本原语

| 类型 | 编码 |
| --- | --- |
| `Uint32` | 4 字节**大端**（network byte order） |
| `Packet` | `[u32 长度][数据字节]`，即长度前缀帧 |
| `String` | UTF-8 编码的 Packet |
| `Status` | `[u32 状态]`；`0` = OK，`1` = 错误（后跟一个错误 String） |

> `Packet` 长度前缀为 32 位，理论上限 4 GiB；普通控制包额外限制为 100 MiB，**文件传输**单独放宽到 4 GiB 并强制流式分块。

### 握手（PCMsg）

建立连接后客户端发送固定 **150 字节**（3 × 50 字节，NUL 填充）的握手帧：

```
[PCName 50 bytes][UserName 50 bytes][IP 50 bytes]
```

### 命令码

| 值 | 命令 | 说明 |
| --- | --- | --- |
| 0 | `HELP` | 帮助 |
| 1 | `CMD` | 远程命令，参数为一个 String，回传状态 + 输出 String |
| 2 | `UPLOAD` | 服务端 → 客户端传文件 |
| 3 | `DOWNLOAD` | 客户端 → 服务端传文件 |
| 4 | `SCREENSHOT` | 截屏，回传 BMP Packet |
| 5 | `SUICIDE` | 客户端主动退出会话 |
| 6 | `KILL` | 终止客户端进程（**不删除文件**） |

### 心跳

客户端每 **30 秒**发送一次心跳；命令执行期间心跳被抑制，避免与命令响应争抢写句柄造成帧错乱。服务端以 30 秒周期检测在线状态。三份实现各自的常量：C++ `HEARTBEAT_TIME 30000`、Go `time.NewTicker(30 * time.Second)`、Rust `HEARTBEAT_MS: u64 = 30_000`。

---

## 快速开始

> 前置：Windows 10/11；Go 1.26+（与 `Server/go.mod` 一致）与 Rust 1.70+ 已加入 PATH（若只跑 C++ 链路则需要 VS2022 + CMake）。服务端与客户端默认均使用回环地址。

### 路线 A（推荐）：Go 服务端 + Rust 客户端

**第 1 步 — 启动 Go 控制台**〔Go〕

```bash
cd Server
go run . -addr 127.0.0.1:8080
```

浏览器打开 `http://127.0.0.1:8080`，在页面点击"启动服务端"，监听默认的 `127.0.0.1:65533`。

**第 2 步 — 编译并启动 Rust 客户端**〔Rust〕

```bash
cd Client
cargo build --release
cd target/release
./lab-loader.exe ./lab_client.dll 127.0.0.1 65533
```

此时控制台设备列表应出现一个新客户端，被控端桌面左上角显示"远程会话进行中"提示窗。

**第 3 步 — 执行操作**〔HTML/CSS/JS 前端 + Go 后端 + Rust 客户端〕

在控制台选择设备，即可使用远程 CMD、上传/下载文件、截图、断开/终止会话等功能，操作记录在审计日志中并经 SSE 实时推送。

> 参数说明：`lab-loader.exe [dll路径] [host] [port]`，三者均可省略（默认 `./lab_client.dll`、`127.0.0.1`、`65533`）。

### 路线 B：原版全 C++ 链路

```bash
cmake -S . -B build -A x64
cmake --build build --config Release
```

CMake 会构建三个 C++ target（源码分别位于 `Server-Cpp/`、`Client-Cpp/`、`MySocket/`），并把 `Client.dll` 复制到 `Loader.exe` 同目录：

| CMake target | 语言 | 产物 | 源码目录 |
| --- | --- | --- | --- |
| `Server` | C++17 | `Server.exe` | `Server-Cpp/` |
| `Client` | C++17 | `Client.dll` | `Client-Cpp/` |
| `Loader` | C++17 | `Loader.exe` | `MySocket/` |

先运行 `Server.exe`（菜单选监听/列出客户端），再运行 `Loader.exe`。使用 VS 生成器时产物位于 `build/Release/`；使用 `NMake Makefiles` 时位于构建目录根。

### 交叉组合示例

想验证跨语言互操作，可任选矩阵中的一种组合，例如 **C++ 服务端 + Rust 客户端**：先跑 `Server.exe`（`Server-Cpp/` 产物），再跑 `lab-loader.exe`；或 **Go 控制台 + C++ 客户端**：启动 `Server/` 后运行 `Loader.exe`。两端无需任何改配，因为线协议完全相同。

---

## 组件说明

### 服务端（主）：`Server/`（Go，Web 控制台）

纯标准库实现，无第三方依赖；前端用 `go:embed` 嵌入二进制，单文件分发。`main.go` 只负责起 HTTP 服务，TCP 后端由 `server.go` 的 `Server.Start()` 按需启动，`api.go` 暴露 HTTP API 与 SSE 事件流。默认 Web `:8080`，默认后端 `127.0.0.1:65533`。

**HTTP API**

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/api/status` | 服务端运行状态 |
| POST | `/api/start` | 启动 TCP 监听（`{"host":..,"port":..}`） |
| POST | `/api/stop` | 停止监听 |
| GET | `/api/clients` | 客户端列表 |
| POST | `/api/command` | 下发命令 |
| POST | `/api/upload-local` | 上传本地文件到服务端（供下发） |
| GET | `/api/events` | SSE 事件流 |
| GET | `/files/download/*`、`/files/screenshot/*` | 下载文件 / 截图 |

### 服务端（C++ 对照）：`Server-Cpp/`（C++17，CLI）

`entry.cpp` 提供交互菜单：列出客户端、执行命令、上传/下载、截图、断开（`SUICIDE`，客户端转入休眠）、终止（`KILL`）、以及手动唤醒（`WAKE_PORT 65534`）；菜单编号直接对应 `Common/Command.h` 的命令码 0–6，编号 7（返回上级）为服务端专用、不下发。`MyServer.cpp/.h` 负责回环监听（`listen()` backlog 为 `MaxCount = 10`）、accept、多客户端管理与协议委托，协议原语来自 `Common/Protocol.h`。

### 客户端（主）：`Client/`（Rust，`lab_client.dll` + `lab-loader.exe`）

零第三方依赖，仅标准库 + 手写最小 Win32 FFI（`win32.rs`）。以 `cdylib` 形式导出：

- `lab_client_start(host, port)` — 启动会话（阻塞）
- `lab_client_start_default()` — 使用默认回环地址
- `lab_client_version()` — 协议版本标记

**刻意不在 `DllMain` 中启动工作线程**，以规避 Windows 加载器锁死锁风险；改由 Loader 通过 `LoadLibraryW` + `GetProcAddress` 显式调用导出函数。

### 客户端（C++ 对照）：`Client-Cpp/`（C++17，`Client.dll`）

`DllMain` 在 `DLL_PROCESS_ATTACH` 时 `CreateThread` 启动会话线程（`MainThread`），并拉起心跳线程与可见提示窗线程。会话循环处理命令码，回环连接 `127.0.0.1:65533`，断连后按 `RECONNECT_TIME 3000` 重连。`KILL` 只置 `terminateProcess` 标志并结束会话，**不删文件**。

### 两套 Loader 的对照

| | `MySocket/Client_Loader.cpp`〔C++〕 | `Client/loader/src/main.rs`〔Rust〕 |
| --- | --- | --- |
| 产物 | `Loader.exe` | `lab-loader.exe` |
| 加载方式 | `LoadLibraryA("Client.dll")` | `LoadLibraryW`（宽字符路径） |
| 启动会话 | 依赖 `DllMain` 副作用 | `GetProcAddress("lab_client_start")` 显式调用 |
| 参数 | 无，硬编码 DLL 名 | `[dll_path] [host] [port]`，均有默认值 |
| 诊断 | `system("pause")` | DLL / 导出缺失时输出明确错误与用法 |

---

## 安全设计

| 设计点 | 实现 |
| --- | --- |
| 网络暴露面 | 服务端与客户端默认只绑定/连接 `127.0.0.1` |
| 端点知情权 | 被控端常驻可见提示窗，会话期间不可被远程关闭 |
| 数据完整性 | `KILL` 仅终止进程，永不删除文件 |
| 无隐蔽能力 | 移除自删除、隐藏唤醒端口；C++ CLI 的唤醒为人工显式触发 |
| 危险操作确认 | 断开、终止等操作在 UI 中二次确认 |
| 可审计性 | 全量操作日志 + SSE 事件推送 |
| 传输安全 | 文件路径白名单校验，防目录穿越；大小上限 4 GiB |

---

## 测试

Rust 协议层包含 7 个单元测试〔Rust〕：

```bash
cd Client
cargo test -p lab-client
```

覆盖：Uint32 编解码、字符串长度前缀、Packet、状态响应、150 字节 PCMsg、4 GiB 长度前缀、分块边界。

**端到端验证记录**（在受控实验环境完成，链路 B：Go + Rust）：

- Go 控制台 + Rust 客户端握手上线，PCMsg 正确解析；
- ASCII 与中文 CMD 回显正确；
- 截图 BMP 大包传输成功；
- **300 MiB 随机文件双向传输**，源文件、上传副本、下载副本三方 SHA-256 完全一致。

C++ 部分另经 CMake/NMake 完整构建验证（`Client.dll`、`Loader.exe`、`Server.exe` 均编译通过）。

---

## 从 C++ 到 Rust：内存安全改造

`Client/`（Rust）重写针对 `Client-Cpp/`（C++）的高风险点：

| C++ 原版风险 | Rust 处理 |
| --- | --- |
| `new char[len]`，`len` 来自网络可达 4 GB | 读包前校验上限，再分配 `Vec` |
| 截图 `rowSz × h` 用 `DWORD`，无溢出检查 | 全程 `u64`/`usize` checked 运算，超限拒绝 |
| 命令输出 `new wchar_t[CMDSIZE]` 无界 | 有界读取，硬上限 |
| 单一 `CRITICAL_SECTION` 被心跳/命令线程争抢 | `try_clone()` 分离读写句柄，写由单个 `Mutex` 串行化，命令期抑制心跳 |
| `DllMain` 内做重活（加载器锁死锁） | 改为显式导出函数由 Rust Loader 调用 |

此外，验证过程中修复了一个 BMP 截图头对齐 bug：`#[repr(C)]` 使 `BITMAPFILEHEADER` 变成 16 字节，而标准要求 14 字节，导致截图无效；现改为手动写 14 字节小端头（修复后文件头 `w=1920 h=1080 off=54 bpp=24`）。

---

## 构建前置条件

| 组件 / 语言 | 依赖 | 构建命令 | 产物 |
| --- | --- | --- | --- |
| `Server-Cpp/`、`Client-Cpp/`、`MySocket/`〔C++17〕 | VS2022（MSVC v143）、CMake 3.15+ | `cmake -S . -B build -A x64` + `cmake --build build --config Release` | `Server.exe`、`Client.dll`、`Loader.exe` |
| `Server/`〔Go〕 | Go 1.26+（仅标准库，`go.mod` 声明 `go 1.26`） | `cd Server && go build .` 或 `go run .` | 单个 exe（内嵌前端） |
| `Client/`〔Rust〕 | Rust 1.70+，Windows target `x86_64-pc-windows-msvc`（零 crate 依赖） | `cd Client && cargo build --release` | `lab_client.dll`、`lab-loader.exe` |

前端为原生 HTML/CSS/JS，无 npm 构建步骤。

---

## 常见问题

**Q：目录为什么这样命名？`Server/` 和 `Server-Cpp/` 是什么关系？**
A：见[命名约定](#命名约定)。短名给主实现、`-Cpp` 给等价 C++ 对照实现，参考 `grpc-go` / `grpc-cpp` 等开源惯例。`Server/` 是 Go 写的**独立服务端**（Web 控制台 + TCP 后端），`Server-Cpp/` 是 C++ 写的 CLI 菜单服务端，二者二选一运行，`Server/` 不是 `Server-Cpp/` 的图形界面。

**Q：`Client` 和 `Client-Cpp` 有何区别？**
A：语言不同。`Client/` 是 Rust workspace（`lab_client.dll` + `lab-loader.exe`），为推荐实现所以占用短名；`Client-Cpp/` 是原 C++ 客户端（`Client.dll`），按命名约定加语言后缀。

**Q：`Common/` 和 `MySocket/` 为什么没跟着改名？**
A：`Common/` 是 C++ 共享协议头文件、`MySocket/` 是 VS 工程遗留目录（只放 C++ Loader 源码）。改名会波及多处 `#include` 相对路径与 `CMakeLists.txt` / `MySocket.sln`，收益不大，故在[命名约定](#命名约定)中显式说明归属。

**Q：Go 控制台和 Rust 客户端必须一起用吗？**
A：不必。两套服务端与两套客户端遵循同一线协议，构成 2×2 组合矩阵：`Server/` 能对接 `Client-Cpp/`，`Client/` 也能配合 `Server-Cpp/`。唯一例外是 C++ CLI 的"唤醒休眠客户端"选项只对 C++ 客户端有效，Rust 客户端不实现休眠。

**Q：为什么默认只连 `127.0.0.1`？**
A：这是刻意的安全默认值。本项目的定位是授权实验环境，回环绑定可避免误暴露到网络。

**Q：300MB 以上的文件为什么现在可以传了？**
A：旧 C++ 实现把整包读进内存且有 100 MB 上限。Go / Rust 链路改为流式分块传输（1 MiB 缓冲），上限提升到 4 GiB，内存占用恒定。

**Q：中文命令输出乱码？**
A：已处理。cmd.exe 在中文系统经管道输出 GBK 字节，Rust 客户端用 `MultiByteToWideChar(CP_ACP)` 转为 UTF-8 后再上送；协议层三份实现统一使用 UTF-8。

---

## License

本项目仅用于**学习与研究**，不提供任何形式的商用授权。使用者需自行确保用途合法合规，且仅作用于自有或明确授权的设备。详见文首[使用范围与伦理声明](#️-使用范围与伦理声明)。
