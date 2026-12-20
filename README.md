# Lab Remote Console

> 一个面向**授权实验环境**的远程管理研究项目：自定义 TCP 线协议、Go 浏览器控制台、Rust 内存安全客户端，以及原版 C++ 实现。用于学习网络协议设计、跨平台 GUI 与系统级编程。

[![Platform](https://img.shields.io/badge/platform-Windows-0078D6?style=flat-square)](https://www.microsoft.com/windows)
[![Go](https://img.shields.io/badge/Go-1.20%2B-00ADD8?style=flat-square&logo=go)](https://go.dev)
[![Rust](https://img.shields.io/badge/Rust-1.70%2B-DEA584?style=flat-square&logo=rust)](https://www.rust-lang.org)
[![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square&logo=cplusplus)](https://isocpp.org)
[![License](https://img.shields.io/badge/license-Study%20Only-gray?style=flat-square)](#license)

---

## ⚠️ 使用范围与伦理声明

本项目是**安全研究与 CTF 学习**用途的远程管理原型，**仅限用于你自己拥有或已获得明确书面授权的设备**（实验机、CTF 靶机、个人虚拟机）。

设计上刻意保留了以下约束，请在使用中一并遵守：

- **回环默认**：服务端与客户端默认只连接 `127.0.0.1`，不主动监听或连接公网地址；
- **端点可见**：被控端会常驻显示一个"远程会话进行中"的提示窗，会话期间无法被远程单独关闭；
- **不破坏数据**：终止会话只结束进程，**不删除任何文件**；
- **无隐蔽机制**：不含自删除、假死唤醒、隐藏端口等规避检测的行为。

作者不对任何未经授权的使用负责。使用者需自行确保符合所在地法律法规。

---

## 目录

- [项目简介](#项目简介)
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

项目最初是一个 Windows 平台下的 C++ Socket 远程控制程序（VS2022 / `Client.dll` + `Loader.exe` + `Server.exe`）。在此基础上进行了三条技术路线的演进，用于对比不同语言与界面方案：

| 路线 | 技术栈 | 定位 |
| --- | --- | --- |
| **原始实现** | C++17 / WinSock2 | 原始 CLI 版本，功能基线 |
| **Web 控制台（推荐）** | Go 标准库 + 原生前端 | 服务端控制台，浏览器访问，无需第三方依赖 |
| **Rust 客户端（推荐）** | Rust 标准库 | 内存安全的 `cdylib` + `Loader.exe`，替代原 C++ 客户端 |
| Qt 控制台（可选） | Qt 6 Widgets | 早期 GUI 尝试，需 Qt SDK，默认不构建 |

三个实现遵循**同一套线协议**，可自由组合：Go 控制台可对接 Rust 客户端，也可对接原 C++ 客户端。

---

## 功能特性

- **客户端管理**：上线/离线状态、心跳保活（30 秒）、PC 名称/用户名/IP 信息展示
- **远程命令**：下发 CMD 指令并回传输出（支持 UTF-8 中文，自动处理 GBK 控制台编码）
- **文件传输**：上传 / 下载，采用**流式分块**（1 MiB），文件上限 4 GiB，内存占用恒定
- **屏幕截图**：请求被控端桌面截图（BMP），控制台内预览与保存
- **会话控制**：断开会话、终止客户端（二次确认）
- **审计日志**：所有操作写入日志，Web 界面通过 SSE 实时推送事件
- **安全约束**：回环绑定默认、端点可见提示、危险操作确认、无文件删除

界面采用 RustDesk 风格的深色主题：左侧图标导航、状态徽章、统计卡片、设备卡片列表。

---

## 仓库结构

```
MySocket/
├── Common/                     # 共享协议定义（C++ 头文件）
│   ├── Protocol.h              # 线协议原语：Uint32 / Packet / String / Status / PCMsg
│   └── Command.h               # 命令码枚举
├── Client/                     # 原始 C++ 客户端（DLL）
│   ├── dllmain.cpp             # 会话循环
│   ├── MyClient.cpp/.h         # Socket 封装
│   └── Utility.cpp             # 工具函数
├── Server/                     # 原始 C++ 服务端（CLI）
│   ├── entry.cpp               # 交互菜单
│   └── MyServer.cpp/.h         # 监听 /  accept / 命令分发
├── MySocket/Client_Loader.cpp  # 原始 C++ Loader
├── ServerUI-Go/                # ★ Go Web 控制台（推荐）
│   ├── main.go                 # 入口，默认 :8080
│   ├── protocol.go             # 线协议 Go 实现（含流式文件传输）
│   ├── server.go               # 客户端管理 / 心跳 / 命令分发
│   ├── api.go                  # HTTP API + SSE
│   ├── web/                    # 前端（index.html / style.css / app.js）
│   └── go.mod
├── ServerUI-Rust/              # ★ Rust 客户端（推荐）
│   ├── client/                 # cdylib：lab_client.dll
│   │   └── src/
│   │       ├── lib.rs          # DLL 导出入口
│   │       ├── protocol.rs     # 线协议 Rust 实现
│   │       ├── session.rs      # 会话循环 / 心跳 / 命令分发
│   │       ├── commands.rs     # CMD / 文件 / 截图
│   │       ├── indicator.rs    # 端点可见提示窗
│   │       └── win32.rs        # 最小 Win32 FFI 封装
│   └── loader/                 # lab-loader.exe
├── ServerUI/                   # Qt 6 控制台（可选，默认不构建）
├── CMakeLists.txt              # 根构建脚本
└── README.md
```

---

## 系统架构

```
┌──────────────────────────────────────────────────────────────┐
│                     管理端 (Operator)                        │
│  ┌────────────────────────────────────────────────────────┐  │
│  │  浏览器  ──HTTP/SSE──▶  Go Console (:8080)             │  │
│  │                          │  TCP :65533                 │  │
│  └──────────────────────────┼─────────────────────────────┘  │
└─────────────────────────────┼────────────────────────────────┘
                              │  Lab Protocol (自定义 TCP)
                              ▼
┌──────────────────────────────────────────────────────────────┐
│                     被控端 (Endpoint)                        │
│  ┌────────────────────────────────────────────────────────┐  │
│  │  lab-loader.exe ──LoadLibraryW──▶ lab_client.dll       │  │
│  │                                    │                   │  │
│  │                          ┌─────────▼─────────┐         │  │
│  │                          │  会话循环 + 心跳   │         │  │
│  │                          │  可见提示窗常驻    │         │  │
│  │                          └───────────────────┘         │  │
│  └────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────┘
```

**数据流**：浏览器通过 HTTP 调用 Go 控制台 API → Go 控制台通过 TCP 下发命令 → 客户端执行并回传状态与数据 → Go 控制台经 SSE 推送事件更新界面。

---

## 通信协议

协议在 `Common/Protocol.h`（C++）、`ServerUI-Go/protocol.go`、`ServerUI-Rust/client/src/protocol.rs` 三处各有一份实现，字节级兼容。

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

客户端每 **30 秒**发送一次心跳；命令执行期间心跳被抑制，避免与命令响应争抢写句柄造成帧错乱。服务端以 30 秒周期检测在线状态。

---

## 快速开始

> 前置：Windows 10/11；Go 1.20+ 与 Rust 1.70+ 已加入 PATH。服务端与客户端默认均使用回环地址。

### 1. 启动 Go 控制台

```bash
cd ServerUI-Go
go run . -addr 127.0.0.1:8080
```

浏览器打开 `http://127.0.0.1:8080`。在页面点击"启动服务端"，监听默认的 `127.0.0.1:65533`。

### 2. 编译并启动 Rust 客户端

```bash
cd ServerUI-Rust
cargo build --release
cd target/release
./lab-loader.exe ./lab_client.dll 127.0.0.1 65533
```

此时控制台设备列表应出现一个新客户端。被控端桌面左上角会显示"远程会话进行中"提示窗。

### 3. 执行操作

在控制台选择设备，即可使用远程 CMD、上传/下载文件、截图、断开/终止会话等功能。所有操作记录在审计日志中。

> 参数说明：`lab-loader.exe [dll路径] [host] [port]`，三者均可省略（默认 `./lab_client.dll`、`127.0.0.1`、`65533`）。

---

## 组件说明

### Go Web 控制台（`ServerUI-Go`）

纯标准库实现，无第三方依赖。前端用 `go:embed` 嵌入二进制，单文件分发。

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

### Rust 客户端（`ServerUI-Rust`）

零第三方依赖，仅用标准库 + 最小 Win32 FFI。以 `cdylib` 形式导出：

- `lab_client_start(host, port)` — 启动会话（阻塞）
- `lab_client_start_default()` — 使用默认回环地址
- `lab_client_version()` — 协议版本标记

Loader 通过 `LoadLibraryW` + `GetProcAddress` 加载并调用导出函数。**刻意不在 `DllMain` 中启动工作线程**，以规避 Windows 加载器锁死锁风险。

---

## 安全设计

| 设计点 | 实现 |
| --- | --- |
| 网络暴露面 | 服务端与客户端默认只绑定/连接 `127.0.0.1` |
| 端点知情权 | 被控端常驻可见提示窗，会话期间不可被远程关闭 |
| 数据完整性 | `KILL` 仅终止进程，永不删除文件 |
| 无隐蔽能力 | 移除自删除、假死唤醒、隐藏唤醒端口 |
| 危险操作确认 | 断开、终止等操作在 UI 中二次确认 |
| 可审计性 | 全量操作日志 + SSE 事件推送 |
| 传输安全 | 文件路径白名单校验，防目录穿越；大小上限 4 GiB |

---

## 测试

Rust 协议层包含 7 个单元测试：

```bash
cd ServerUI-Rust
cargo test -p lab-client
```

覆盖：Uint32 编解码、字符串长度前缀、Packet、状态响应、150 字节 PCMsg、4 GiB 长度前缀、分块边界。

**端到端验证记录**（在受控实验环境完成）：

- Go 控制台 + Rust 客户端握手上线，PCMsg 正确解析；
- ASCII 与中文 CMD 回显正确；
- 截图 BMP 大包传输成功；
- **300 MiB 随机文件双向传输**，源文件、上传副本、下载副本三方 SHA-256 完全一致。

---

## 从 C++ 到 Rust：内存安全改造

Rust 客户端重写针对原 C++ 实现的高风险点：

| C++ 原版风险 | Rust 处理 |
| --- | --- |
| `new char[len]`，`len` 来自网络可达 4 GB | 读包前校验上限，再分配 `Vec` |
| 截图 `rowSz × h` 用 `DWORD`，无溢出检查 | 全程 `u64`/`usize` checked 运算，超限拒绝 |
| 命令输出 `new wchar_t[CMDSIZE]` 无界 | 有界读取，硬上限 |
| 单一 `CRITICAL_SECTION` 被心跳/命令线程争抢 | `try_clone()` 分离读写句柄，写由单个 `Mutex` 串行化，命令期抑制心跳 |
| `DllMain` 内做重活（加载器锁死锁） | 改为显式导出函数由 Loader 调用 |

此外，验证过程中修复了一个 BMP 截图头对齐 bug：`#[repr(C)]` 使 `BITMAPFILEHEADER` 变成 16 字节，而标准要求 14 字节，导致截图无效；现改为手动写 14 字节小端头（修复后文件头 `w=1920 h=1080 off=54 bpp=24`）。

---

## 构建前置条件

| 组件 | 依赖 |
| --- | --- |
| 原始 C++ | Visual Studio 2022（MSVC v143）、CMake 3.15+ |
| Go 控制台 | Go 1.20+（仅标准库） |
| Rust 客户端 | Rust 1.70+，Windows target（`x86_64-pc-windows-msvc`） |
| Qt 控制台（可选） | Qt 6 Widgets，构建时加 `-DBUILD_SERVER_UI=ON` |

C++ 部分构建：

```bash
cmake -S . -B build -A x64
cmake --build build --config Release
```

---

## 常见问题

**Q：为什么默认只连 `127.0.0.1`？**
A：这是刻意的安全默认值。本项目的定位是授权实验环境，回环绑定可避免误暴露到网络。

**Q：Go 控制台和 Rust 客户端必须一起用吗？**
A：不必。三者遵循同一线协议，Go 控制台也能对接原 C++ 客户端；Rust 客户端也可配合原 C++ 服务端（CLI）使用。

**Q：300MB 以上的文件为什么现在可以传了？**
A：旧实现把整包读进内存且有 100 MB 上限。现在改为流式分块传输（1 MiB 缓冲），上限提升到 4 GiB，内存占用恒定。

**Q：中文命令输出乱码？**
A：已处理。cmd.exe 在中文系统经管道输出 GBK 字节，Rust 客户端用 `MultiByteToWideChar(CP_ACP)` 转为 UTF-8 后再上送。

---

## License

本项目仅用于**学习与研究**，不提供任何形式的商用授权。使用者需自行确保用途合法合规，且仅作用于自有或明确授权的设备。详见文首[使用范围与伦理声明](#️-使用范围与伦理声明)。
