# Loyal Web Framework

[English](README.md)

> "Take it a little lighter." （放轻松一点。）

Loyal 是一个完全从零开始，使用 C++17 手搓的纯原生高性能 Web 框架。
与依赖脚本引擎或庞大运行时的传统 Web 框架不同，Loyal 使用 **JIT（即时编译）引擎**，在运行时将你的 C++ 后端逻辑动态编译为动态链接库（DLL），从而提供极致的性能和热重载能力。

## ⚠️ 安全警告

**Loyal可以在你的电脑上进行调试（包括一些危险调试命令）和执行C++代码！！！**

- Loyal 可以在你的设备上执行任意 C++ 代码；在使用 Loyal 的调试命令时，请注意你的环境安全。

## 为什么选择 Loyal？

现代 Web 框架大多过于臃肿。它们需要 Node.js 运行环境、庞大的 `node_modules` 文件夹，或者跨平台的包装器。Loyal 采取了完全不同的路线：

- **零第三方依赖**：纯粹构建在 WinSock2 和 Windows API 之上，不引入任何第三方 Web 库。
- **JIT 即时编译**：你的路由和业务逻辑会直接即时编译为机器码（DLL），绕过解释器的性能开销。
- **原生热重载**：修改你的 C++ 代码并刷新浏览器。Loyal 会检测到文件变化，自动重新编译 DLL 并无缝热替换，全程不中断服务器连接。
- **原生 UI 渲染**：提供声明式 UI 语法，直接转译为纯正的 HTML，支持 `button`、`input`、`image` 以及内联 `css` 等组件。
- **内置安全沙箱（开箱即用的 OJ）**：包含基于 `CreateProcess` 和 `WaitForSingleObject` 的进程级沙箱，能够强制执行时间限制（TLE），完美拦截死循环导致的服务器崩溃。

## 技术栈

- **编程语言**：C++17
- **网络底层**：纯 WinSock2 API
- **并发模型**：自定义线程池（`std::thread`、`std::condition_variable`）
- **编译器**：MSVC（通过后台静默调用 `cl.exe` 进行 JIT）

## 快速开始

### 环境准备

- Windows 操作系统
- Visual Studio Build Tools 2022 (MSVC)

### 编译主程序

打开 **Developer PowerShell for VS 2022**，编译宿主服务器：

```powershell
cl Loyal.cpp /std:c++17 /utf-8 /EHsc /MT /Fe:loyal.exe ws2_32.lib
```

### 运行

启动服务器，执行：

```powershell
.\loyal.exe run app.loyal
```

可选端口覆盖：

```powershell
.\loyal.exe run app.loyal port:1234
```

## 打包
```powershell
.\loyal.exe package app.loyal -o dist\Demo
```

产物包含 `loyal.exe`、`.loya` 文件、可选 `public/` 和 `run.bat`。目标机器仍需要 MSVC `cl.exe` 在 PATH 中用于 JIT。

### Loyal 语法示例

一个 Loyal Web 应用完全由 .loyal 文件定义。

```loyal
.web.loyal
servers:8000

web get:"/"
    css:"body{font-family:sans-serif;background:#f4f5f7;padding:20px;}"
    tag:h1:"Loyal"
    text:"普通文本默认转义。"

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

规则：

- C++ 逻辑必须放在 `code.cpp{ ... }` 内。
- `code.cpp{}` 外的裸 C++ 会被拒绝或警告。
- 路由块以 `end.get` 结束。
- `loyal.debug:on` 开启 LPC 调试。
- `servers:` 指定端口。
- button 支持 `?id:"..."` 和 `?jump.web.get:"/path"`。

## Loyal Post Command（LPC）

在 .loyal 中开启：

```loyal
loyal.debug:on
```

启动时终端会打印本次进程的 Debugger PIN：

```txt
[LPC] Debugger PIN: XXXX-XXXX
[LPC] Only 127.0.0.1 is allowed.
```

LPC 只接受回环请求。可通过 POST 字段 `_loyal.cmd`、`_loyal.pin`，或 Header `X-Loyal-Cmd`、`X-Loyal-Pin` 发送。

PowerShell 示例：

```powershell
curl.exe --% -i -X POST http://127.0.0.1:8000/ -d "_loyal.cmd=return:\"ok\"&_loyal.pin=XXXX-XXXX"
```

支持命令包括：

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

PIN 连续错误 5 次锁定 60 秒。

## 架构概览

1. 解析器读取 `.loyal`，提取路由和 UI 声明，`code.cpp{}` 保持原始 C++。

2. 转译器生成 `Bin\loyal_temp.cpp`，包含 HTTP 上下文、输出流捕获、沙箱辅助函数和路由函数。

3. JIT 调用 `cl.exe` 生成 `Bin\loyal_app_vN.dll`。

4. 加载器缓存 DLL，通过路由表分发请求。

5. 热重载构建新 DLL 并安全替换状态；旧 DLL 在释放后删除。

## 版权信息
Copyright (c) 2026 Creative Gears / Trollface1145.
All rights reserved.
