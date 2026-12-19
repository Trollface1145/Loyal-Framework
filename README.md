# Loyal Web Framework

[简体中文](README-zh_cn.md)

> "Take it a little lighter."

Loyal is a pure native, high-performance web framework built entirely from scratch in C++17. 
Unlike traditional web frameworks that rely on scripting engines or heavy runtimes, Loyal uses a **JIT (Just-In-Time) compilation engine** to compile your C++ backend logic into dynamic link libraries (DLL) on the fly, offering extreme performance and hot-reloading capabilities.

## ⚠️ SECURITY WARNING

**Loyal can be debugged on your computer (including some dangerous debug commands) and run C++ code!!!**

- Loyal can execute arbitrary C++ code on your device. When using Loyal Post Command for debugging, please pay attention to your environment's safety.

## Why Loyal?

Most modern web frameworks are bloated. They require Node.js environments, massive `node_modules` folders, or cross-platform wrappers. Loyal takes a different approach:

- **Zero Dependencies**: Built purely on top of WinSock2 and the Windows API. No third-party web libraries.
- **JIT Compilation**: Your routes and logic are compiled directly to machine code (DLL) on the fly, bypassing interpretation overhead.
- **Hot Reload**: Modify your C++ code and refresh your browser. Loyal detects file changes, recompiles the DLL, and hot-swaps it without dropping the server connection.
- **Native UI Rendering**: Features a declarative UI syntax that transpiles directly into HTML, supporting components like `button`, `input`, `image`, and inline `css`.
- **Built-in Sandbox (OJ Ready)**: Includes a process-level sandbox using `CreateProcess` and `WaitForSingleObject`, capable of enforcing time limits (TLE) and preventing infinite loop crashes.

## Tech Stack

- **Language**: C++17
- **Network Layer**: Pure WinSock2 API
- **Concurrency**: Custom Thread Pool (`std::thread`, `std::condition_variable`)
- **Compiler**: MSVC (via `cl.exe` JIT invocation)

## Quick Start

### Prerequisites

- Windows OS
- Visual Studio Build Tools 2022 (MSVC)

### Build

Open your **Developer PowerShell for VS 2022** and compile the host server:

```powershell
cl Loyal.cpp /std:c++17 /utf-8 /EHsc /MT /Fe:loyal.exe ws2_32.lib
```

### Run

To start the server, execute:

```powershell
.\loyal.exe run app.loyal
```

Optional port override:

```powershell
.\loyal.exe run app.loyal port:1234
```

## Package

```powershell
.\loyal.exe package app.loyal -o dist\Demo
```

The package contains `loyal.exe`, the .loyal file, optional `public/` and `run.bat`. Target machines still need MSVC `cl.exe` in PATH for JIT compilation.

## Loyal Syntax Example

A Loyal web application is defined in `.loyal` files.

```loyal
.web.loyal
servers:8000

web get:"/"
    css:"body{font-family:sans-serif;background:#f4f5f7;padding:20px;}"
    tag:h1:"Loyal"
    text:"Plain text is escaped by default."

    code.cpp{
        std::string visits = "0";
        if (loyal_ctx.cookies.count("visits")) visits = loyal_ctx.cookies["visits"];
        int v = std::stoi(visits) + 1;
        loyal_ctx.set_cookie("visits", std::to_string(v));
        loyal_tag("p", "Visit count: " + std::to_string(v));
    }

    button:"About"?id:"btn_about"?jump.web.get:"/about"
    image:"/logo.png"
    input:"Type something"?name:"demo"
end.get

web get:"/about"
    tag:h1:"About"
    button:"Home"?id:"btn_home"?jump.web.get:"/"
end.get
```

Rules:

- C++ logic must be inside `code.cpp{ ... }`.
- Bare C++ outside `code.cpp{}` is rejected or warned.
- Route blocks end with `end.get`.
- loyal.debug:on enables LPC debugging.
- servers: sets the port.
- button supports `?id:"..."` and `?jump.web.get:"/path"`.

## Loyal Post Command (LPC)

Enable in `.loyal`:

```loyal
loyal.debug:on
```

At startup the terminal prints a per-process Debugger PIN:

```txt
[LPC] Debugger PIN: XXXX-XXXX
[LPC] Only 127.0.0.1 is allowed.
```

LPC only accepts loopback requests. Send with POST fields `_loyal.cmd` and `_loyal.pin`, or headers `X-Loyal-Cmd` and `X-Loyal-Pin`.

PowerShell example:

```powershell
curl.exe --% -i -X POST http://127.0.0.1:8000/ -d "_loyal.cmd=return:\"ok\"&_loyal.pin=XXXX-XXXX"
```

Supported commands include:

- `return:"text"`
- `jump:"/path"`
- `status:"500"`
- `ban:"username"`
- `unban:"username"`
- `kick:"username"`
- `exc:"command"`
- `system:"command"`
- `kill:<pid>`
- `servers.shutdown`
- `servers.reboot`

Five invalid PIN attempts lock LPC for 60 seconds.

## Architecture Overview

1. Parser reads .loyal, extracts routes and UI declarations, and keeps `code.cpp{}` as raw C++.

2. Transpiler generates `Bin\loyal_temp.cpp` with HTTP context, stream capture, sandbox helpers, and route functions.

3. JIT invokes `cl.exe` to produce `Bin\loyal_app_vN.dll`.

4. Loader caches the DLL and dispatches requests through the route table.

5. Hot reload builds a new DLL and swaps state safely; old DLL files are removed after release.

## Copyright

Copyright (c) 2026 Creative Gears / Trollface1145.
All rights reserved.
