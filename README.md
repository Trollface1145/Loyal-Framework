# Loyal Web Framework

[简体中文](README-zh_cn.md)

> "Take it a little lighter."

Loyal is a pure native, high-performance web framework built entirely from scratch in C++17. 
Unlike traditional web frameworks that rely on scripting engines or heavy runtimes, Loyal uses a **JIT (Just-In-Time) compilation engine** to compile your C++ backend logic into dynamic link libraries (DLL) on the fly, offering extreme performance and hot-reloading capabilities.

**Current release: `1.19.0-Build 01-20261227-Beta`.** Run `Loyal.exe version` to confirm which build you have. The feature set in this document matches that build.

## What is in 1.19.0

- JIT route compilation with thread-safe hot reload (`code.cpp{}` blocks, no restart).
- Declarative HTML/UI syntax: `tag:`, `text:`, `button`, `input`, `image`, inline `css`, cookies, query/form helpers.
- LMSL blueprints (`.loyalbp`): layouts, views and components with escaped `{{ var }}` / explicit `{{{ raw }}}`, typed class structs, controller routes and `loyal_render`, all transpiled to plain C++17 (no VM, bytecode or third-party template engine).
- Built-in process sandbox (OJ judge): `judge_code()` with time limit and output capture.
- LPC debug console with a per-process Debugger PIN, 5-failure lock and optional remote access.
- Optional DLL plugin system (ABI 2), plugin quick commands (`_plu`), sample middleware/debugger plugins and the `devpanel` GUI debugger.
- `devpanel` 1.6.0: per-process panel token for every `/api/*` call (5-failure lock, rotate on restart), latency/QPS/status/method charts with hover details, and the Debugger PIN printed in a highlighted startup banner.
- `loyal build`, `loyal package`, `loyal version`, and a `dist\`-based release mode that disables every debug endpoint.

## ⚠️ SECURITY WARNING

**Loyal can be debugged on your computer (including some dangerous debug commands) and run C++ code!!!**

- Loyal can execute arbitrary C++ code on your device. When using Loyal Post Command for debugging, please pay attention to your environment's safety.

## Why Loyal?

Most modern web frameworks are bloated. They require Node.js environments, massive `node_modules` folders, or cross-platform wrappers. Loyal takes a different approach:

- **Zero Dependencies**: Built purely on top of WinSock2 and the Windows API. No third-party web libraries.
- **JIT Compilation**: Your routes and logic are compiled directly to machine code (DLL) on the fly, bypassing interpretation overhead.
- **Hot Reload**: Modify your C++ code and refresh your browser. Loyal detects file changes, recompiles the DLL, and hot-swaps it without dropping the server connection.
- **Native UI Rendering**: Features a declarative UI syntax that transpiles directly into HTML, supporting components like `button`, `input`, `image`, and inline `css`.
- **Compile-time Blueprints**: `.loyalbp` layouts, views, components and typed classes become ordinary C++17 functions and structs in the same JIT DLL — default HTML escaping, no template runtime.
- **Built-in Sandbox (OJ Ready)**: Includes a process-level sandbox using `CreateProcess` and `WaitForSingleObject`, capable of enforcing time limits (TLE) and preventing infinite loop crashes.
- **Optional Native Plugins**: Load your own DLLs (middleware / debugger / backend) with a versioned C ABI, plus a browser-based `devpanel` that shows routes, raw requests, events and a debug console.

## Tech Stack

- **Language**: C++17
- **Network Layer**: Pure WinSock2 API
- **Concurrency**: Custom Thread Pool (`std::thread`, `std::condition_variable`)
- **Compiler**: MSVC (via `cl.exe` JIT invocation)
- **Templates**: compile-time `.loyalbp` to C++17 functions/structs, no runtime template engine

## Repository layout

```txt
include\                 host sources, app.loyal, loyal\plugin_api.hpp + plugin_manager.hpp
include\loyal_blueprint.hpp  .loyalbp parser, validation and AST
include\Loyal.exe        built host (ignored by Git)
examples\blueprint\      standalone .loyalbp demo (app.loyal + blueprints\admin.loyalbp)
Plugin\                  plugin sources + build_plugins.bat (+ devpanel.dll for convenience)
Plugin\devpanel\         GUI debugger plugin source
Bin\                     JIT output (loyal_app_v*.dll), ignored by Git
dist\                    packaged output, ignored by Git
Temp\                    local test sandboxes, ignored by Git
```

## Quick Start

### Prerequisites

- Windows OS
- Visual Studio Build Tools 2022 (MSVC)

### Build

Open **Developer PowerShell for VS 2022** at the repository root and compile the host:

```powershell
cl /nologo /EHsc /std:c++17 /utf-8 /MT /Fe:include\Loyal.exe include\Loyal.cpp ws2_32.lib
```

The host is a single translation unit; headers live next to it in `include\`. Plugins are separate DLLs (see [Plugins](#plugins-optional-dll-plugins)); build all samples with `Plugin\build_plugins.bat`.

### Run

```powershell
.\include\Loyal.exe run .\include\app.loyal
```

`run` accepts these arguments (order does not matter):

| argument | meaning |
| --- | --- |
| `port:1234` | override the port declared by `servers:` |
| `--host 0.0.0.0` | bind address (default `127.0.0.1`; this alone does **not** open LPC to the network) |
| `--plugin-dir <dir>` | plugin scan directory |
| `--plugin <dll>` | load one extra DLL |
| `--plugin-optional` | downgrade declared-plugin failures to warnings |
| `--no-plugin` | skip all plugins |
| `--release` | disable LPC / `/__loyal/plu` / debug panel capture |

Other commands:

```powershell
.\include\Loyal.exe build .\include\app.loyal     # compile routes to Bin\loyal_app_v0.dll only
.\include\Loyal.exe version
```

Blueprint demo (does not enable `loyal.debug:on`):

```powershell
cd .\examples\blueprint
..\..\include\Loyal.exe run app.loyal
# http://127.0.0.1:8300/       home view
# http://127.0.0.1:8300/admin  controller route + mount prefix
```

The process must run where `cl.exe` is reachable (see Prerequisites); JIT compilation happens at startup and on every hot reload.

## Package

```powershell
.\include\Loyal.exe package .\include\app.loyal -o dist\Demo
```

The output folder contains `loyal.exe`, the `.loyal` file, optional `public/` and `run.bat`. Target machines still need MSVC `cl.exe` in PATH for JIT compilation.

An exe that lives in a directory named `dist` automatically starts in **release mode**: LPC, `/__loyal/plu` and debug-panel capture are disabled, and startup `_plu` commands are skipped with a warning. Same effect: `--release` or `LOYAL_RELEASE=1`.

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
- `loyal.debug:on` enables LPC debugging; `loyal.debug.onlyport:off` additionally allows non-loopback LPC sources (PIN still required).
- `servers:` sets the port.
- button supports `?id:"..."` and `?jump.web.get:"/path"`.
- Top-level `_plu"command"` runs one plugin quick command at startup (never inside a route or `code.cpp{}`).
- Top-level `include path form plugin="path\to\plugin.dll"` declares plugins explicitly; with no declaration Loyal auto-scans `Plugin\*.dll`.
- Top-level `include blueprint="blueprints/admin.loyalbp"` imports a `.loyalbp` blueprint (relative path, `.loyalbp` only, no `..`); see [Blueprints and templates](#blueprints-and-templates-loyalbp).

## Blueprints and templates (`.loyalbp`)

Blueprints are a **compile-time** layer, not a runtime engine. Loyal parses every imported `.loyalbp` together with the entry `.loyal`, emits plain C++17 functions and structs into the same `Bin\loyal_temp.cpp` that already holds your routes, and the JIT compiles that file into the normal native DLL. There is no VM, no bytecode interpreter and no third-party template engine.

### Importing a blueprint

```loyal
.loyal
servers:8300
include blueprint="blueprints/admin.loyalbp"
```

- Top level only, next to `servers:` / `bind:` / `loyal.debug:`. A declaration inside a route block or `code.cpp{}` is a syntax error.
- The path is relative to the `.loyal` file, must end in `.loyalbp`, may not be absolute and may not contain `..`; the resolved file must stay inside the directory that holds the entry `.loyal`.
- Multiple imports load in declaration order. A repeated path is ignored with `[Parser] warning: duplicate include blueprint="..."` (first one wins).
- Separate blueprints share one namespace: duplicate layout/view/component/class names across them are compile errors. Use `extends blueprint="..."` to override instead of importing two files that redefine the same view.
- A `.loyal` file with no `include blueprint` generates exactly the same code as before.

### File structure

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

- `blueprint:<name>` is required; names accept `A-Z a-z 0-9 _ -`.
- `mount:"/prefix"` is optional. Repeated slashes are collapsed; `.` / `..` segments, `?`, `#` and spaces are rejected. It prefixes only controller routes declared in this blueprint (or inherited through `extends`), never existing `.loyal` routes.
- `extends blueprint="..."` is optional and can nest. The path is relative to the child blueprint and follows the same `.loyalbp` / no-`..` / project-root rules. A child overrides same-name layouts, views, components and classes; overriding a class also drops the parent's controller routes. Circular extends is a compile error that names the chain.
- Directives accept `;`, `//` and `/* ... */` comments. Template bodies are copied as written, so HTML/CSS/JS comments survive.

### Templates

Inside `layout`, `view` and `component` bodies, only these forms are interpreted:

| syntax | meaning |
| --- | --- |
| `{{ name }}` | insert a variable, HTML-escaped (`& < > " '`) |
| `{{{ name }}}` | insert a variable verbatim; explicit raw, trusted HTML only |
| `{{ slot:content }}` | layout insertion point for the view body (the only slot in this version) |
| `{{> card title="Card" }}` | call a component; arguments must be double-quoted literals |

Everything else is copied byte for byte, including CSS, JS, `<script>` and HTML comments. Any other `{{ ... }}` shape (empty, `{{ name + 1 }}`, unclosed, unknown slot name) fails the build with `file:line:column`.

- Interpolation names are identifiers (`A-Z a-z 0-9 _`, not starting with a digit). A missing variable renders as an empty string instead of failing.
- A view without `extends layout="..."` renders on its own. A view that extends a layout must name an existing layout, and that layout must contain `{{ slot:content }}`; the view body is inserted there verbatim, so its own variables are escaped before insertion.
- Views and components may not declare slots; layouts may only use `{{ slot:content }}`.
- Components inherit the caller's variables and then apply their own quoted arguments, so `{{> card title="Card" }}` sees `title=Card` plus everything the view already had. Components may call other components declared in the same program.

Block bodies end at the first line that contains only `}`. Curly braces inside CSS/JS are tracked, so a normal multi-line stylesheet works; keep a literal unbalanced `}` on the same line as its text.

### Classes and controller routes

`class:Name { ... }` accepts two members, `field` and `route`:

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

| field type | generated C++ type |
| --- | --- |
| `ib` | `int16_t` |
| `lib` | `int64_t` |
| `fb` | `float` |
| `db` | `double` |
| `sb` | `std::string` |
| `lsb` | `std::wstring` |

The struct is emitted before every route function, so `User user; user.name = "Loyal"; user.age = 19;` works in any `code.cpp{}`. Numeric fields are zero-initialized. Class names must be valid, non-reserved C++ identifiers; field names are unique and cannot be reserved identifiers.

A controller route becomes a normal route in the same route table. `route get:"/" -> view:"home"` under `mount:"/admin"` serves `GET /admin`; `route post:"/save"` serves `POST /admin/save`. It carries no request variables, so it always calls `loyal_render("view", {})`. Both `get` and `post` are allowed; paths are normalized; duplicate paths, a path used with two methods, or a path that already exists in the `.loyal` file are compile errors.

### Rendering from `code.cpp{}`

`loyal_render` is a generated macro around `loyal_render_impl`:

```cpp
loyal_render("home", {
    {"heading", "Loyal"},
    {"message", "<b>escaped</b>"},
    {"raw_html", "<b>raw</b>"}
});
```

- The view name must be a string literal known at compile time; `static_assert(loyal_view_exists(view))` turns an unknown view into a C++ build error (`loyal_render: unknown view`).
- Values are `std::string`; convert numbers with `std::to_string`.
- Output is written into the current response stream, so it can be mixed with `loyal_text`, `loyal_tag` and `loyal_css` in the order you call them.
- `loyal_render` does not receive the request context, Debugger PIN or cookies; pass only the data you explicitly build.

### Diagnostics

Blueprint errors are reported as `file:line:column` before any DLL is produced:

```txt
blueprints/bad.loyalbp:21:1: duplicate controller route "get /"
blueprints/bad.loyalbp:8:1: unknown component "missing_component"
blueprints/bad.loyalbp:11:1: layout "no_content" has no {{ slot:content }}
blueprints/bad.loyalbp:20:1: blueprint route "/" conflicts with an existing .loyal route
line 3: blueprint path must not contain '..'
blueprints/a.loyalbp:1:1: circular blueprint extends/include detected: a.loyalbp -> b.loyalbp -> a.loyalbp
```

The build stops with no artifact. Unknown views passed to `loyal_render` are caught one step later by the C++ compiler, because that check is a `static_assert`.

### Example and limits

`examples\blueprint\` is a standalone demo: `app.loyal` imports `blueprints\admin.loyalbp` and renders `/` and `/admin`, without enabling `loyal.debug:on`.

```powershell
cd .\examples\blueprint
..\..\include\Loyal.exe build app.loyal
..\..\include\Loyal.exe run app.loyal
```

Not implemented in this version: template loops and conditions, named slots beyond `content`, layout extending another layout, and automatic request-variable binding in controller routes. Put request logic in a normal `.loyal` route, call `loyal_render` there and use the generated classes. Editing a `.loyalbp` alone does not trigger hot reload (the watcher tracks the entry `.loyal`); save the `.loyal` or restart the process.

Security notes: templates can only interpolate strings, call declared components and insert slot content. They cannot execute C++/LMSL/shell, read files, or reach the Debugger PIN or cookies. `{{ var }}` escapes HTML by default; `{{{ raw }}}` is the only way to emit unescaped markup, so never feed it untrusted input.

## Loyal Post Command (LPC)

Enable in `.loyal`:

```loyal
loyal.debug:on
```

At startup the terminal prints a highlighted, boxed per-process Debugger PIN (yellow text):

```txt
  ============================================================
     LPC DEBUGGER PIN  :  XXXX-XXXX
     remote LPC allowed (loyal.debug.onlyport:off)
     5 wrong PIN attempts lock LPC for 60 seconds
  ============================================================
```

LPC accepts loopback requests only. To allow other hosts, add the top-level line `loyal.debug.onlyport:off` — the PIN is still required, and five wrong PINs lock LPC for 60 seconds.

Send with POST fields `_loyal.cmd` and `_loyal.pin`, or headers `X-Loyal-Cmd` and `X-Loyal-Pin`:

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
- `_plu"plugin-command"` — dispatch a plugin quick command (see [Plugin quick commands](#plugin-quick-commands-_plu))

Debug HTTP endpoint: `POST /__loyal/plu` with `X-Loyal-Pin` plus `X-Loyal-Cmd` (or the raw body) sends a plugin quick command without touching LPC command parsing. Both paths share the same PIN, loopback/`onlyport` rule and lockout.

## Plugins (optional DLL plugins)

Loyal can load optional native plugins at startup. With no plugin installed, behavior is identical to a plain Loyal process.

- **Zero dependencies**: only Win32 (`LoadLibraryA` / `GetProcAddress` / `FreeLibrary`) plus `include/loyal/plugin_api.hpp`.
- **DLL only**: only `.dll` files are loaded; anything else passed to `--plugin` is rejected (`is not a .dll file ... skipped`).
- **Trust is up to you**: plugins run in-process with full local permissions. Loyal only loads and isolates failures — it does not verify origin or sandbox DLLs. Which DLLs go into `Plugin\` is your call.
- **Location**: `<exe dir>\Plugin\` → `<exe dir>\..\Plugin\` → `<working dir>\Plugin\`, using the first directory that actually exists (so a `Loyal.exe` inside `include\` still finds the repo-root `Plugin\`).
- **Fault isolation**: a plugin that fails to load, has a wrong ABI version, is missing required exports, fails `init`, or throws is skipped with a warning — the server keeps running.
- **Threading**: hooks are called concurrently from the request thread pool, so plugins must be thread-safe; plugin exports must also guard themselves with `try/catch`. The host serializes debug events and log output with a lock.
- **Privacy**: the host never passes or prints the Debugger PIN, LPC credentials, or raw cookies. Query strings are stripped from the path handed to plugins (`has_query` only flags their presence).

```powershell
.\include\Loyal.exe run .\include\app.loyal     # auto-scan Plugin\*.dll when .loyal declares nothing
.\include\Loyal.exe run .\include\app.loyal --plugin-dir D:\MyPlugins
.\include\Loyal.exe run .\include\app.loyal --plugin middleware.dll
.\include\Loyal.exe run .\include\app.loyal --plugin-optional    # downgrade declared-plugin failures to warnings
.\include\Loyal.exe run .\include\app.loyal --no-plugin          # skip every plugin, one warning per declaration
```

Declaring plugin paths in `.loyal` (top level only, before/after routes is fine, but never inside a route or `code.cpp{}`):

```loyal
include path form plugin="..\Plugin\middleware.dll"
include path form plugin="D:\Loyal\Plugin\debugger.dll"
```

Grammar rules:

- Exact form: `include path form plugin="path"` — the path must be double-quoted and must end in `.dll`.
- The path may be absolute, or relative to the directory holding the `.loyal` file (falling back to the working directory).
- Declarations inside a route block or inside `code.cpp{}` are syntax errors; the host refuses to build/start a file with parser errors.
- Duplicate declarations (including equivalent spellings such as `..\Plugin\a.dll` and `.\..\Plugin\a.dll`) are deduplicated with the first kept and a `[Parser] warning` emitted.
- Declaring at least one path switches to **explicit manifest mode**: exactly those paths are loaded, in declaration order; unlisted DLLs in the plugin directory are no longer scanned.
- **With no declaration at all, PluginManager's default behavior applies**: every `.dll` in the candidate `Plugin\` directory is auto-scanned.
- A missing file reports the resolved path(s) it actually tried.

Failure policy in manifest mode: a missing file, a non-`.dll` extension, a 32/64-bit architecture mismatch, ABI mismatch, missing exports, or a failed `init` is an **Error that blocks startup**. `--plugin-optional` downgrades those to warnings and keeps serving; `--no-plugin` skips all plugins and prints one warning per declaration.

**Architecture (x64 / x86)**: a 32-bit process can only load 32-bit DLLs, and a 64-bit process only 64-bit ones, so Loyal supports shipping both builds side by side:

- `Plugin\<name>.dll` is the x64 build, `Plugin\<name>_x86.dll` the x86 build; `Plugin\build_plugins.bat` produces both.
- A declared path whose bitness does not match the host falls back automatically to the sibling `<base>_x64.dll` / `<base>_x86.dll`, with a warning naming the file that was actually loaded.
- Auto-scan loads only the variant matching the host and ignores the other one quietly.
- If no matching build exists, startup fails with `"devpanel.dll" is a 64-bit (x64) DLL but this Loyal.exe is 32-bit (x86) ... and no matching-architecture build was found` instead of a bare `Win32 error 193`.

ABI v2 (`include/loyal/plugin_api.hpp`, `LOYAL_PLUGIN_ABI_VERSION = 2`):

- Required exports: `loyal_plugin_info`, `loyal_plugin_init`, `loyal_plugin_shutdown`.
- Optional hooks: `on_request`, `on_response`, `on_debug_event`, and `loyal_plugin_on_command(cmd, out_buf, out_size)` for plugin quick commands.
- `info` carries `abi_version`, `name`, `version`, `type` (`middleware` / `debugger` / `backend`). ABI 2 has no backend takeover callback yet, so a `backend` plugin may serve its own auxiliary endpoint (as `devpanel` does) without changing Loyal's built-in HTTP behavior.
- ABI 2 hands over the raw traffic: request `method` / `path` (query string included) / `query` / `client_ip` / `http_version` / `headers` / `body` and response `status` / `headers` / `body` / `body_bytes` / `duration_us` / `matched`. Bodies are capped at 64 KB by the host and flagged with `*_truncated`.

Example plugins live in `Plugin\middleware`, `Plugin\debugger` and `Plugin\devpanel`; build them with `Plugin\build_plugins.bat`. A prebuilt x64 `Plugin\devpanel.dll` (1.6.0) is committed so the panel works without a compiler; rebuild the folder yourself for x86 or after changing plugin code.

`devpanel` is a GUI debugger in the spirit of Flask's debug toolbar: a `backend`-type plugin that starts its own panel (loopback by default). Loyal's main HTTP path is untouched. It shows totals, error rate, avg/P50/P95/max latency, 60 s QPS, traffic, route/reload counters, service uptime and panel uptime (each with its start time), and a compact chart grid: a latency line/area chart with a P95 reference line and per-point hover details, a 60 s QPS bar chart, a status donut and method bars, each capped at a readable width instead of stretching across the window. It also has a sortable request table with text/method/status/min-duration/errors-only/matched-only filters; a detail drawer with raw request headers, request body, response headers, response body, generated `curl` and full JSON (each copyable); a route table with per-route hits/avg/P95/errors (click to filter requests); an event stream (server start/stop, route table, hot reload, LPC status codes, plugin lifecycle); plus CSV/JSON export, clear, pause, refresh interval and light/dark themes. The whole panel is bilingual (Chinese/English, `EN` / `中文` button, remembered per browser), and the page header is text only (no logo tile). Captured data is **raw and unmasked** (ABI 2), so the panel binds `127.0.0.1` only and keeps at most 500 requests with 8 KB per header/body field. **It only collects data when `loyal.debug:on` is set**; otherwise the page shows a locked notice with the exact line to add and nothing is recorded.

**Panel token (devpanel 1.6.0)**: every start prints a random `PANEL TOKEN` in a highlighted terminal box. The browser page asks for it once per tab, keeps it in `sessionStorage`, and sends it as `X-Loyal-Panel-Token` on every `/api/*` call; a stale tab with no or old token only gets 401 and cannot read traffic or send commands. Five wrong submissions from one client lock that client for 60 seconds (a rotating token clears the lock). The token never appears in the HTML, is not written to disk, and can be rotated with `devpanel.token:rotate`; it is **not** the app's Debugger PIN.

The last tab, **Console** (调试命令), sends LPC debug commands from the browser (`servers.shutdown`, `servers.reboot`, `status:"200"`, `ban`/`unban`/`kick`, `exc`, `system`, `kill`, `return`, `jump`, plus a free-form command box). It needs both `loyal.debug:on` and the top-level line `loyal.debug.onlyport:off` in the app `.loyal`; without them the tab shows only a gate explaining what to add, and `POST /api/lpc` answers 403. The PIN is typed into the page per session, kept in memory only, sent once per request, never logged to disk or console; the panel relays the command to the app port over loopback, so the browser never talks to the app directly. Exit the console with `servers.shutdown` when you are done.

How to open it:

1. Start Loyal; the terminal prints a boxed `URL` and `PANEL TOKEN` for the panel (`http://127.0.0.1:8140/` by default).
2. Open that URL in any browser on the same machine, paste the token into the unlock screen (the panel is a second port; your app keeps 8000/8100).
3. Want it opened automatically? Set `LOYAL_DEVPANEL_OPEN=1` before starting; the token still has to be entered once.

```powershell
.\include\Loyal.exe run .\include\app.loyal    # with "include path form plugin=..." and "loyal.debug:on"
# browser: http://127.0.0.1:8140/
$env:LOYAL_DEVPANEL_PORT = 8141      # move the panel
$env:LOYAL_DEVPANEL_OPEN = 1         # open the browser on startup
$env:LOYAL_DEVPANEL_BIND = 0.0.0.0   # only if you need the page from another machine
```

Endpoints (all `/api/*` except `POST /api/auth` require `X-Loyal-Panel-Token`, or `?token=` for direct downloads): `GET /` (HTML, no token needed), `POST /api/auth` (`{"token":"..."}` → `{ok:true}`), `GET /api/state` (snapshot: stats, routes, recent metadata, events, timeline with age, 5 s QPS buckets, `debug` / `lpc_remote` / `panel_bind` flags), `GET /api/request?id=N` (one request with headers, bodies and `curl`), `POST /api/lpc` (relay one LPC command to the app port; body `{"pin":"...","cmd":"..."}`), `POST /api/plu` (relay one plugin quick command; same body shape), `GET /api/export` (full JSON download), `POST /api/clear`, `POST /api/clear-events`, `GET /favicon.ico` (204). Responses carry `no-store`, `nosniff`, `DENY` framing and a same-origin CSP. The panel binds `127.0.0.1` with `SO_REUSEADDR` (a loopback probe refuses a real second instance but survives `TIME_WAIT`), and can be rebound at runtime by a plugin command. The page only covers the current tab/port you opened; it does not proxy the app's own pages. See `Plugin\README.md` for details.

### Plugin quick commands (`_plu`)

Anything a plugin wants to expose to the developer can be sent as a *plugin quick command*. The host authenticates and dispatches it; it never parses the command text:

- `.loyal` top level: `_plu"devpanel.status"` — executed once after plugins load, in file order. Not allowed inside a route block or `code.cpp{}`.
- LPC: send `_plu"devpanel.status"` like any other debug command (same PIN, same 5-failures → 60 s lock).
- HTTP: `POST /__loyal/plu` with `X-Loyal-Pin: <pin>` and `X-Loyal-Cmd: <command>` (or the command as the raw body).
- DevPanel: the Console tab has a **plugin quick command** box; it posts to the panel's `/api/plu`, which relays to `/__loyal/plu`. The `_plu"..."` wrapper is optional there.

Dispatch rules: plugins are asked in declaration order; `loyal_plugin_on_command` returns `0` (not mine → next plugin), `>0` (handled), `<0` (failed). Each call has a 2 s timeout, a 4 KB output buffer with an overflow guard, and runs on its own thread, so a hung or crashing plugin only affects that command (its command entry is then suspended) — never the HTTP server. Audit lines record source IP, plugin name, command and result: `[PLU] from 127.0.0.1 plugin=devpanel cmd="devpanel.status" result=ok (0 ms)`. The PIN and cookies are never passed to plugins and never logged.

`devpanel` implements `devpanel.status`, `devpanel.ping`, `devpanel.token` (masked), `devpanel.token:rotate` (new token, clears the auth lock, old token stops working), `devpanel.bind:<ipv4>`, `devpanel.remote:on` and `devpanel.remote:off`. `remote:on` rebinds the panel listen socket to `0.0.0.0:8140` so other hosts can open it; it is refused unless `loyal.debug:on` is set. Remote browsers still need the panel token and, for commands, the Debugger PIN. `remote:off` goes back to loopback. Because the panel shows raw traffic, opening it to the LAN is a deliberate, risky action.

**Disclaimer**: plugin quick commands execute plugin code chosen by whoever built the DLL. Their side effects and security consequences are the plugin developer's responsibility; Loyal only authenticates, dispatches, isolates failures and records. Load only plugins you compiled yourself.

**Release/package mode**: `--release`, `LOYAL_RELEASE=1`, or running an `Loyal.exe` that sits in a directory named `dist` disables all debug endpoints (`LPC`, `/__loyal/plu`, panel capture) and skips startup `_plu` commands with a warning, while normal routes keep working.


The host still never passes the Debugger PIN, LPC credentials, or cookie values as event fields; LPC events carry a status code only. Raw HTTP capture is unmasked by design, so a secret a client puts in a header or form field will be visible to plugins and in the panel.


Graceful exit: `servers.shutdown` over LPC or a single Ctrl+C stops the accept loop first, so every plugin's `shutdown` runs and the DLL handles are released. A second Ctrl+C forces the process to terminate.

## Architecture Overview

1. Parser reads `.loyal`, extracts routes and UI declarations, keeps `code.cpp{}` as raw C++, and parses every imported `.loyalbp` blueprint.

2. Transpiler generates `Bin\loyal_temp.cpp` with HTTP context, stream capture, sandbox helpers, blueprint class structs, layout/view/component functions, `loyal_render`, and route functions.

3. JIT invokes `cl.exe` to produce `Bin\loyal_app_vN.dll`.

4. Loader caches the DLL and dispatches requests through the route table.

5. Hot reload builds a new DLL and swaps state safely; old DLL files are removed after release.

## Copyright

Copyright (c) 2026 Creative Gears / Trollface1145.
All rights reserved.


