# Loyal Changelog
Latest version:

- 2026/12/27 Loyal 1.19.0-Build 01-20261227-Beta Update
  > LMSL blueprints (`.loyalbp`): `blueprint:`, optional `mount:`, `extends blueprint=`, `layout` / `view` / `component`, `{{ var }}` (HTML-escaped by default), `{{{ raw }}}`, `{{ slot:content }}` and `{{> component ... }}`.
  > Typed `class` structs (`ib` / `lib` / `fb` / `db` / `sb` / `lsb`), controller `route get|post -> view` mapping and generated `loyal_render` (compile-time `static_assert` view check).
  > Everything is emitted as plain C++17 into the JIT DLL: no VM, bytecode interpreter or third-party template engine; existing `.loyal` routes and plugin/DevPanel behavior are unchanged.
  > Blueprint diagnostics use `file:line:column` for unknown layout/view/component/slot, duplicate or conflicting routes, absolute or `..` paths, and circular `extends`; unknown `loyal_render` views fail through `static_assert`.
  > Docs: README.md, README-zh_cn.md and Changelog.md refreshed for the blueprint engine; `examples/blueprint` is the default demo without `loyal.debug:on`.
  > devpanel 1.6.0: per-process panel token for every `/api/*` call (`X-Loyal-Panel-Token`, `/api/auth`, 5-failure 60 s lock, `devpanel.token:rotate`), security response headers (nosniff / DENY framing / same-origin CSP / no-store), compact latency-QPS-status-method charts with hover details and capped width, Debugger PIN printed as a highlighted banner.
  > Host fix: plugin command workers now enter the host TLS scope, so `g_api->log` inside `loyal_plugin_on_command` reaches the terminal (token rotation banner included).
  > devpanel: the overview now reports service uptime and panel uptime separately (with both start times); the card no longer reads a missing stats field and stays at 0s.
  > Bugs:[!]Note: No vulnerabilities in this version have been discovered by the developers, please use with caution

- 2026/12/19 Loyal V1.8.014 Alpha Update
  > Bugs:[!]Note: No vulnerabilities in this version have been discovered by the developers, please use with caution

---

History version:
- 2026/12/04 Loyal V0.0.1
  >Bugs:
  > - [General]The route wasn't resolved correctly

---

## Next version
- Loyal V1.19.x Beta updates
  > Blueprint follow-ups: template loops/conditions inside a fixed whitelist, additional named slots, layout inheritance, and request-variable binding for controller routes.
