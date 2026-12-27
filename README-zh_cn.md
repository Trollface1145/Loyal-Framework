# Loyal Web Framework

[English](README.md)

> "Take it a little lighter." （放轻松一点。）

Loyal 是一个完全从零开始，使用 C++17 手搓的纯原生高性能 Web 框架。
与依赖脚本引擎或庞大运行时的传统 Web 框架不同，Loyal 使用 **JIT（即时编译）引擎**，在运行时将你的 C++ 后端逻辑动态编译为动态链接库（DLL），从而提供极致的性能和热重载能力。

**当前版本：`1.19.0-Build 01-20261227-Beta`。** 可用 `Loyal.exe version` 确认本机构建；本文功能描述与该版本一致。

## 1.19.0 包含什么

- JIT 路由编译 + 线程安全热重载（`code.cpp{}` 代码块，无需重启）。
- 声明式 HTML/UI 语法：`tag:`、`text:`、`button`、`input`、`image`、内联 `css`、Cookie、query/form 辅助函数。
- LMSL 蓝图（`.loyalbp`）：layout / view / component，默认转义的 `{{ var }}` 与显式 `{{{ raw }}}`、带类型的 class 结构体、控制器路由和 `loyal_render`，全部转译为普通 C++17（没有 VM、字节码或第三方模板引擎）。
- 内置进程沙箱（OJ 判题）：`judge_code()`，带时间限制与输出捕获。
- LPC 调试控制台：每进程 Debugger PIN、5 次错误锁 60 秒、可选远程访问。
- 可选 DLL 插件系统（ABI 2）、插件快捷命令 `_plu`、middleware/debugger 示例插件与 `devpanel` 图形调试面板。
- `devpanel` 1.6.0：每次启动生成面板令牌，所有 `/api/*` 都要携带（连续 5 次错误锁 60 秒、重启即换新）；提供延迟 / 吞吐 / 状态 / 方法统计图与悬停详情；Debugger PIN 改为高亮启动横幅。
- `loyal build`、`loyal package`、`loyal version`，以及 `dist\` 目录触发的发布模式（禁用全部调试端点）。

## ⚠️ 安全警告

**Loyal可以在你的电脑上进行调试（包括一些危险调试命令）和执行C++代码！！！**

- Loyal 可以在你的设备上执行任意 C++ 代码；在使用 Loyal 的调试命令时，请注意你的环境安全。

## 为什么选择 Loyal？

现代 Web 框架大多过于臃肿。它们需要 Node.js 运行环境、庞大的 `node_modules` 文件夹，或者跨平台的包装器。Loyal 采取了完全不同的路线：

- **零第三方依赖**：纯粹构建在 WinSock2 和 Windows API 之上，不引入任何第三方 Web 库。
- **JIT 即时编译**：你的路由和业务逻辑会直接即时编译为机器码（DLL），绕过解释器的性能开销。
- **原生热重载**：修改你的 C++ 代码并刷新浏览器。Loyal 会检测到文件变化，自动重新编译 DLL 并无缝热替换，全程不中断服务器连接。
- **原生 UI 渲染**：提供声明式 UI 语法，直接转译为纯正的 HTML，支持 `button`、`input`、`image` 以及内联 `css` 等组件。
- **编译期蓝图**：`.loyalbp` 的 layout、view、component 与带类型 class 会变成同一个 JIT DLL 里的普通 C++17 函数和结构体，默认 HTML 转义，没有模板运行时。
- **内置安全沙箱（开箱即用的 OJ）**：包含基于 `CreateProcess` 和 `WaitForSingleObject` 的进程级沙箱，能够强制执行时间限制（TLE），完美拦截死循环导致的服务器崩溃。
- **可选原生插件**：用带版本号的 C ABI 加载自编译 DLL（middleware / debugger / backend），并附带浏览器版 `devpanel`，可查看路由、原始请求、事件流和调试控制台。

## 技术栈

- **编程语言**：C++17
- **网络底层**：纯 WinSock2 API
- **并发模型**：自定义线程池（`std::thread`、`std::condition_variable`）
- **编译器**：MSVC（通过后台静默调用 `cl.exe` 进行 JIT）
- **模板**：编译期把 `.loyalbp` 生成为 C++17 函数/结构体，没有运行时模板引擎

## 仓库结构

```txt
include\                 宿主源码、app.loyal、loyal\plugin_api.hpp 与 plugin_manager.hpp
include\loyal_blueprint.hpp  .loyalbp 解析、校验与 AST
include\Loyal.exe        编译出的宿主（Git 忽略）
examples\blueprint\      独立的 .loyalbp 示例（app.loyal + blueprints\admin.loyalbp）
Plugin\                  插件源码 + build_plugins.bat（另附 devpanel.dll 便于直接使用）
Plugin\devpanel\         GUI 调试面板插件源码
Bin\                     JIT 产物（loyal_app_v*.dll），Git 忽略
dist\                    打包产物，Git 忽略
Temp\                    本地测试沙箱，Git 忽略
```

## 快速开始

### 环境准备

- Windows 操作系统
- Visual Studio Build Tools 2022 (MSVC)

### 编译主程序

在仓库根目录打开 **Developer PowerShell for VS 2022**，编译宿主服务器：

```powershell
cl /nologo /EHsc /std:c++17 /utf-8 /MT /Fe:include\Loyal.exe include\Loyal.cpp ws2_32.lib
```

宿主是单个翻译单元，头文件与其同级的 `include\` 目录下；插件是独立 DLL（见下文“插件”），全部示例用 `Plugin\build_plugins.bat` 编译。

### 运行

```powershell
.\include\Loyal.exe run .\include\app.loyal
```

`run` 支持以下参数（顺序无关）：

| 参数 | 含义 |
| --- | --- |
| `port:1234` | 覆盖 `servers:` 声明的端口 |
| `--host 0.0.0.0` | 绑定地址（默认 `127.0.0.1`；单改这一项**不会**放开 LPC） |
| `--plugin-dir <dir>` | 插件扫描目录 |
| `--plugin <dll>` | 额外加载一个 DLL |
| `--plugin-optional` | 声明插件失败降级为警告 |
| `--no-plugin` | 跳过全部插件 |
| `--release` | 禁用 LPC / `/__loyal/plu` / 面板采集 |

其他命令：

```powershell
.\include\Loyal.exe build .\include\app.loyal     # 只编译路由到 Bin\loyal_app_v0.dll
.\include\Loyal.exe version
```

蓝图示例（默认不开启 `loyal.debug:on`）：

```powershell
cd .\examples\blueprint
..\..\include\Loyal.exe run app.loyal
# http://127.0.0.1:8300/       首页 view
# http://127.0.0.1:8300/admin  控制器路由 + mount 前缀
```

进程必须能调用 `cl.exe`（见“环境准备”）；启动时与每次热重载都会 JIT 编译。

## 打包
```powershell
.\include\Loyal.exe package .\include\app.loyal -o dist\Demo
```

产物包含 `loyal.exe`、`.loyal` 文件、可选 `public/` 和 `run.bat`。目标机器仍需要 MSVC `cl.exe` 在 PATH 中用于 JIT。

放在名为 `dist` 目录里的 exe 会自动进入**发布模式**：LPC、`/__loyal/plu` 与调试面板采集全部关闭，启动 `_plu` 命令跳过并告警。等价方式：`--release` 或 `LOYAL_RELEASE=1`。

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
- `loyal.debug:on` 开启 LPC 调试；`loyal.debug.onlyport:off` 额外允许非回环来源访问 LPC（仍需 PIN）。
- `servers:` 指定端口。
- button 支持 `?id:"..."` 和 `?jump.web.get:"/path"`。
- 顶层 `_plu"命令"` 在启动时执行一条插件快捷命令（不能出现在路由块或 `code.cpp{}` 内）。
- 顶层 `include path form plugin="插件.dll 路径"` 显式声明插件；一条都不写时自动扫描 `Plugin\*.dll`。
- 顶层 `include blueprint="blueprints/admin.loyalbp"` 导入 `.loyalbp` 蓝图（相对路径、只认 `.loyalbp`、禁止 `..`），详见[蓝图与模板](#蓝图与模板loyalbp)。

## 蓝图与模板（`.loyalbp`）

蓝图是**编译期**能力，不是运行时引擎。Loyal 会把导入的 `.loyalbp` 与入口 `.loyal` 一起解析，把 layout / view / component 生成普通 C++17 函数、把 class 生成结构体，写进和路由相同的 `Bin\loyal_temp.cpp`，再由 JIT 编成正常的原生 DLL。没有 VM、没有字节码解释器，也没有第三方模板引擎。

### 导入蓝图

```loyal
.loyal
servers:8300
include blueprint="blueprints/admin.loyalbp"
```

- 只能写在顶层，和 `servers:` / `bind:` / `loyal.debug:` 同级；出现在路由块或 `code.cpp{}` 内是语法错误。
- 路径相对当前 `.loyal` 文件，必须以 `.loyalbp` 结尾，禁止绝对路径和 `..`，解析后的文件必须位于入口 `.loyal` 所在目录内。
- 可以写多条，按声明顺序加载；同一路径重复声明会被忽略并输出 `[Parser] warning: duplicate include blueprint="..."`（保留首次）。
- 多个蓝图共用一套命名空间：不同蓝图里出现同名 layout / view / component / class 会编译报错。需要覆盖时用 `extends blueprint="..."`，不要靠导入两个文件重定义同一个 view。
- 完全没有 `include blueprint` 的 `.loyal` 生成的代码与之前完全一致。

### 文件结构

```loyalbp
blueprint:admin
mount:"/admin"
extends blueprint="base.loyalbp"

layout:main {
<!doctype html>
<html><body>{{ slot:content }}</body></html>
}

view:home extends layout="main" {
<h1>{{ heading }}</h1>
<p>{{ message }}</p>
<div>{{{ raw_html }}}</div>
{{> card title="Card" body="Body" }}
}

component:card {
<div class="card"><h2>{{ title }}</h2><p>{{ body }}</p></div>
}

class:User {
    field name sb
    field age ib
}

class:HomeController {
    route get:"/" -> view:"home"
}
```

- `blueprint:<name>` 必写；名字允许 `A-Z a-z 0-9 _ -`。
- `mount:"/前缀"` 可选。重复斜杠会被合并；`.`、`..`、`?`、`#` 和空格会被拒绝。它只给本蓝图（含 `extends` 继承来）的控制器路由加前缀，不会覆盖 `.loyal` 里已有的显式路由。
- `extends blueprint="..."` 可选，可以多层。路径相对子蓝图，同样只认 `.loyalbp`、禁止 `..`、必须留在项目目录内。子蓝图会覆盖同名 layout / view / component / class；覆盖 class 时会连同父蓝图的控制器路由一起丢掉。循环 `extends` 会报错并打印链路。
- 指令行支持 `;`、`//` 和 `/* ... */` 注释；模板正文原样保留，所以 HTML/CSS/JS 注释不会被删。

### 模板

`layout`、`view`、`component` 正文里只解析这几种形式：

| 语法 | 含义 |
| --- | --- |
| `{{ name }}` | 插入变量，默认 HTML 转义（`& < > " '`） |
| `{{{ name }}}` | 原样插入变量；显式 raw，仅用于可信 HTML |
| `{{ slot:content }}` | layout 里预留的 view 插入点（本版本唯一插槽） |
| `{{> card title="Card" }}` | 调用 component；参数必须是双引号字面量 |

其余内容逐字节原样输出，包括 CSS、JS、`<script>` 和 HTML 注释。其它形态的 `{{ ... }}`（空、`{{ name + 1 }}`、未闭合、未知插槽名）都会以 `文件:行:列` 报错并终止构建。

- 插值名必须是标识符（`A-Z a-z 0-9 _`，不能以数字开头）。变量不存在时渲染为空字符串，不会报错。
- 没有 `extends layout="..."` 的 view 独立渲染。声明了 layout 时，layout 必须存在且包含 `{{ slot:content }}`，view 正文会原样插到该位置（此时 view 自己的变量已经转义完毕）。
- view 和 component 不能声明插槽；layout 只能用 `{{ slot:content }}`。
- component 先继承调用方传入的变量，再应用自己的字面量参数，所以 `{{> card title="Card" }}` 里既能用 `title=Card`，也能用 view 已有的变量。component 可以调用同一程序里声明的其它 component。

区块正文在第一条“只有 `}`”的行结束。解析器会跟踪 CSS/JS 里的花括号，所以多行样式表可以正常写；如果确实要输出一个不配对的 `}`，请把它和文字放在同一行。

### 类与控制器路由

`class:Name { ... }` 只接受两种成员：`field` 和 `route`：

```loyalbp
class:User {
    field name sb
    field age ib
}

class:HomeController {
    route get:"/" -> view:"home"
    route post:"/save" -> view:"home"
}
```

| 字段类型 | 生成的 C++ 类型 |
| --- | --- |
| `ib` | `int16_t` |
| `lib` | `int64_t` |
| `fb` | `float` |
| `db` | `double` |
| `sb` | `std::string` |
| `lsb` | `std::wstring` |

结构体会生成在所有路由函数之前，所以在任意 `code.cpp{}` 里都能直接写 `User user; user.name = "Loyal"; user.age = 19;`。数值字段默认初始化为 0。class 名必须是合法、非保留的 C++ 标识符；字段名不能重复，也不能用保留标识符。

控制器路由会进入同一张路由表：`mount:"/admin"` 下的 `route get:"/" -> view:"home"` 对应 `GET /admin`，`route post:"/save"` 对应 `POST /admin/save`。它不带请求变量，因此固定调用 `loyal_render("view", {})`。方法只允许 `get` 和 `post`；路径会规范化；重复路径、同一路径配两个方法、或与 `.loyal` 已有路由冲突，都会编译报错。

### 在 `code.cpp{}` 里渲染

`loyal_render` 是围绕 `loyal_render_impl` 生成的宏：

```cpp
loyal_render("home", {
    {"heading", "Loyal"},
    {"message", "<b>escaped</b>"},
    {"raw_html", "<b>raw</b>"}
});
```

- view 名必须是编译期可确定的字符串字面量；`static_assert(loyal_view_exists(view))` 会把未知 view 变成 C++ 构建错误（`loyal_render: unknown view`）。
- 值类型是 `std::string`；数字用 `std::to_string` 转换。
- 输出写进当前响应流，可以和 `loyal_text`、`loyal_tag`、`loyal_css` 按调用顺序混用。
- `loyal_render` 不接收请求上下文、Debugger PIN 或 Cookie，只使用你显式构造的数据。

### 诊断

蓝图错误在任何 DLL 生成之前以 `文件:行:列` 报出：

```txt
blueprints/bad.loyalbp:21:1: duplicate controller route "get /"
blueprints/bad.loyalbp:8:1: unknown component "missing_component"
blueprints/bad.loyalbp:11:1: layout "no_content" has no {{ slot:content }}
blueprints/bad.loyalbp:20:1: blueprint route "/" conflicts with an existing .loyal route
line 3: blueprint path must not contain '..'
blueprints/a.loyalbp:1:1: circular blueprint extends/include detected: a.loyalbp -> b.loyalbp -> a.loyalbp
```

构建会终止且不生成产物。`loyal_render` 传了未知 view 时，检查发生在后一步的 C++ 编译期，因为那是 `static_assert`。

### 示例与边界

`examples\blueprint\` 是独立示例：`app.loyal` 导入 `blueprints\admin.loyalbp`，提供 `/` 与 `/admin`，默认没有 `loyal.debug:on`。

```powershell
cd .\examples\blueprint
..\..\include\Loyal.exe build app.loyal
..\..\include\Loyal.exe run app.loyal
```

本版本尚未实现：模板循环与条件、`content` 之外的命名插槽、layout 再继承 layout、控制器路由自动绑定请求变量。需要请求逻辑时，写普通 `.loyal` 路由，在其中调用 `loyal_render` 并使用生成的 class。单独修改 `.loyalbp` 不会触发热重载（watcher 只看入口 `.loyal`），保存一次 `.loyal` 或重启进程即可。

安全说明：模板只能插入字符串、调用已声明的 component、填充插槽；不能执行 C++/LMSL/shell，不能读文件，也拿不到 Debugger PIN 或 Cookie。`{{ var }}` 默认转义 HTML，`{{{ raw }}}` 是唯一不转义出口，绝不要喂不可信输入。

## Loyal Post Command（LPC）

在 .loyal 中开启：

```loyal
loyal.debug:on
```

启动时终端会用黄色高亮框打印本次进程的 Debugger PIN：

```txt
  ============================================================
     LPC DEBUGGER PIN  :  XXXX-XXXX
     remote LPC allowed (loyal.debug.onlyport:off)
     5 wrong PIN attempts lock LPC for 60 seconds
  ============================================================
```

LPC 默认只接受回环请求。想允许其他主机访问，在 `.loyal` 顶层加 `loyal.debug.onlyport:off`——PIN 仍然必填，连续错 5 次锁定 60 秒。

可通过 POST 字段 `_loyal.cmd`、`_loyal.pin`，或 Header `X-Loyal-Cmd`、`X-Loyal-Pin` 发送：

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
- `_plu"插件命令"` — 分发一条插件快捷命令（见下文“插件快捷命令”）

调试 HTTP 端点：`POST /__loyal/plu`，带 `X-Loyal-Pin` 与 `X-Loyal-Cmd`（或把命令当原始 body）即可发送插件快捷命令。它和 LPC 共用同一套 PIN、回环/`onlyport` 规则与锁定策略，PIN 连续错误 5 次锁定 60 秒。

## 插件（可选 DLL 插件）

Loyal 可以在启动时加载可选的原生 DLL 插件。没有插件时，行为与原版完全一致。

- **零第三方依赖**：只用 Win32（`LoadLibraryA` / `GetProcAddress` / `FreeLibrary`）和 `include/loyal/plugin_api.hpp`。
- **只认 `.dll`**：插件目录只加载 `.dll`，`--plugin` 传其它扩展名会被拒绝（`is not a .dll file ... skipped`）。
- **安全由使用者负责**：插件与宿主同进程运行，Loyal 只负责加载与故障隔离，不做来源校验或沙箱；放哪些 DLL、是否信任，由你自己决定。
- **位置**：按顺序尝试 `<exe 目录>\Plugin\` → `<exe 目录>\..\Plugin\` → `<工作目录>\Plugin\`，用第一个真实存在的目录扫描（所以 `Loyal.exe` 在 `include\`、插件在仓库根 `Plugin\` 也能加载）。
- **故障隔离**：加载失败、ABI 版本不匹配、缺少必需导出、`init` 失败或抛异常的插件只会打印警告并被跳过，服务继续运行。
- **线程**：钩子会被请求线程池并发调用，插件必须线程安全；插件导出函数内部也必须自己 `try/catch`。宿主对调试事件与日志加锁串行化。
- **隐私**：宿主绝不下发或打印 Debugger PIN、LPC 凭据、Cookie 原文；传给插件的路径已剥离查询串（只用 `has_query` 标记是否存在）。

```powershell
.\include\Loyal.exe run .\include\app.loyal     # .loyal 无声明时自动扫描 Plugin\*.dll
.\include\Loyal.exe run .\include\app.loyal --plugin-dir D:\MyPlugins
.\include\Loyal.exe run .\include\app.loyal --plugin middleware.dll
.\include\Loyal.exe run .\include\app.loyal --plugin-optional    # 声明插件加载失败降级为警告
.\include\Loyal.exe run .\include\app.loyal --no-plugin          # 跳过所有插件，逐条声明给出警告
```

在 `.loyal` 中声明插件路径（只能在顶层；路由块或 `code.cpp{}` 内出现是语法错误）：

```loyal
include path form plugin="..\Plugin\middleware.dll"
include path form plugin="D:\Loyal\Plugin\debugger.dll"
```

语法规则：

- 固定写法 `include path form plugin="路径"`：路径必须加双引号，且必须以 `.dll` 结尾。
- 路径可以是绝对路径，也可以是相对 `.loyal` 所在目录的路径（找不到时再按工作目录试一次）。
- 路由块或 `code.cpp{}` 内出现声明视为语法错误；存在解析错误时宿主拒绝构建/启动。
- 重复声明（包括 `..\Plugin\a.dll` 与 `.\..\Plugin\a.dll` 这类等价写法）去重，保留首次并输出 `[Parser] warning`。
- 只要声明了至少一条，就进入**显式清单模式**：只按声明顺序加载这些路径，插件目录里未声明的 DLL 不再扫描。
- **一条声明都没有时，行为交回 `PluginManager`**：自动扫描候选 `Plugin\` 目录里的全部 `.dll`。
- 找不到文件时，报错会列出实际解析到的路径。

显式清单模式的失败策略：文件缺失、扩展名不是 `.dll`、32/64 位架构不匹配、ABI 不匹配、缺少导出、`init` 失败，都属于 **Error 并阻止启动**。`--plugin-optional` 会把它们降级为警告并继续服务；`--no-plugin` 跳过全部插件，并对每条声明各输出一条警告。

**架构（x64 / x86）**：32 位进程只能加载 32 位 DLL，64 位进程只能加载 64 位 DLL，所以两套构建可以同时放在一起：

- `Plugin\<name>.dll` 是 x64 版，`Plugin\<name>_x86.dll` 是 x86 版，`Plugin\build_plugins.bat` 会一次编出两套。
- 声明的路径位数和宿主不一致时，会自动换用同目录的 `<base>_x64.dll` / `<base>_x86.dll`，并打一条警告说明实际加载的是哪个文件。
- 自动扫描只加载与宿主匹配的那一份，另一份静默忽略。
- 两套都没有匹配版本时才阻止启动，并明确写出 `"devpanel.dll" is a 64-bit (x64) DLL but this Loyal.exe is 32-bit (x86) ... and no matching-architecture build was found`，不再是 `Win32 error 193`。

ABI v2（`include/loyal/plugin_api.hpp`，`LOYAL_PLUGIN_ABI_VERSION = 2`）：

- 必需导出：`loyal_plugin_info`、`loyal_plugin_init`、`loyal_plugin_shutdown`。
- 可选钩子：`on_request`、`on_response`、`on_debug_event`，以及用于插件快捷命令的 `loyal_plugin_on_command(cmd, out_buf, out_size)`。
- `info` 包含 `abi_version`、`name`、`version`、`type`（`middleware` / `debugger` / `backend`）。ABI 2 目前还没有"接管后端"的回调，`backend` 插件可以像 `devpanel` 那样自己起一个辅助端点，但不得改变 Loyal 内置 HTTP 行为。
- ABI 2 把原始流量交给插件：请求侧 `method` / `path`（含查询串）/ `query` / `client_ip` / `http_version` / `headers` / `body`，响应侧 `status` / `headers` / `body` / `body_bytes` / `duration_us` / `matched`。宿主对请求体、响应体各截断到 64 KB，并用 `*_truncated` 标记。

示例插件在 `Plugin\middleware`、`Plugin\debugger` 与 `Plugin\devpanel`，用 `Plugin\build_plugins.bat` 编译。仓库内附带预编译的 x64 `Plugin\devpanel.dll`（1.6.0），没有编译器也能直接开面板；x86 或改过插件源码时请自行重编。

`devpanel` 是 Flask Debug Toolbar 风格的 **带 GUI 的 backend 调试面板**：插件自己起一个小 HTTP 面板（默认只监听回环地址，可由插件命令重绑），Loyal 主 HTTP 路径完全不变。功能包括：总请求/错误率/平均/P50/P95/最大值、60 秒 QPS、流量、路由与热重载计数、服务运行时长与面板运行时长（各自带启动时间），以及紧凑图表区——带 P95 参考线和逐点悬停详情的延迟折线/面积图、最近 60 秒 QPS 柱状图、状态环形图、方法分布条，每张图都有最大宽度，不会横向拉满整行；可排序的请求表（文本/方法/状态类/最小耗时/只看错误/只看命中路由过滤）；详情抽屉（原始请求头、请求体、响应头、响应体、自动生成的 `curl`、完整 JSON，都能一键复制）；路由表（命中数/平均/P95/错误，点击即可按该路由过滤请求）；事件流（启停、路由表、热重载、LPC 状态码、插件生命周期）；CSV/JSON 导出、清空、暂停、刷新间隔、深浅色主题。整页**中英双语**（右上 `EN` / `中文`，选择记在浏览器 localStorage），页头只有文字、没有图标块。采集内容是**原始数据、不脱敏**（ABI 2），因此面板只绑 `127.0.0.1`，最多留 500 条请求、每个头/体字段最多 8 KB。**只有 `.loyal` 开了 `loyal.debug:on` 时才采集数据**；没开调试时页面显示锁定提示和具体开启方法，不记录任何请求。

**面板令牌（devpanel 1.6.0）**：每次启动都会在终端高亮框里打印随机 `PANEL TOKEN`。浏览器每个标签页输入一次，令牌存在 `sessionStorage`，之后所有 `/api/*` 请求都带 `X-Loyal-Panel-Token`；旧页面或没有令牌的请求只会拿到 401，既读不到流量也发不了命令。同一来源连续 5 次错误锁 60 秒；用 `devpanel.token:rotate` 换令牌会同时清掉锁定。令牌不出现在 HTML 里、不写磁盘，也**不是**应用的 Debugger PIN。

最后一个标签 **调试命令** 可以直接从浏览器发 LPC 调试命令（`servers.shutdown`、`servers.reboot`、`status:"200"`、`ban`/`unban`/`kick`、`exc`、`system`、`kill`、`return`、`jump`，另有自由输入框）。启用条件是 `.loyal` 同时有 `loyal.debug:on` 和顶层 `loyal.debug.onlyport:off`；缺任一条，这一页只显示说明块，`POST /api/lpc` 直接返回 403。PIN 在页面上临时输入、只留内存、每次请求带一次，不写盘也不进控制台；命令由面板在本机回环转发到应用端口，浏览器不需要直连应用、也没有跨端口 CORS 问题。调试完可用 `servers.shutdown` 直接关服务。

怎么打开：

1. 启动后终端会打印一个框，里面有面板地址和 `PANEL TOKEN`（默认 `http://127.0.0.1:8140/`）
2. 在本机浏览器访问该地址，把令牌粘进解锁框（面板是独立端口，应用仍占 8000/8100）
3. 想启动即自动打开浏览器：先设 `LOYAL_DEVPANEL_OPEN=1`，令牌仍然需要输入一次

```powershell
.\include\Loyal.exe run .\include\app.loyal    # app.loyal 里写 include path form plugin=...，并加 loyal.debug:on
# 浏览器打开 http://127.0.0.1:8140/
$env:LOYAL_DEVPANEL_PORT = 8141      # 改面板端口
$env:LOYAL_DEVPANEL_OPEN = 1         # 启动后自动开浏览器
$env:LOYAL_DEVPANEL_BIND = 0.0.0.0   # 只有需要从别的机器看面板时才设
```

端点（除 `POST /api/auth` 外，所有 `/api/*` 都要 `X-Loyal-Panel-Token`，直接下载可用 `?token=`）：`GET /`（HTML，不需要令牌）、`POST /api/auth`（`{"token":"..."}` → `{ok:true}`）、`GET /api/state`（快照：统计、路由、最近请求元信息、事件、带时间差的延迟序列、5 秒一桶的 QPS，以及 `debug` / `lpc_remote` / `panel_bind` 开关状态）、`GET /api/request?id=N`（单条请求，含头/体/curl）、`POST /api/lpc`（转发一条 LPC 命令到应用端口，body 为 `{"pin":"...","cmd":"..."}`）、`POST /api/plu`（转发一条插件快捷命令，body 同上）、`GET /api/export`（整份 JSON 下载）、`POST /api/clear`、`POST /api/clear-events`、`GET /favicon.ico`（204）。响应统一带 `no-store`、`nosniff`、`DENY` 防嵌套和同源 CSP。面板默认绑 `127.0.0.1` 并用 `SO_REUSEADDR` + 回环探测（能跨过 `TIME_WAIT`，同时拦住真正的重复实例），监听地址可在运行时由插件命令重绑。细节见 `Plugin\README.md`。

### 插件快捷命令（`_plu`）

插件想暴露给开发者的任何操作，都可以写成一条**插件快捷命令**。Loyal 只做鉴权、分发、异常隔离和记录，不解析命令语义：

- `.loyal` 顶层：`_plu"devpanel.status"`，插件加载完成后按文件顺序执行一次；不允许出现在路由块或 `code.cpp{}` 内。
- LPC：像普通调试命令一样发送 `_plu"devpanel.status"`（同一个 PIN、同样 5 次错误锁 60 秒）。
- HTTP：`POST /__loyal/plu`，带 `X-Loyal-Pin: <pin>` 与 `X-Loyal-Cmd: <命令>`（也可以把命令直接当原始 body 发）。
- 面板：**调试命令**页新增“插件快捷命令”输入区，前端 POST `/api/plu`，面板再回环转发到 `/__loyal/plu`；这里 `_plu"..."` 包装可写可不写。

分发规则：按插件声明顺序依次询问，`loyal_plugin_on_command` 返回 `0` 表示不认识、继续问下一个，`>0` 表示已处理，`<0` 表示失败。每次调用 2 秒超时、4 KB 输出缓冲并带越界哨兵，且在独立线程执行，所以某个插件卡死/崩溃只影响这一条命令（该插件的命令入口随后被冻结），不会拖死 HTTP 服务。审计日志记录来源 IP、插件名、命令和结果：`[PLU] from 127.0.0.1 plugin=devpanel cmd="devpanel.status" result=ok (0 ms)`。PIN 与 Cookie 原文不会传给插件，也不会写进日志。

`devpanel` 实现了 `devpanel.status`、`devpanel.ping`、`devpanel.token`（只回显掩码）、`devpanel.token:rotate`（生成新令牌、清掉锁定、旧令牌立即失效）、`devpanel.bind:<ipv4>`、`devpanel.remote:on` 和 `devpanel.remote:off`。`remote:on` 会把面板监听重绑到 `0.0.0.0:8140`，让其它机器也能打开；没有 `loyal.debug:on` 时拒绝执行。远程浏览器仍然要面板令牌，发命令还要 Debugger PIN。`remote:off` 恢复只监听本机。面板展示原始流量，所以把面板开到局域网是明确的高风险操作。

**责任声明**：插件快捷命令执行的是 DLL 作者写的代码，其副作用与安全后果由插件开发者负责；Loyal 只负责鉴权、分发、失败隔离和记录。请只加载自己编译的插件。

**发布/打包模式**：`--release`、`LOYAL_RELEASE=1`，或 `Loyal.exe` 位于名为 `dist` 的目录时，所有调试端点（`LPC`、`/__loyal/plu`、面板采集）全部禁用，启动 `_plu` 命令也会跳过并打一条警告，普通路由照常工作。

宿主仍然不会把 Debugger PIN、LPC 凭据、Cookie 原文当作事件字段传给插件（LPC 事件只有状态码）；但原始 HTTP 抓包不脱敏，如果客户端自己把密钥写进请求头或表单，插件和面板就能看到。


优雅退出：通过 LPC 执行 `servers.shutdown`，或在控制台按一次 Ctrl+C，都会先停止接收循环，让每个插件的 `shutdown` 执行并释放 DLL 句柄；再按一次 Ctrl+C 才强制结束进程。

## 架构概览

1. 解析器读取 `.loyal`，提取路由和 UI 声明，`code.cpp{}` 保持原始 C++，并解析所有导入的 `.loyalbp` 蓝图。

2. 转译器生成 `Bin\loyal_temp.cpp`，包含 HTTP 上下文、输出流捕获、沙箱辅助函数、蓝图 class 结构体、layout/view/component 函数、`loyal_render` 和路由函数。

3. JIT 调用 `cl.exe` 生成 `Bin\loyal_app_vN.dll`。

4. 加载器缓存 DLL，通过路由表分发请求。

5. 热重载构建新 DLL 并安全替换状态；旧 DLL 在释放后删除。

## 版权信息
Copyright (c) 2026 Creative Gears / Trollface1145.
All rights reserved.


