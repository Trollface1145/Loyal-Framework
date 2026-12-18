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

## Loyal Syntax Example

A Loyal web application is defined in `.loyal` files.

```loyal
.web.loyal
servers:8000

web get:"/"
    std::cout << "<h1>Welcome to Loyal</h1>";
    button:"Go to Sandbox"?id:"btn_sandbox"?jump.web.get:"/sandbox"
end.get

web post:"/submit"
    std::string code = loyal_ctx.form_data["code"];
    std::string result = judge_code(code, "1 2", "3");
    
    if (result == "Accepted (AC)") {
        std::cout << "<h2 style='color:green;'>Accepted</h2>";
    }
end.get
```

## Architecture Overview

Loyal operates through the following pipeline:

1. Parser: Reads the `.loyal` file and extracts the pure C++ code blocks.

2. Transpiler: Wraps the extracted code with HTTP context structures and `std::cout` stream hijacking logic.

3. JIT Compiler: Invokes `cl.exe` to compile the generated `loyal_temp.cpp` into `loyal_app_vX.dll`.

4. Loader: Loads the DLL into memory using LoadLibrary, routes the request via GetProcAddress, and executes

## Copyright

Copyright (c) 2026 Creative Gears / Trollface1145.
All rights reserved.
