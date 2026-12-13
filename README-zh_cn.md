# Loyal Web Framework

[English](README.md) | [简体中文](README_zh.md)

> "Take it a little lighter." （放轻松一点。）

Loyal 是一个完全从零开始，使用 C++17 手搓的纯原生高性能 Web 框架。
与依赖脚本引擎或庞大运行时的传统 Web 框架不同，Loyal 使用 **JIT（即时编译）引擎**，在运行时将你的 C++ 后端逻辑动态编译为动态链接库（DLL），从而提供极致的性能和热重载能力。

## ⚠️ 安全警告

**Loyal 会在你的机器上执行任意 C++ 代码。**
这意味着任何 `.loyal` 文件都有执行系统级操作的潜力。**绝对不要**运行不受信任的 `.loyal` 文件。在使用沙箱执行功能时，请确保你处于安全的环境中。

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

### Loyal 语法示例

一个 Loyal Web 应用完全由 .loyal 文件定义。

```loyal
.web.loyal
servers:8000

web get:"/"
    std::cout << "<h1>Welcome to Loyal</h1>";
    button:"去往沙箱"?id:"btn_sandbox"?jump.web.get:"/sandbox"
end.get

web post:"/submit"
    std::string code = loyal_ctx.form_data["code"];
    std::string result = judge_code(code, "1 2", "3");
    
    if (result == "Accepted (AC)") {
        std::cout << "<h2 style='color:green;'>Accepted</h2>";
    }
end.get
```

## 架构概览

Loyal 的运行流水线如下：

1. 解析器（Parser）：读取 `.loyal` 文件，分离出纯正的 C++ 业务代码块。

2. 转译器（Transpiler）：将提取的代码包裹上 HTTP 上下文结构体，并注入 `std::cout` 劫持逻辑。

3. JIT 编译器：调用 `cl.exe` 将生成的 `loyal_temp.cpp` 编译为 `loyal_app_vX.dll`。

4. 模块加载器：使用 `LoadLibrary` 将 `DLL` 加载进内存，通过 `GetProcAddress` 路由请求并执行。

## 版权信息
Copyright (c) 2026 Creative Gears / Trollface1145.
All rights reserved.