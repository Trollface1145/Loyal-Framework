# Loyal Framework — Plugin System

Optional, dependency-free DLL plugins for Loyal. Everything here is plain C++17 + Win32
(`LoadLibraryA` / `GetProcAddress` / `FreeLibrary`); no third-party runtime is required.

```
Plugin/
├─ README.md              <- this file (English, single source of truth)
├─ build_plugins.bat      <- builds every sample as x64 and x86
├─ middleware/            <- request logger sample (prints method / URL / status / ms)
├─ debugger/              <- console debugger sample (route table + recent requests + events)
├─ devpanel/              <- GUI backend panel sample (browser UI on 127.0.0.1:8140)
└─ .gitkeep
```

Only `*.dll` files are ever loaded. Compiled binaries (`*.dll`, `*.pdb`, `*.lib`, `*.exp`,
`*.obj`) are ignored by Git — the repository ships sources only.

---

## 1. Quick start

```bat
REM from the repository root, in a shell that has MSVC available
Plugin\build_plugins.bat
```

The script locates `vcvars64.bat` / `vcvars32.bat`, then produces both architectures:

| file | architecture | produced by |
| --- | --- | --- |
| `middleware.dll` | x64 | `vcvars64` |
| `debugger.dll` | x64 | `vcvars64` |
| `devpanel.dll` | x64 | `vcvars64` |
| `middleware_x86.dll` | x86 | `vcvars32` |
| `debugger_x86.dll` | x86 | `vcvars32` |
| `devpanel_x86.dll` | x86 | `vcvars32` |

Run the host, then open the panel if `devpanel` is loaded:

```
include\Loyal.exe run include\app.loyal
```

```
[Plugin] loaded backend "devpanel" v1.6.0 (devpanel.dll)
[Plugin] [devpanel]
  +---------------------------------------------------------+
  | LOYAL DEVPANEL  READY                                   |
  | URL   : http://127.0.0.1:8140/                          |
  | TOKEN : abcd-ef01-2345-6789-abcd-ef01-2345-6789        |
  | needed by every /api request; rotates on restart        |
  +---------------------------------------------------------+
[Plugin] [devpanel] devpanel gate: on (capturing)
```

The `TOKEN` line is the **panel token** (paste it into the browser unlock screen); the app's
Debugger PIN is a separate yellow banner printed by the host.

---

## 2. Where Loyal looks for plugins

Resolution order for the plugin directory (`Plugin\`):

1. `--plugin-dir <dir>` (highest priority)
2. `<folder of Loyal.exe>\Plugin`
3. `<folder of Loyal.exe>\..\Plugin`
4. `<current working directory>\Plugin`

The first candidate that exists wins. When a manifest names a plugin and the file is not
found, Loyal lists every directory it searched, so a wrong working directory is obvious.

Per-run switches:

| switch | effect |
| --- | --- |
| `--plugin-dir <dir>` | use this directory instead of the defaults |
| `--plugin <dll>` | load one extra DLL (repeatable); may be a path |
| `--no-plugin` | load nothing; every declared plugin produces a warning |
| `--plugin-optional` | declared-plugin failures downgrade from Error to Warning |

## 3. Declaring plugins in `.loyal`

```text
include path form plugin="..\Plugin\devpanel.dll"
include path form plugin="C:\Loyal\Plugin\middleware.dll"
```

Rules:

- Top level only. Inside a route block or inside `code.cpp { ... }` it is a syntax error.
- The value must be double-quoted and must end in `.dll`; absolute and relative paths are
  both accepted (relative paths resolve against the `.loyal` file's directory first, then
  the working directory).
- Equivalent declarations (same normalized path) are de-duplicated, first one wins, and a
  `[Parser] warning` is emitted.
- The legacy form `include from plugin <name>` is rejected with an explicit "deprecated"
  error — it is no longer parsed.

Load strategy:

- **At least one declaration** → explicit manifest mode. Only the declared DLLs are loaded,
  in declaration order (from `Plugin\<name>.dll` when no directory is given). Undeclared
  DLLs in the directory are *not* scanned.
- **No declaration** → the original behaviour: scan `Plugin\*.dll` and load every one.
- A declared plugin that fails (missing file, ABI mismatch, `init` failure, or
  `info.name` not matching the request) is an **Error that stops startup**, unless
  `--plugin-optional` is passed (Warning + continue) or `--no-plugin` is passed
  (skip everything, one Warning per declaration).

## 4. Architecture matching (x86 / x64)

Windows cannot load a DLL of a different bitness; the OS returns error 193. Loyal handles
this before `LoadLibraryA` returns a confusing message:

1. The PE header of the candidate is inspected; a mismatched machine type is detected.
2. Loyal then looks for a sibling build: `devpanel_x86.dll` / `devpanel_x64.dll`.
3. If found, it loads that one and logs
   `architecture fallback: ... using "devpanel_x86.dll"`.
4. If neither build exists, startup fails with a clear message telling you to build both
   architectures with `Plugin\build_plugins.bat`.

Automatic scanning treats `<name>.dll` and `<name>_x86.dll` / `<name>_x64.dll` as the same
plugin: only the build that matches the host is loaded, the other is skipped silently.

## 5. Writing a plugin

### 5.1 Required exports

```cpp
#include "../../include/loyal/plugin_api.hpp"

static const loyal_plugin_info_t g_info = {
    LOYAL_PLUGIN_ABI_VERSION,   // must equal the host value (2)
    "myplugin",                 // unique name, used in logs and de-duplication
    "1.0.0",
    LOYAL_PLUGIN_TYPE_MIDDLEWARE // middleware | debugger | backend
};

LOYAL_PLUGIN_EXPORT const loyal_plugin_info_t *loyal_plugin_info(void) { return &g_info; }

LOYAL_PLUGIN_EXPORT int loyal_plugin_init(const loyal_host_api_t *host)
{
    LOYAL_PLUGIN_BEGIN
    // host->log(0, "hello") is available here
    return 0;                   // 0 = success, anything else = failure (rollback + skip)
    LOYAL_PLUGIN_END_RETURN(1)
}

LOYAL_PLUGIN_EXPORT void loyal_plugin_shutdown(void)
{
    LOYAL_PLUGIN_BEGIN
    // stop threads, close sockets, free resources
    LOYAL_PLUGIN_END
}
```

Optional hooks, exported only if implemented:

```cpp
LOYAL_PLUGIN_EXPORT void on_request(const loyal_request_info_t *req);
LOYAL_PLUGIN_EXPORT void on_response(const loyal_request_info_t *req,
                                     const loyal_response_info_t *res);
LOYAL_PLUGIN_EXPORT void on_debug_event(const loyal_debug_event_t *ev);
LOYAL_PLUGIN_EXPORT int loyal_plugin_on_command(const char *cmd, char *out_buf,
                                                unsigned int out_size); // 0=next, >0=ok, <0=fail
```

All exports use C linkage via `LOYAL_PLUGIN_EXPORT`; do not C++-mangle them.

### 5.2 ABI reference (version 2)

`loyal_plugin_info_t`

| field | meaning |
| --- | --- |
| `abi_version` | must equal `LOYAL_PLUGIN_ABI_VERSION` (2); mismatches are skipped with a warning |
| `name` | unique plugin name; also what `include path form plugin=` matches |
| `version` | free-form plugin version string |
| `type` | `MIDDLEWARE` (observe), `DEBUGGER` (panel/route introspection), `BACKEND` (reserved) |

`loyal_request_info_t` — raw, unmasked

| field | meaning |
| --- | --- |
| `method` | `GET` / `POST` / … |
| `path` | raw request target, query string included (`/search?q=dog`) |
| `has_query`, `query` | flag plus the text after `?` |
| `client_ip` | peer IPv4 text |
| `http_version` | e.g. `HTTP/1.1` |
| `headers`, `header_bytes` | raw request headers, CRLF separated, without the request line |
| `body`, `body_bytes`, `body_truncated` | request body (capped at 64 KB by the host), real length, truncation flag |

`loyal_response_info_t` — raw, unmasked

| field | meaning |
| --- | --- |
| `status` | final status code (redirects reported as 302) |
| `body_bytes` | real response size |
| `duration_us` | host-measured duration in microseconds |
| `headers` | response headers the host actually wrote |
| `body`, `body_truncated` | response body (capped at 64 KB), truncation flag |
| `matched` | 1 when a `.loyal` route produced the response, 0 for static files / 404 / LPC |

`loyal_debug_event_t`

| field | meaning |
| --- | --- |
| `kind` | `SERVER_START`(1) `SERVER_STOP`(2) `ROUTES`(3) `ROUTE_RELOAD`(4) `REQUEST`(5, reserved) `LPC`(6) `PLUGIN`(7) |
| `message` | event text, owned by the host, valid only during the callback |
| `uptime_ms` | host uptime |

Pointers inside `*_info_t` are valid **only during the callback**. Copy anything you keep.

### 5.2.1 Optional export: `loyal_plugin_on_command`

```cpp
extern "C" __declspec(dllexport)
int loyal_plugin_on_command(const char *cmd, char *out_buf, unsigned int out_size);
```

Return value:

| return | meaning |
| --- | --- |
| `0` | "not my command" — the host asks the next declared plugin |
| `>0` | handled; `out_buf` holds the text result |
| `<0` | handled but failed; `out_buf` may hold an error message |

Contract:

- `out_buf` must be `'\0'`-terminated and must never write past `out_size` (the host uses 4096 usable bytes followed by a 64-byte guard; writing into the guard discards the result as `overflow`).
- The host calls this on its own thread with a 2 s timeout. A plugin that exceeds the timeout is frozen (`timeout`) for all later commands; a crash/exception disables the plugin only for this call.
- Only the command text is passed. The Debugger PIN, cookies and request bodies are never handed over.
- Commands come from `.loyal` (`_plu"..."`), LPC, `POST /__loyal/plu`, or the devpanel console. The host does not interpret them — so document your command names, and validate inputs yourself.
- Side effects are entirely yours. Loyal authenticates the sender, isolates failures and writes an audit line (`[PLU] from <ip> plugin=<name> cmd="..." result=...`); it accepts no liability for what the command does.

### 5.3 Host services

`loyal_host_api_t` gives plugins two callbacks:

- `log(level, message)` — `0=info`, `1=warn`, `2=error`; the host prefixes your plugin name
  and serializes output under its own mutex.
- `emit_debug_event(kind, message)` — push your own event onto the debug bus (visible to
  other plugins such as `devpanel`).

The struct also has reserved pointers; never read or write them.

### 5.4 Threading rules

- `on_request` / `on_response` are called from Loyal's worker pool and may run
  concurrently. Guard all shared state with a mutex (or use thread-local / atomic data).
- `on_debug_event` and every host log line are serialized by the host, but a hook may still
  run on a different thread than request hooks — protect state shared with them.
- Never block for a long time inside a hook: it delays the HTTP response. Do heavy work
  (disk, sockets, UI) on your own thread and hand data over through a queue.
- Do not call back into Loyal's HTTP layer from a hook (re-entrancy is not supported).

### 5.5 Error handling and failure isolation

- Wrap every export body in `try/catch` (`LOYAL_PLUGIN_BEGIN` / `LOYAL_PLUGIN_END`).
- The host also wraps every call. If a plugin lets an exception escape, the host catches it,
  logs `plugin "x" disabled after exception in <hook>`, and stops calling that plugin; the
  server keeps running.
- `loyal_plugin_init` returning non-zero disables the plugin for the run.
- A missing required export, an ABI mismatch, or a name mismatch produces a warning and the
  plugin is skipped.

### 5.6 Security constraints

- `Plugin\` is a trusted directory: Loyal never downloads DLLs and only loads what you put
  there. Do not place untrusted binaries in it.
- The host never passes the Debugger PIN, LPC credentials, or cookie values as event fields.
  LPC events carry a status code only. Raw HTTP capture (request/response headers and bodies)
  is unmasked by design — if a client sends a secret in a header or form field, the capture
  contains it. Keep such a plugin bound to `127.0.0.1` and treat its port as sensitive.
- Never write captured data to disk or send it off-box unless the user explicitly asks.
- Bind your own listeners to `127.0.0.1`; use `SO_REUSEADDR` plus a loopback probe if you need restart
  resilience (devpanel does), and never expose captured data to the network without a warning.

### 5.7 Build recipe

```bat
REM one plugin, x64
call "<VS>\VC\Auxiliary\Build\vcvars64.bat"
cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT Plugin\myplugin\myplugin.cpp ^
   /Fo:Plugin\build\ /Fe:Plugin\myplugin.dll

REM the x86 twin
call "<VS>\VC\Auxiliary\Build\vcvars32.bat"
cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT Plugin\myplugin\myplugin.cpp ^
   /Fo:Plugin\build\ /Fe:Plugin\myplugin_x86.dll
```

Notes:

- `/MT` keeps the CRT inside the DLL, so no redistributable is required.
- Link `ws2_32.lib` and `shell32.lib` only if you use Winsock or `ShellExecute`.
- Batch files must stay ASCII; non-ASCII `rem` lines are mangled by the GBK console.
- Do not run `cl` from a plain shell without `vcvars`; `code.cpp{}` JIT compilation in the
  host needs the same environment.

### 5.8 Checklist before shipping a plugin

1. `loyal_plugin_info` returns a stable pointer with the correct ABI and unique name.
2. `loyal_plugin_init` is fast, returns 0, and leaves no half-initialized state on failure.
3. `loyal_plugin_shutdown` stops threads, closes sockets/handles, and is safe to call twice.
4. Every export has a `try/catch` guard.
5. Shared state is mutex-protected; no long blocking work in hooks.
6. Both x64 and x86 builds exist (or the README says which host you target).
7. Verified with: plugin present, plugin missing, ABI bumped, export removed, `--no-plugin`.

---

## 6. Sample plugins

### 6.1 `middleware` — request logger

Prints one line per request: method, raw URL (query included), status, duration, bytes.

```
[middleware] GET /api/users?page=2 -> 200 3.4ms 512B
```

Good starting point for auth checks, header injection experiments, metrics, rate limits.

### 6.2 `debugger` — console debugger

Registers `on_debug_event` and `on_response`, printing:

- the route table reported at startup (`ROUTES`)
- hot-reload results (`ROUTE_RELOAD`)
- the most recent requests (method / path / status / ms)
- LPC activity as status codes only — never the PIN

### 6.3 `devpanel` — GUI backend panel (browser)

A Flask-debug-toolbar-style panel served from the plugin itself on
`http://127.0.0.1:8140/` (override with `LOYAL_DEVPANEL_PORT`, auto-open with
`LOYAL_DEVPANEL_OPEN=1`). Loyal's own HTTP behaviour is untouched: the panel is a second,
loopback-only listener.

**How to open it**

1. Start Loyal. The terminal prints a boxed panel URL and **`PANEL TOKEN`**
   (default `http://127.0.0.1:8140/`).
2. Open that URL in a browser and paste the token into the unlock screen (or set
   `LOYAL_DEVPANEL_OPEN=1` to open the browser, then unlock).
3. The header shows the app address (e.g. `127.0.0.1:8100`) and a "打开应用" button.

**Panel token (1.6.0)**

Every start generates a new 128-bit token and prints it in a yellow terminal box. The page
keeps it in `sessionStorage` per tab and sends `X-Loyal-Panel-Token` on every `/api/*` call
(`/api/auth` exchanges it; direct downloads may use `?token=`). Requests without or with an
old token get `401` and can neither read traffic nor send commands. Five wrong submissions
from one client lock that client for 60 seconds; `devpanel.token:rotate` issues a new token,
clears the lock and invalidates every open page. The full token is never embedded in the HTML,
never written to disk and is **not** the Debugger PIN. Responses also set `no-store`, `nosniff`,
`X-Frame-Options: DENY` and a same-origin CSP.

**Why nothing shows up without `loyal.debug:on`**

The panel is a debugging tool, so it is gated: the plugin reads the host's
`SERVER_START` event, which carries `(debug on|off, lpc-remote on|off)`. With debugging off it
collects nothing, `/api/state` reports `"debug": false`, and the page renders a locked view
with the exact line to add. This keeps production runs free of capture overhead and prevents
accidental data collection.

**Features**

- Overview: totals, error rate, avg / P50 / P95 / max latency, 60 s QPS, traffic, route and
  reload counters, service uptime and panel uptime (each with its start time), plus a compact chart grid: latency line/area with a P95 reference
  line and hover details, 60 s QPS bars, status donut, method bars. Each canvas is capped at a
  readable width instead of stretching to the window edge.
- Requests: raw path with query string, method badge, status, ms, bytes, matched route;
  filter by text / method / status class / minimum duration / errors-only / matched-only;
  sortable columns; click a row for a detail drawer.
- Detail drawer: overview fields, raw request headers, raw request body, raw response
  headers, raw response body, a ready-to-run `curl`, and the full JSON — each with a copy
  button (clipboard API with a `execCommand` fallback).
- Routes: every declared route plus observed ones, with hits, avg, P95, error count; click to
  filter requests by that route.
- Events: server start/stop, route table, hot reload, LPC status codes, plugin lifecycle,
  filterable by kind.
- Export: `CSV` (client-side) and `JSON` (server-side `/api/export`, so it works even when
  clipboard/download APIs are restricted), plus clear buttons, pause, refresh interval and
  light/dark theme.
- Bilingual UI: every label comes from a `zh`/`en` dictionary, switched by the header button
  (`EN` while Chinese, `中文` while English) and remembered in `localStorage['dv-lang']`; the
  initial language follows `navigator.language`. The header is plain text (`Loyal DevPanel`),
  no logo tile.

**Console tab (remote debug commands)**

The fifth tab sends LPC commands from the browser:

- Gate: it is usable only when the host reports **both** `loyal.debug:on` and
  `loyal.debug.onlyport:off` (the `SERVER_START` message carries `debug on|off` and
  `lpc-remote on|off`). Otherwise the tab renders a card telling you exactly which line to add,
  and `POST /api/lpc` answers `403`.
- Flow: the page posts `{"pin":"...","cmd":"..."}` to the panel; the panel's C++ opens a
  loopback connection to the app port with `X-Loyal-Cmd` / `X-Loyal-Pin` and returns
  `{"status":<app status>,"body":"<app reply>"}`. The browser never needs to reach the app
  port, so there is no cross-port CORS problem.
- PIN handling: typed per session, kept in memory, sent once per request; never logged, never
  written to disk, never included in events. Panel events only record
  `console: <cmd> -> <status>`.
- Quick commands: `servers.shutdown`, `servers.reboot`, `status:"200"`, `ban:"user"`,
  `unban:"user"`, `kick:"user"`, `exc:"dir"`, `system:"ver"`, `kill:1234`, `return:"hello"`,
  `jump:"/"`; the command box also accepts any free-form LPC command, and history keeps the
  last entries in the page.

**Plugin quick commands (since 1.6.0)**

The Console tab also has a **plugin quick command** box. It posts `{"pin","cmd"}` to
`POST /api/plu`, which wraps the text as `_plu"..."` and relays it to the app's
`POST /__loyal/plu`; the app authenticates it like any LPC command (PIN, loopback/`onlyport`
rule, 5-failure lock). The `_plu"..."` wrapper is optional in the browser box. Output shows the
HTTP status plus the text returned by whichever plugin handled it, and the command is appended
to the history.

devpanel itself exports `loyal_plugin_on_command` with:

| command | effect |
| --- | --- |
| `devpanel.status` | debug/lpc_remote flags, current bind address and port, captured request count |
| `devpanel.ping` | liveness probe |
| `devpanel.token` | show the panel token masked (`abcd...wxyz`); the full value stays in the terminal |
| `devpanel.token:rotate` | issue a new token (returned in the reply and printed), clear the 60 s auth lock, invalidate open pages |
| `devpanel.remote:on` | rebind the panel socket to `0.0.0.0:8140` so other hosts can open it; refused unless `loyal.debug:on` |
| `devpanel.remote:off` | rebind back to `127.0.0.1:8140` |
| `devpanel.bind:<ipv4>` | rebind to any explicit IPv4 address on the same port; invalid input is rejected |

Rebinding stops the old accept loop (generation counter + a loopback "kick" connection), closes
its socket, binds the new address, and falls back to the previous address if binding fails.
The panel shows raw traffic, so `remote:on` is a deliberate risk: anyone who can reach the port
sees every captured request.

**Disclaimer / 责任声明**: plugin quick commands run code written by whoever built the DLL.
Their side effects and security consequences are that developer's responsibility; Loyal only
authenticates, dispatches, isolates failures and writes audit lines. Load only plugins you
compiled yourself.

**Endpoints** (all loopback, all `no-store`; every `/api/*` except `/api/auth` requires the panel token)

| endpoint | method | purpose |
| --- | --- | --- |
| `/` | GET | the panel (token is entered in the page) |
| `/api/auth` | POST | `{"token":"..."}` → `{ok:true}`; counts wrong attempts (5 → 60 s lock) |
| `/api/state` | GET | stats, routes, recent rows (metadata only), events, timeline with age, 5 s QPS buckets, `debug` / `lpc_remote` / `panel_bind`, service/panel uptime and their start times |
| `/api/request?id=N` | GET | one request with headers, bodies and generated `curl` |
| `/api/lpc` | POST | relay one LPC command to the app port (`{"pin","cmd"}`) |
| `/api/plu` | POST | relay one plugin quick command to `/__loyal/plu` (`{"pin","cmd"}`, `_plu` optional) |
| `/api/export` | GET | full JSON dump as a download |
| `/api/clear` | POST | drop captured requests |
| `/api/clear-events` | POST | drop captured events |
| `/favicon.ico` | GET | 204, no icon |

Bind address: `127.0.0.1` by default, `SO_REUSEADDR` plus a loopback probe (survives
`TIME_WAIT`, still refuses a real second instance). `LOYAL_DEVPANEL_BIND=0.0.0.0` opens it at
startup; at runtime prefer the `devpanel.remote:on` / `devpanel.remote:off` plugin commands so
the change is auditable. Commands still require the PIN and `loyal.debug.onlyport:off`.

Data policy: raw and unmasked (ABI 2). The panel stores at most 500 requests, 400 events and
180 timeline samples, with 8 KB per header/body field, and truncation flags are surfaced in
the UI.

---

## 7. Troubleshooting

| symptom | cause / fix |
| --- | --- |
| `error 193` / "is a 64-bit (x64) DLL but this Loyal.exe is 32-bit" | architecture mismatch; build both with `build_plugins.bat` (Loyal falls back to `_x86`/`_x64` automatically when present) |
| `plugin file not found` | wrong directory; check the searched list printed in the message, or pass `--plugin-dir` |
| `ABI mismatch (plugin 1, host 2)` | plugin built against an older header; rebuild it |
| `missing export` | forgot `loyal_plugin_info` / `loyal_plugin_init` / `loyal_plugin_shutdown`, or they are C++-mangled — use `LOYAL_PLUGIN_EXPORT` |
| plugin loads, no logs | `.loyal` has no `loyal.debug:on`; the host reports `(debug off)` |
| devpanel page says locked | same as above; add `loyal.debug:on` and restart |
| devpanel asks for a token / API returns 401 | paste the `PANEL TOKEN` printed in the startup box; it changes on every restart |
| panel token rejected with 429 | 5 wrong attempts locked that client for 60 s; wait, or run `devpanel.token:rotate` (which also prints a fresh token) |
| Console tab only shows a notice | add top-level `loyal.debug.onlyport:off` **and** `loyal.debug:on`, then restart |
| `POST /api/lpc` returns 502 | the app port is not reachable (server stopped or `servers:` port changed) |
| port 8140 busy | set `LOYAL_DEVPANEL_PORT=8141` |
| need the panel from another machine | `LOYAL_DEVPANEL_BIND=0.0.0.0` (keep the PIN secret) |




