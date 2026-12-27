// Loyal plugin sample: devpanel - GUI backend debug panel (Flask debug toolbar style)
// ---------------------------------------------------------------------------
// Type: LOYAL_PLUGIN_TYPE_BACKEND. The ABI has no backend takeover callback, so this
// plugin serves its own loopback-only panel; Loyal's built-in HTTP path is untouched.
//
// Open:
//   1) terminal prints  [devpanel] devpanel ready: GUI debugging at http://127.0.0.1:8140/
//   2) browser -> that URL (it is a separate port from your app; app keeps 8000/8100)
//   3) LOYAL_DEVPANEL_OPEN=1 opens the browser at startup
//   4) LOYAL_DEVPANEL_PORT=8141 changes the port
//
// Gate: only when the host reports "(debug on" (.loyal has `loyal.debug:on`) does the
// panel collect anything; otherwise it renders a locked page with instructions.
//
// Data policy (ABI 2): raw request/response headers and bodies are shown verbatim,
// no masking. The Debugger PIN is still never pushed as an event field (LPC events
// carry a status code only); if a client puts it in a header/form itself, the raw
// capture will contain it - that is why the panel only listens on 127.0.0.1.
//
// Build: cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT Plugin\devpanel\devpanel.cpp ^
//          /Fo:Plugin\build\ /Fe:Plugin\devpanel.dll     (or Plugin\build_plugins.bat)

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "shell32.lib")

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "../../include/loyal/plugin_api.hpp"

namespace
{
    const loyal_plugin_info_t g_info = {
        LOYAL_PLUGIN_ABI_VERSION,
        "devpanel",
        "1.6.0",
        LOYAL_PLUGIN_TYPE_BACKEND};

    const size_t kRecentMax = 500;
    const size_t kEventMax = 400;
    const size_t kTimelineMax = 180;

    struct ReqRow
    {
        long long seq = 0;
        std::string time;
        std::string method;
        std::string path;
        std::string route;
        std::string ip;
        std::string ver;
        int status = 0;
        long long dur_us = 0;
        unsigned long long bytes = 0;
        std::string req_headers;
        std::string req_body;
        std::string res_headers;
        std::string res_body;
        unsigned long long req_body_bytes = 0;
        bool req_body_trunc = false;
        bool res_body_trunc = false;
        bool matched = false;
        bool has_query = false;
        long long at_ms = 0;
    };

    struct EvRow
    {
        long long seq = 0;
        std::string time;
        std::string kind;
        std::string msg;
        long long at_ms = 0;
    };

    struct Sample
    {
        long long at_ms = 0;
        long long dur_us = 0;
        int status = 0;
    };

    std::mutex g_mutex;
    std::deque<ReqRow> g_rows;
    std::deque<EvRow> g_events;
    std::deque<Sample> g_timeline;
    std::vector<std::pair<std::string, std::string>> g_routes;
    long long g_seq = 0;
    long long g_evseq = 0;
    long long g_total = 0;
    long long g_errors = 0;
    unsigned long long g_bytes_total = 0;
    long long g_reloads = 0;
    /* 两套计时：服务从 SERVER_START 起算，面板从插件 init 起算 */
    long long g_panel_start_ms = 0;
    long long g_service_start_ms = 0;
    std::deque<long long> g_qps_marks;

    std::atomic<bool> g_debug{false};
    /* 宿主是否允许非回环 LPC（.loyal 里的 loyal.debug.onlyport:off），决定面板能否发调试命令 */
    std::atomic<bool> g_lpc_remote{false};
    std::string g_bind = "127.0.0.1";
    std::atomic<bool> g_running{true};
    /* 监听代次：面板重绑地址时让旧 accept 循环退出，再用新 socket 起新循环 */
    std::atomic<int> g_listen_gen{0};
    std::atomic<bool> g_loop_alive{false};
    std::mutex g_rebind_mutex;
    std::string g_started;          /* 面板启动的墙钟时间 */
    std::string g_service_started;  /* 宿主 SERVER_START 的墙钟时间 */
    std::string g_host = "127.0.0.1:8100";
    int g_port = 8140;

    /* 面板令牌：每次启动随机生成，所有 /api/* 请求都要带，防止同机其他网页/进程
     * 直接读取原始请求数据或发调试命令。只存内存，不进日志以外的任何文件。 */
    std::mutex g_auth_mutex;
    std::string g_panel_token;
    struct AuthFail
    {
        int fails = 0;
        long long lock_until = 0;
    };
    std::map<std::string, AuthFail> g_auth_fails;

    const loyal_host_api_t *g_api = nullptr;

    long long now_ms()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    std::string now_text()
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d", st.wHour, st.wMinute,
                      st.wSecond, st.wMilliseconds);
        return std::string(buf);
    }

    void log_line(int level, const std::string &msg)
    {
        if (g_api && g_api->log)
            g_api->log(level, msg.c_str());
    }

    /* ---- panel token ---- */
    std::string normalize_token(const std::string &in)
    {
        std::string out;
        out.reserve(in.size());
        for (unsigned char c : in)
        {
            if (std::isxdigit(c))
                out += (char)std::tolower(c);
        }
        return out;
    }

    std::string token_display(const std::string &raw)
    {
        std::string out;
        for (size_t i = 0; i < raw.size(); i += 4)
        {
            if (i)
                out += '-';
            out += raw.substr(i, 4);
        }
        return out;
    }

    std::string rotate_panel_token()
    {
        std::random_device rd;
        std::mt19937_64 gen(((unsigned long long)rd() << 32) ^ (unsigned long long)rd() ^
                            GetTickCount64() ^ ((unsigned long long)GetCurrentProcessId() << 17));
        static const char *hex = "0123456789abcdef";
        std::string tok;
        tok.reserve(32);
        for (int i = 0; i < 32; i++)
            tok += hex[gen() % 16];
        {
            std::lock_guard<std::mutex> lk(g_auth_mutex);
            g_panel_token = tok;
            g_auth_fails.clear();
        }
        return tok;
    }

    std::string panel_token_masked()
    {
        std::lock_guard<std::mutex> lk(g_auth_mutex);
        if (g_panel_token.size() < 12)
            return "****";
        return g_panel_token.substr(0, 4) + "..." + g_panel_token.substr(g_panel_token.size() - 4);
    }

    bool token_equal(const std::string &a, const std::string &b)
    {
        if (a.size() != b.size() || a.empty())
            return false;
        unsigned char diff = 0;
        for (size_t i = 0; i < a.size(); i++)
            diff |= (unsigned char)(a[i] ^ b[i]);
        return diff == 0;
    }

    enum AuthResult
    {
        AUTH_OK,
        AUTH_BAD,
        AUTH_LOCKED
    };

    AuthResult check_panel_token(const std::string &peer, const std::string &supplied,
                                 bool count_failure)
    {
        std::string key = peer.empty() ? "local" : peer;
        std::string norm = normalize_token(supplied);
        long long now = (long long)GetTickCount64();

        std::lock_guard<std::mutex> lk(g_auth_mutex);
        AuthFail &f = g_auth_fails[key];
        if (f.lock_until > now)
            return AUTH_LOCKED;
        if (f.lock_until != 0)
        {
            f.lock_until = 0;
            f.fails = 0;
        }

        if (token_equal(norm, g_panel_token))
        {
            f.fails = 0;
            return AUTH_OK;
        }

        /* 只有显式提交令牌的 /api/auth 才计数：刷新中的旧页面/空令牌轮询
         * 不能把真正的主人锁在门外。 */
        if (!count_failure)
            return AUTH_BAD;

        f.fails++;
        if (f.fails >= 5)
        {
            f.fails = 0;
            f.lock_until = now + 60000;
            return AUTH_LOCKED;
        }
        return AUTH_BAD;
    }

    std::string panel_url()
    {
        return "http://127.0.0.1:" + std::to_string(g_port) + "/";
    }

    /* 终端里把令牌框起来；插件日志由宿主加 [Plugin] [devpanel] 前缀 */
    void print_token_banner(bool rotated)
    {
        std::string tok;
        {
            std::lock_guard<std::mutex> lk(g_auth_mutex);
            tok = g_panel_token;
        }
        auto row = [](std::string s)
        {
            while (s.size() < 55)
                s += ' ';
            return "  | " + s + " |\n";
        };
        std::string text = "\n"
                           "  +" + std::string(57, '-') + "+\n" +
                           row(std::string("LOYAL DEVPANEL  ") + (rotated ? "NEW TOKEN" : "READY")) +
                           row("URL   : " + panel_url()) +
                           row("TOKEN : " + token_display(tok)) +
                           row("needed by every /api request; rotates on restart") +
                           "  +" + std::string(57, '-') + "+";
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        CONSOLE_SCREEN_BUFFER_INFO old{};
        bool had = h && h != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(h, &old);
        if (had)
            SetConsoleTextAttribute(h, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY);
        log_line(0, text);
        if (had)
            SetConsoleTextAttribute(h, old.wAttributes);
    }

    /* ---- JSON helpers ---- */
    std::string json_escape(const std::string &s)
    {
        std::string out;
        out.reserve(s.size() + 16);
        for (unsigned char c : s)
        {
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                }
                else
                {
                    out += (char)c;
                }
            }
        }
        return out;
    }

    std::string jstr(const std::string &s)
    {
        return "\"" + json_escape(s) + "\"";
    }

    std::string jnum(long long v)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%lld", v);
        return std::string(buf);
    }

    /* 毫秒浮点：12.34 这样的原始 JSON number */
    std::string jms(double v)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.2f", v);
        return std::string(buf);
    }

    std::string route_of(const std::string &path)
    {
        size_t q = path.find('?');
        return q == std::string::npos ? path : path.substr(0, q);
    }

    std::string method_color_class(const std::string &m)
    {
        if (m == "GET")
            return "get";
        if (m == "POST")
            return "post";
        if (m == "PUT" || m == "PATCH")
            return "put";
        if (m == "DELETE")
            return "del";
        return "other";
    }

    void push_event_locked(const std::string &kind, const std::string &msg)
    {
        EvRow e;
        e.seq = ++g_evseq;
        e.time = now_text();
        e.kind = kind;
        e.msg = msg;
        e.at_ms = now_ms();
        g_events.push_back(e);
        while (g_events.size() > kEventMax)
            g_events.pop_front();
    }

    /* 最近 60 秒 QPS */
    double qps_locked()
    {
        long long t = now_ms();
        while (!g_qps_marks.empty() && t - g_qps_marks.front() > 60000)
            g_qps_marks.pop_front();
        return g_qps_marks.size() / 60.0;
    }

    struct Stats
    {
        long long total = 0;
        long long errors = 0;
        double avg_ms = 0;
        double p50_ms = 0;
        double p95_ms = 0;
        double max_ms = 0;
        double qps = 0;
        unsigned long long bytes = 0;
        size_t routes = 0;
        long long reloads = 0;
        long long uptime_ms = 0;        /* 服务运行时长；尚未收到 SERVER_START 时回退面板时长 */
        long long panel_uptime_ms = 0;  /* 面板自身运行时长 */
        long long row_count = 0;
    };

    Stats compute_stats_locked()
    {
        Stats s;
        s.total = g_total;
        s.errors = g_errors;
        s.bytes = g_bytes_total;
        s.qps = qps_locked();
        s.routes = g_routes.size();
        s.reloads = g_reloads;
        s.row_count = (long long)g_rows.size();
        const long long t = now_ms();
        if (g_panel_start_ms)
            s.panel_uptime_ms = t > g_panel_start_ms ? t - g_panel_start_ms : 0;
        if (g_service_start_ms)
            s.uptime_ms = t > g_service_start_ms ? t - g_service_start_ms : 0;
        else
            s.uptime_ms = s.panel_uptime_ms;
        std::vector<double> ms;
        ms.reserve(g_rows.size());
        long long sum = 0;
        for (const auto &r : g_rows)
        {
            double v = r.dur_us / 1000.0;
            ms.push_back(v);
            sum += r.dur_us;
            if (v > s.max_ms)
                s.max_ms = v;
        }
        if (!g_rows.empty())
            s.avg_ms = (sum / 1000.0) / (double)g_rows.size();
        if (!ms.empty())
        {
            std::sort(ms.begin(), ms.end());
            auto pick = [&](double q) {
                size_t idx = (size_t)(q * (ms.size() - 1));
                return ms[idx];
            };
            s.p50_ms = pick(0.50);
            s.p95_ms = pick(0.95);
        }
        return s;
    }

    std::string status_class(int st)
    {
        if (st >= 500)
            return "s5";
        if (st >= 400)
            return "s4";
        if (st >= 300)
            return "s3";
        if (st >= 200)
            return "s2";
        return "s1";
    }

    std::string curl_for(const ReqRow &r)
    {
        std::string url = "http://" + g_host + r.path;
        std::string c = "curl -i -X " + r.method;
        bool first = true;
        size_t pos = 0;
        while (pos < r.req_headers.size())
        {
            size_t eol = r.req_headers.find("\r\n", pos);
            if (eol == std::string::npos)
                eol = r.req_headers.size();
            std::string line = r.req_headers.substr(pos, eol - pos);
            pos = eol + 2;
            if (line.empty())
                continue;
            size_t colon = line.find(':');
            if (colon == std::string::npos)
                continue;
            std::string name = line.substr(0, colon);
            std::string value = line.substr(colon + 1);
            while (!value.empty() && (value[0] == ' ' || value[0] == '\t'))
                value.erase(value.begin());
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return (char)std::tolower(c); });
            if (lower == "host" || lower == "content-length" || lower == "connection")
                continue;
            c += " -H " + jstr(name + ": " + value);
            first = false;
        }
        (void)first;
        if (!r.req_body.empty())
            c += " --data-raw " + jstr(r.req_body);
        c += " " + jstr(url);
        return c;
    }

    const char *kHtmlHead =
        R"HTML(<!doctype html><html lang="zh-CN"><head><meta charset="utf-8">)HTML"
        R"HTML(<meta name="viewport" content="width=device-width,initial-scale=1">)HTML"
        R"HTML(<title>Loyal DevPanel</title><link rel="icon" href="data:,">)HTML"
        R"HTML(<style>
:root{--bg:#0b1020;--bg2:#111834;--card:rgba(255,255,255,.045);--line:rgba(255,255,255,.09);
--fg:#e8ecf8;--dim:#94a0bf;--accent:#5b8cff;--accent2:#8b5cf6;--ok:#31d0aa;--warn:#f5b544;
--err:#ff6b7a;--get:#3ba7ff;--post:#31d0aa;--put:#f5b544;--del:#ff6b7a;--shadow:0 10px 30px rgba(0,0,0,.35)}
html[data-theme=light]{--bg:#f5f7fc;--bg2:#eaeefb;--card:#ffffff;--line:#e2e7f3;--fg:#111a2e;
--dim:#5d6884;--shadow:0 8px 24px rgba(23,38,84,.10)}
*{box-sizing:border-box}
body{margin:0;font:13px/1.5 "Segoe UI",system-ui,-apple-system,"Microsoft YaHei",sans-serif;
color:var(--fg);background:radial-gradient(1200px 600px at 15% -10%,rgba(91,140,255,.22),transparent 60%),
radial-gradient(900px 500px at 100% 0%,rgba(139,92,246,.18),transparent 55%),var(--bg);min-height:100vh}
a{color:var(--accent)}
header{position:sticky;top:0;z-index:20;display:flex;flex-wrap:wrap;align-items:center;gap:10px 14px;padding:12px 22px;
background:color-mix(in srgb,var(--bg) 78%,transparent);backdrop-filter:blur(14px);border-bottom:1px solid var(--line)}
.brand{display:flex;align-items:baseline;gap:8px;font-weight:700;font-size:15px;letter-spacing:.2px}
.brand small{font-weight:500;color:var(--dim);font-size:12px}
.spacer{flex:1}
.pill{display:inline-flex;align-items:center;gap:7px;padding:5px 11px;border-radius:999px;border:1px solid var(--line);
background:var(--card);color:var(--dim);font-size:12px;white-space:nowrap}
.pill b{color:var(--fg);font-weight:600}
@media(max-width:1000px){#pVerWrap{display:none}}
.dot{width:7px;height:7px;border-radius:50%;background:var(--ok);box-shadow:0 0 0 3px rgba(49,208,170,.16)}
.dot.off{background:var(--dim);box-shadow:none}
.btn{cursor:pointer;border:1px solid var(--line);background:var(--card);color:var(--fg);border-radius:9px;
padding:6px 11px;font-size:12px;transition:.15s;white-space:nowrap}
.btn:hover{border-color:var(--accent);color:var(--accent)}
.btn.on{background:linear-gradient(135deg,rgba(91,140,255,.22),rgba(139,92,246,.22));border-color:var(--accent)}
.btn[disabled]{opacity:.45;cursor:not-allowed}
.wrap{max-width:1200px;margin:0 auto;padding:18px 22px 60px}
nav.tabs{display:flex;gap:6px;margin:0 0 16px;border-bottom:1px solid var(--line);flex-wrap:wrap}
nav.tabs button{background:none;border:0;color:var(--dim);padding:10px 14px;font-size:13px;cursor:pointer;
border-bottom:2px solid transparent;font-weight:600}
nav.tabs button.active{color:var(--fg);border-bottom-color:var(--accent)}
section[hidden],div[hidden],nav[hidden]{display:none!important}
.cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:12px 14px;box-shadow:var(--shadow)}
.card .k{color:var(--dim);font-size:11px;text-transform:uppercase;letter-spacing:.7px}
.card .v{font-size:22px;font-weight:700;margin-top:4px;font-variant-numeric:tabular-nums}
.card .s{color:var(--dim);font-size:11px;margin-top:2px}
.card.acc .v{color:var(--accent)}
.card.bad .v{color:var(--err)}
.charts{display:grid;grid-template-columns:repeat(auto-fit,minmax(290px,1fr));gap:14px;margin-top:14px;
max-width:1120px;margin-left:auto;margin-right:auto}
.chart.wide{grid-column:span 2}
@media(max-width:760px){.chart.wide{grid-column:span 1}}
.panel{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;box-shadow:var(--shadow)}
.panel h3{margin:0 0 4px;font-size:12px;color:var(--dim);letter-spacing:.8px;text-transform:uppercase}
.panel .sub{color:var(--dim);font-size:11px;margin:0 0 8px;font-variant-numeric:tabular-nums}
.chartbox{position:relative;width:100%;max-width:620px;height:190px;margin:0 auto}
.chartbox.small{height:150px;max-width:100%}
.charttip{position:absolute;pointer-events:none;transform:translate(-50%,-115%);background:var(--bg2);
border:1px solid var(--line);border-radius:8px;padding:4px 8px;font-size:11px;color:var(--fg);
box-shadow:var(--shadow);white-space:nowrap;z-index:5}
canvas{display:block;width:100%;height:100%}
.donutbox{width:150px;height:150px;margin:4px auto 6px}
.legend{display:flex;flex-wrap:wrap;gap:4px 12px;justify-content:center;font-size:11px;color:var(--dim)}
.legend i{display:inline-block;width:8px;height:8px;border-radius:2px;margin-right:5px}
.legend b{color:var(--fg);font-weight:600}
.bars{display:flex;flex-direction:column;gap:8px}
.bar{display:grid;grid-template-columns:56px 1fr 52px;gap:10px;align-items:center;font-size:12px}
.bar .t{color:var(--dim)}
.bar .track{height:8px;border-radius:99px;background:rgba(255,255,255,.07);overflow:hidden}
.bar .fill{height:100%;border-radius:99px;background:linear-gradient(90deg,var(--accent),var(--accent2))}
.bar .n{text-align:right;font-variant-numeric:tabular-nums}
.toolbar{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:0 0 12px}
input[type=text],input[type=password],input[type=number],select{background:var(--card);border:1px solid var(--line);color:var(--fg);
border-radius:9px;padding:7px 10px;font-size:12px;outline:none}
input:focus,select:focus{border-color:var(--accent)}
input[type=text]{min-width:210px}
#lpcPin{width:150px;letter-spacing:2px}
#lpcCmd{min-width:300px;font-family:ui-monospace,Consolas,monospace}
table{width:100%;border-collapse:collapse;font-size:12px}
th{position:sticky;top:0;background:color-mix(in srgb,var(--bg2) 88%,transparent);backdrop-filter:blur(8px);
text-align:left;color:var(--dim);font-weight:600;padding:9px 10px;border-bottom:1px solid var(--line);
cursor:pointer;white-space:nowrap;user-select:none}
th:hover{color:var(--fg)}
td{padding:8px 10px;border-bottom:1px solid var(--line);vertical-align:top}
tbody tr{cursor:pointer}
tbody tr:hover{background:rgba(91,140,255,.08)}
.mono{font-family:ui-monospace,Consolas,"Cascadia Mono",monospace}
.m{display:inline-block;min-width:52px;text-align:center;padding:1px 7px;border-radius:6px;font-size:11px;
font-weight:700;letter-spacing:.4px}
.m.get{background:rgba(59,167,255,.16);color:var(--get)}
.m.post{background:rgba(49,208,170,.16);color:var(--post)}
.m.put{background:rgba(245,181,68,.16);color:var(--put)}
.m.del{background:rgba(255,107,122,.16);color:var(--del)}
.m.other{background:rgba(148,160,191,.18);color:var(--dim)}
.st{font-weight:700;font-variant-numeric:tabular-nums}
.st.s2{color:var(--ok)}.st.s3{color:var(--get)}.st.s4{color:var(--warn)}.st.s5{color:var(--err)}
.path{word-break:break-all;max-width:520px}
.tag{display:inline-block;padding:1px 7px;border-radius:6px;font-size:11px;background:rgba(91,140,255,.14);color:var(--accent)}
.dim{color:var(--dim)}
.empty{padding:28px;text-align:center;color:var(--dim)}
#drawer{position:fixed;inset:0 0 0 auto;width:min(720px,94vw);background:var(--bg2);border-left:1px solid var(--line);
box-shadow:-20px 0 50px rgba(0,0,0,.45);transform:translateX(102%);transition:transform .22s ease;z-index:40;
display:flex;flex-direction:column}
#drawer.open{transform:none}
#drawer .dh{display:flex;align-items:center;gap:10px;padding:14px 16px;border-bottom:1px solid var(--line);flex-wrap:wrap}
#drawer .db{flex:1;overflow:auto;padding:14px 16px}
#drawer nav{display:flex;gap:4px;padding:10px 16px 0;flex-wrap:wrap}
#drawer nav button{background:none;border:0;color:var(--dim);padding:7px 10px;border-radius:8px;cursor:pointer;font-size:12px}
#drawer nav button.active{background:var(--card);color:var(--fg)}
pre{margin:0;padding:12px;background:rgba(0,0,0,.28);border:1px solid var(--line);border-radius:10px;
font-family:ui-monospace,Consolas,monospace;font-size:12px;white-space:pre-wrap;word-break:break-word;max-height:56vh;overflow:auto}
html[data-theme=light] pre{background:#f2f5fc}
#lpcOut{min-height:120px;max-height:44vh}
.kv{display:grid;grid-template-columns:130px 1fr;gap:6px 12px;font-size:12px}
.kv .k{color:var(--dim)}
.kv .v{word-break:break-all}
.chips{display:flex;gap:6px;flex-wrap:wrap;margin:0 0 12px}
.chip{border:1px solid var(--line);background:var(--card);border-radius:999px;padding:4px 10px;font-size:11px;cursor:pointer;color:var(--dim)}
.chip.on{border-color:var(--accent);color:var(--accent)}
.chip:hover{border-color:var(--accent)}
.ev{display:grid;grid-template-columns:86px 90px 1fr;gap:10px;padding:7px 4px;border-bottom:1px solid var(--line);font-size:12px}
.ev .t{color:var(--dim);font-variant-numeric:tabular-nums}
.ev .k{color:var(--accent);font-weight:600}
.locked{max-width:640px;margin:50px auto;text-align:center}
.authgate{position:fixed;inset:0;z-index:90;display:flex;align-items:center;justify-content:center;
background:color-mix(in srgb,var(--bg) 82%,transparent);backdrop-filter:blur(16px);padding:20px}
.authcard{width:min(430px,100%);background:var(--bg2);border:1px solid var(--line);border-radius:18px;
box-shadow:0 30px 80px rgba(0,0,0,.55);padding:26px 24px}
.authcard h1{font-size:19px;margin:14px 0 6px}
.authcard p{color:var(--dim);font-size:12px;line-height:1.65;margin:0 0 14px}
.authcard input{width:100%;font-family:ui-monospace,Consolas,monospace;letter-spacing:2px;margin-bottom:10px}
.authcard .btn{width:100%;padding:9px;font-weight:600}
#authMsg{min-height:18px;font-size:12px;color:var(--err);margin-top:8px}
#authMsg.ok{color:var(--ok)}
#tokenPill{cursor:pointer;border-color:rgba(245,181,68,.5);color:var(--warn)}
#tokenPill b{color:var(--warn)}
.pinbanner{display:flex;align-items:center;gap:10px;flex-wrap:wrap;border:1px solid rgba(255,107,122,.45);
background:rgba(255,107,122,.10);border-radius:10px;padding:8px 12px;margin:0 0 12px;font-size:12px}
.pinbanner b{color:var(--err);letter-spacing:1px}
.pinbanner .dim{margin-left:auto}
.locked h1{font-size:20px;margin:0 0 8px}
.locked p{color:var(--dim)}
.locked code{background:rgba(91,140,255,.16);color:var(--accent);padding:2px 7px;border-radius:6px}
#consoleGate{max-width:760px;margin:0 auto;text-align:left}
#consoleGate code{background:rgba(91,140,255,.16);color:var(--accent);padding:2px 7px;border-radius:6px}
#pluBox{margin-top:12px}
.warn{font-size:12px;line-height:1.65;color:#ffbe76;background:rgba(255,190,118,.10);
border:1px solid rgba(255,190,118,.32);border-radius:8px;padding:9px 11px;margin:10px 0 0}
#toast{position:fixed;right:20px;bottom:20px;z-index:60;padding:10px 14px;border-radius:10px;
background:linear-gradient(135deg,var(--accent),var(--accent2));color:#fff;font-size:12px;opacity:0;
transform:translateY(8px);transition:.2s;pointer-events:none}
#toast.on{opacity:1;transform:none}
footer{margin-top:18px;color:var(--dim);font-size:11px;text-align:center}
</style></head><body>)HTML";

    const char *kHtmlBody =
        R"HTML(<div id="authGate" class="authgate" hidden>
  <div class="authcard">
    <div class="brand">Loyal <small>DevPanel</small></div>
    <h1 data-i18n="auth.title">面板已锁定</h1>
    <p data-i18n="auth.p1">输入终端启动日志里的面板令牌（PANEL TOKEN）。它每次启动都会变化，不会写入磁盘。</p>
    <input type="password" id="authToken" autocomplete="off" spellcheck="false" placeholder="xxxx-xxxx-xxxx-xxxx-xxxx-xxxx-xxxx-xxxx" data-i18n-ph="auth.ph">
    <button class="btn" id="authGo" data-i18n="auth.unlock">解锁面板</button>
    <div id="authMsg"></div>
    <p class="dim" data-i18n="auth.p2">连续 5 次错误将锁定 60 秒。令牌只用于访问本面板，不是应用的 Debugger PIN。</p>
  </div>
</div>
<header>
  <div class="brand">Loyal <small>DevPanel</small></div>
  <span class="pill" id="pDebug"><span class="dot" id="dDot"></span><span id="dTxt" data-i18n="dbg.off">调试未开启</span></span>
  <span class="pill" id="pVerWrap"><span data-i18n="pill.plugin">插件</span> <b id="pVer">-</b></span>
  <span class="pill" id="pHost">-</span>
  <span class="pill" id="tokenPill" title="panel token"><span data-i18n="pill.token">令牌</span> <b id="tokState">-</b></span>
  <div class="spacer"></div>
  <button class="btn" id="bPause" data-i18n="btn.pause">暂停</button>
  <select id="selRate" title="refresh"><option value="500">0.5s</option><option value="1000" selected>1s</option><option value="2000">2s</option><option value="5000">5s</option></select>
  <button class="btn" id="bTheme" data-i18n="btn.theme">主题</button>
  <button class="btn" id="bLang">EN</button>
  <button class="btn" id="bOpen" data-i18n="btn.open">打开应用</button>
</header>
<div class="wrap">
<div id="locked" class="locked card" hidden>
  <h1 data-i18n="lock.title">调试未启用</h1>
  <p data-i18n="lock.p1">devpanel 只在 loyal.debug:on 存在时采集数据；当前宿主报告调试已关闭，所以没有任何请求被记录。</p>
  <p data-i18n="lock.p2">在 .loyal 顶层加一行 loyal.debug:on，重启 Loyal 后刷新本页即可。</p>
  <p class="dim" data-i18n="lock.p3">关闭状态下钩子直接返回，不缓存、不统计，生产运行没有额外开销。</p>
</div>
<nav class="tabs">
  <button data-tab="overview" class="active" data-i18n="tab.overview">概览</button>
  <button data-tab="requests" data-i18n="tab.requests">请求</button>
  <button data-tab="routes" data-i18n="tab.routes">路由</button>
  <button data-tab="events" data-i18n="tab.events">事件</button>
  <button data-tab="console" data-i18n="tab.console">调试命令</button>
</nav>

<section id="tab-overview">
  <div class="cards">
    <div class="card acc"><div class="k" data-i18n="c.total">总请求</div><div class="v" id="sTotal">0</div><div class="s" id="sRows">-</div></div>
    <div class="card"><div class="k" data-i18n="c.errors">错误</div><div class="v" id="sErr">0</div><div class="s" id="sErrRate">-</div></div>
    <div class="card"><div class="k" data-i18n="c.avg">平均 / P50</div><div class="v" id="sAvg">0</div><div class="s" id="sP50">-</div></div>
    <div class="card"><div class="k" data-i18n="c.p95">P95 / 最大</div><div class="v" id="sP95">0</div><div class="s" id="sMax">-</div></div>
    <div class="card"><div class="k" data-i18n="c.qps">QPS (60s)</div><div class="v" id="sQps">0</div><div class="s" data-i18n="c.qps.s">当前吞吐</div></div>
    <div class="card"><div class="k" data-i18n="c.bytes">流量</div><div class="v" id="sBytes">0</div><div class="s" data-i18n="c.bytes.s">响应字节</div></div>
    <div class="card"><div class="k" data-i18n="c.routes">路由 / 热重载</div><div class="v" id="sRoutes">0</div><div class="s" id="sReload">-</div></div>
    <div class="card"><div class="k" data-i18n="c.service">服务运行时长</div><div class="v" id="sUp">0</div><div class="s" id="sStarted">-</div></div>
    <div class="card"><div class="k" data-i18n="c.panel">面板运行时长</div><div class="v" id="sPUp">0</div><div class="s" id="sPStarted">-</div></div>
  </div>
  <div class="charts">
    <div class="panel chart wide">
      <h3 data-i18n="h.latency">延迟曲线（ms，最近 180 个请求）</h3>
      <div class="sub" id="latSub">-</div>
      <div class="chartbox"><canvas id="cvLat"></canvas><div id="latTip" class="charttip" hidden></div></div>
    </div>
    <div class="panel chart">
      <h3 data-i18n="h.qps">吞吐（QPS，最近 60 秒）</h3>
      <div class="sub" id="qpsSub">-</div>
      <div class="chartbox small"><canvas id="cvQps"></canvas></div>
    </div>
    <div class="panel chart">
      <h3 data-i18n="h.status">状态分布</h3>
      <div class="donutbox"><canvas id="cvStatus"></canvas></div>
      <div class="legend" id="lgStatus"></div>
    </div>
    <div class="panel chart">
      <h3 data-i18n="h.methods">方法分布</h3>
      <div class="bars" id="bMethods"></div>
    </div>
    <div class="panel chart">
      <h3 data-i18n="h.top">请求最多的路由</h3>
      <div class="bars" id="bTop"></div>
    </div>
  </div>
</section>

<section id="tab-requests" hidden>
  <div class="toolbar">
    <input type="text" id="fText" data-i18n-ph="ph.filter">
    <select id="fMethod"><option value="" data-i18n="f.allMethods">全部方法</option><option>GET</option><option>POST</option><option>PUT</option><option>DELETE</option></select>
    <select id="fClass"><option value="" data-i18n="f.allStatus">全部状态</option><option value="2">2xx</option><option value="3">3xx</option><option value="4">4xx</option><option value="5">5xx</option></select>
    <input type="number" id="fMin" data-i18n-ph="ph.minms" style="width:110px">
    <button class="btn" id="fErr" data-i18n="f.errors">只看错误</button>
    <button class="btn" id="fMatched" data-i18n="f.matched">只看命中路由</button>
    <div class="spacer"></div>
    <button class="btn" id="bCsv" data-i18n="f.csv">导出 CSV</button>
    <button class="btn" id="bJson" data-i18n="f.json">导出 JSON</button>
    <button class="btn" id="bClearReq" data-i18n="f.clear">清空请求</button>
  </div>
  <div class="panel" style="padding:0;overflow:auto;max-height:66vh">
    <table><thead><tr>
      <th data-sort="seq">#</th><th data-sort="time" data-i18n="th.time">时间</th><th data-sort="method" data-i18n="th.method">方法</th>
      <th data-sort="path" data-i18n="th.path">路径</th><th data-sort="status" data-i18n="th.status">状态</th><th data-sort="ms" data-i18n="th.ms">耗时</th>
      <th data-sort="bytes" data-i18n="th.bytes">大小</th><th data-sort="route" data-i18n="th.route">路由</th>
    </tr></thead><tbody id="tbReq"></tbody></table>
    <div class="empty" id="reqEmpty" data-i18n="empty.req">暂无请求</div>
  </div>
</section>

<section id="tab-routes" hidden>
  <div class="toolbar"><input type="text" id="fRoute" data-i18n-ph="ph.route"><div class="spacer"></div>
    <button class="btn" id="bClearEv" data-i18n="f.clearEv">清空事件</button></div>
  <div class="panel" style="padding:0;overflow:auto;max-height:66vh">
    <table><thead><tr><th data-i18n="th.method">方法</th><th data-i18n="th.path">路径</th><th data-i18n="th.hits">命中</th>
      <th data-i18n="th.avg">平均 ms</th><th data-i18n="th.p95">P95 ms</th><th data-i18n="th.err">错误</th></tr></thead>
    <tbody id="tbRoute"></tbody></table>
    <div class="empty" id="routeEmpty" data-i18n="empty.route">路由表为空</div>
  </div>
</section>

<section id="tab-events" hidden>
  <div class="toolbar"><div class="chips" id="evChips" style="margin:0"></div><div class="spacer"></div>
    <span class="dim" id="evCount">0</span></div>
  <div class="panel" style="padding:6px 12px">
    <div class="ev"><div class="t" data-i18n="th.time">时间</div><div class="k" data-i18n="th.kind">类型</div><div data-i18n="th.msg">内容</div></div>
    <div id="evList"></div>
    <div class="empty" id="evEmpty" data-i18n="empty.ev">暂无事件</div>
  </div>
</section>

<section id="tab-console" hidden>
  <div class="panel" id="consoleGate" hidden>
    <h3 data-i18n="con.gateTitle">远程调试未开启</h3>
    <p data-i18n="con.gate1">在业务 .loyal 顶层加一行 loyal.debug.onlyport:off，重启 Loyal 后本页才能发送调试命令。</p>
    <p data-i18n="con.gate2">即使开启，每条命令仍然必须输入启动日志里的 Debugger PIN。</p>
  </div>
  <div id="consoleBox" hidden>
    <div class="pinbanner"><span data-i18n="con.pinbanner">调试 PIN 在终端启动时的黄色横幅里，每次重启都会变化。</span><b>PANEL TOKEN ≠ DEBUGGER PIN</b><span class="dim" data-i18n="con.pinbanner2">面板令牌用于打开本页，调试 PIN 只用于发命令。</span></div>
    <div class="toolbar">
      <input type="password" id="lpcPin" data-i18n-ph="con.pin" autocomplete="off">
      <input type="text" id="lpcCmd" list="lpcCmds" data-i18n-ph="con.cmd" autocomplete="off">
      <datalist id="lpcCmds"></datalist>
      <button class="btn on" id="lpcSend" data-i18n="con.send">发送</button>
      <button class="btn" id="lpcClear" data-i18n="con.clear">清屏</button>
      <span class="dim" id="lpcState"></span>
    </div>
    <div class="chips" id="lpcQuick"></div>
    <div class="panel" style="padding:0"><pre id="lpcOut">-</pre></div>
    <div class="panel" style="margin-top:12px">
      <h3 data-i18n="con.history">命令历史</h3>
      <div id="lpcHist"><div class="dim" id="lpcHistEmpty" data-i18n="con.noHistory">还没有发送过命令</div></div>
    </div>
    <p class="dim" data-i18n="con.note">命令由 devpanel 在本机转发到应用端口，PIN 只在本次请求里使用，不写磁盘、不进日志。</p>

    <div class="panel" id="pluBox">
      <h3 data-i18n="plu.title">插件快捷命令</h3>
      <p class="dim" data-i18n="plu.hint">输入插件命令，例如 devpanel.status；带不带 _plu"..." 包装都可以。请求会带同一个 PIN。</p>
      <div class="toolbar">
        <input type="text" id="pluCmd" list="pluCmds" data-i18n-ph="plu.ph" autocomplete="off">
        <datalist id="pluCmds"></datalist>
        <button class="btn on" id="pluSend" data-i18n="plu.send">发送</button>
        <button class="btn" id="pluClear" data-i18n="plu.clear">清屏</button>
        <span class="dim" id="pluState"></span>
      </div>
      <div class="chips" id="pluQuick"></div>
      <div class="panel" style="padding:0"><pre id="pluOut">-</pre></div>
      <p class="warn" data-i18n="plu.note">责任声明：插件快捷命令的执行逻辑与副作用由插件开发者负责；Loyal 只负责鉴权、分发、异常隔离与记录，不承担由此产生的安全风险。请只加载自己编译的插件。</p>
    </div>
  </div>
</section>

<footer data-i18n="foot">devpanel 默认只监听回环地址（可用插件命令改绑定）· 原始请求/响应不做脱敏 · 需要 loyal.debug:on 才会采集</footer>
</div>

<div id="drawer">
  <div class="dh"><b id="dTitle" data-i18n="d.title">请求详情</b><div class="spacer"></div>
    <button class="btn" id="bCopyCurl" data-i18n="d.copyCurl">复制 curl</button>
    <button class="btn" id="bCopyJson" data-i18n="d.copyJson">复制 JSON</button>
    <button class="btn" id="bClose" data-i18n="d.close">关闭</button></div>
  <nav id="dTabs">
    <button data-dt="overview" class="active" data-i18n="d.overview">概览</button>
    <button data-dt="reqh" data-i18n="d.reqh">请求头</button>
    <button data-dt="reqb" data-i18n="d.reqb">请求体</button>
    <button data-dt="resh" data-i18n="d.resh">响应头</button>
    <button data-dt="resb" data-i18n="d.resb">响应体</button>
    <button data-dt="curl">curl</button>
    <button data-dt="json">JSON</button>
  </nav>
  <div class="db"><div id="dBody"></div></div>
</div>
<div id="toast"></div>
)HTML";
    const char *kHtmlJs =
        R"JS(const $=id=>document.getElementById(id);
const DICT={
zh:{'dbg.on':'调试已开启','dbg.off':'调试未开启','pill.plugin':'插件','pill.app':'应用','pill.panel':'面板','pill.token':'令牌',
'tok.ok':'已解锁','tok.lock':'待输入',
'auth.title':'面板已锁定','auth.p1':'输入终端启动日志里的面板令牌（PANEL TOKEN）。它每次启动都会变化，不会写入磁盘。',
'auth.ph':'面板令牌（终端里的 PANEL TOKEN）','auth.unlock':'解锁面板',
'auth.p2':'连续 5 次错误将锁定 60 秒。令牌只用于访问本面板，不是应用的 Debugger PIN。',
'auth.bad':'令牌错误，请核对终端里的 PANEL TOKEN','auth.locked':'错误次数过多，请 60 秒后再试','auth.ok':'已解锁',
'btn.pause':'暂停','btn.resume':'继续','btn.theme':'主题','btn.open':'打开应用',
'tab.overview':'概览','tab.requests':'请求','tab.routes':'路由','tab.events':'事件','tab.console':'调试命令',
'c.total':'总请求','c.errors':'错误','c.avg':'平均 / P50','c.p95':'P95 / 最大','c.qps':'QPS (60s)','c.qps.s':'当前吞吐',
'c.bytes':'流量','c.bytes.s':'响应字节','c.routes':'路由 / 热重载','c.service':'服务运行时长','c.panel':'面板运行时长',
'h.latency':'延迟曲线（ms，最近 180 个请求）','h.qps':'吞吐（QPS，最近 60 秒）','h.status':'状态分布','h.top':'请求最多的路由','h.methods':'方法分布',
'f.filter':'过滤 path / 路由 / IP','f.allMethods':'全部方法','f.allStatus':'全部状态','f.minms':'最小 ms',
'f.errors':'只看错误','f.matched':'只看命中路由','f.csv':'导出 CSV','f.json':'导出 JSON','f.clear':'清空请求',
'f.clearEv':'清空事件','ph.filter':'过滤 path / 路由 / IP','ph.minms':'最小 ms','ph.route':'过滤路由',
'th.time':'时间','th.method':'方法','th.path':'路径','th.status':'状态','th.ms':'耗时','th.bytes':'大小','th.route':'路由',
'th.hits':'命中','th.avg':'平均 ms','th.p95':'P95 ms','th.err':'错误','th.kind':'类型','th.msg':'内容',
'empty.req':'暂无请求','empty.route':'路由表为空','empty.ev':'暂无事件','empty.data':'暂无数据','empty.wait':'等待请求...',
's.rows':'窗口 {n} 条','s.fail':'{p}% 失败率','s.nofail':'无失败','s.p50':'P50 {v}','s.max':'最大 {v}','s.reload':'重载 {n} 次',
's.started':'服务启动于 {t}','s.panel.started':'面板启动于 {t}','s.events':'{n} 条','s.host':'应用 {h} · 面板 :{p}',
'lock.title':'调试未启用','lock.p1':'devpanel 只在 loyal.debug:on 存在时采集数据；当前宿主报告调试已关闭，所以没有任何请求被记录。',
'lock.p2':'在 .loyal 顶层加一行 loyal.debug:on，重启 Loyal 后刷新本页即可。',
'lock.p3':'关闭状态下钩子直接返回，不缓存、不统计，生产运行没有额外开销。',
'foot':'devpanel 默认只监听回环地址（可用插件命令改绑定）· 原始请求/响应不做脱敏 · 需要 loyal.debug:on 才会采集',
'con.gateTitle':'远程调试未开启','con.gate1':'在业务 .loyal 顶层加一行 loyal.debug.onlyport:off，重启 Loyal 后本页才能发送调试命令。',
'con.gate2':'即使开启，每条命令仍然必须输入启动日志里的 Debugger PIN。',
'con.pinbanner':'调试 PIN 在终端启动时的黄色横幅里，每次重启都会变化。','con.pinbanner2':'面板令牌用于打开本页，调试 PIN 只用于发命令。',
'con.pin':'调试 PIN (1234-ABCD)','con.cmd':'命令，例如 status:"200"','con.send':'发送','con.clear':'清屏',
'con.history':'命令历史','con.noHistory':'还没有发送过命令','con.note':'命令由 devpanel 在本机转发到应用端口，PIN 只在本次请求里使用，不写磁盘、不进日志。',
'con.need':'PIN 和命令都要填','con.sending':'发送中...','con.ok':'已发送','con.err':'转发失败: ','con.noLpc':'宿主未开启远程调试',
'con.quick':'常用命令：','con.status':'HTTP {s}',
'plu.title':'插件快捷命令','plu.hint':'输入插件命令，例如 devpanel.status；带不带 _plu"..." 包装都可以，请求会带同一个 PIN。',
'plu.ph':'插件命令，例如 devpanel.status','plu.send':'发送','plu.clear':'清屏','plu.quick':'快捷：',
'plu.note':'责任声明：插件快捷命令的执行逻辑与副作用由插件开发者负责；Loyal 只负责鉴权、分发、异常隔离与记录，不承担由此产生的安全风险。请只加载自己编译的插件。',
'plu.need':'PIN 和插件命令都要填','plu.sending':'发送中...','plu.err':'插件命令失败: ','plu.empty':'插件命令返回空结果',
'plu.q1':'面板状态','plu.q2':'允许其他端口访问面板','plu.q3':'恢复只监听本机','plu.q4':'面板 ping','plu.q5':'middleware ping','plu.q6':'debugger 路由',
'd.title':'请求详情','d.copyCurl':'复制 curl','d.copyJson':'复制 JSON','d.close':'关闭','d.overview':'概览',
'd.reqh':'请求头','d.reqb':'请求体','d.resh':'响应头','d.resb':'响应体',
'd.seq':'序号','d.time':'时间','d.method':'方法','d.path':'路径','d.query':'查询串','d.http':'HTTP','d.ip':'客户端',
'd.status':'状态','d.dur':'耗时','d.resBytes':'响应大小','d.reqBytes':'请求体','d.routeHit':'命中路由','d.nohit':'否（静态/404/LPC）',
'd.trunc':'（已截断）','d.empty':'（空）',
'toast.copied':'已复制','toast.copyFail':'复制失败，请手动选择文本','toast.csv':'CSV 已导出 {n} 条','toast.json':'JSON 由面板服务端生成并下载',
'toast.clearReq':'清空所有请求记录？','toast.lpcOff':'远程调试未开启','toast.pinOnly':'PIN 只在内存中使用，刷新页面即清空',
'offline':'面板离线','csv.head':'CSV 已导出'},
en:{'dbg.on':'Debugging enabled','dbg.off':'Debugging off','pill.plugin':'Plugin','pill.app':'App','pill.panel':'Panel','pill.token':'Token',
'tok.ok':'unlocked','tok.lock':'required',
'auth.title':'Panel locked','auth.p1':'Enter the panel token (PANEL TOKEN) printed in the terminal at startup. It changes on every start and is never written to disk.',
'auth.ph':'Panel token (PANEL TOKEN from the terminal)','auth.unlock':'Unlock panel',
'auth.p2':'Five wrong attempts lock this client for 60 seconds. This token protects the panel only; it is not the app Debugger PIN.',
'auth.bad':'Wrong token, check the PANEL TOKEN in the terminal','auth.locked':'Too many attempts, try again in 60 seconds','auth.ok':'unlocked',
'btn.pause':'Pause','btn.resume':'Resume','btn.theme':'Theme','btn.open':'Open app',
'tab.overview':'Overview','tab.requests':'Requests','tab.routes':'Routes','tab.events':'Events','tab.console':'Console',
'c.total':'Requests','c.errors':'Errors','c.avg':'Avg / P50','c.p95':'P95 / Max','c.qps':'QPS (60s)','c.qps.s':'current throughput',
'c.bytes':'Traffic','c.bytes.s':'response bytes','c.routes':'Routes / reloads','c.service':'Service uptime','c.panel':'Panel uptime',
'h.latency':'Latency (ms, last 180 requests)','h.qps':'Throughput (QPS, last 60s)','h.status':'Status distribution','h.top':'Busiest routes','h.methods':'Methods',
'f.filter':'Filter path / route / IP','f.allMethods':'All methods','f.allStatus':'All status','f.minms':'Min ms',
'f.errors':'Errors only','f.matched':'Matched only','f.csv':'Export CSV','f.json':'Export JSON','f.clear':'Clear requests',
'f.clearEv':'Clear events','ph.filter':'Filter path / route / IP','ph.minms':'Min ms','ph.route':'Filter routes',
'th.time':'Time','th.method':'Method','th.path':'Path','th.status':'Status','th.ms':'Duration','th.bytes':'Size','th.route':'Route',
'th.hits':'Hits','th.avg':'Avg ms','th.p95':'P95 ms','th.err':'Errors','th.kind':'Kind','th.msg':'Message',
'empty.req':'No requests yet','empty.route':'Route table is empty','empty.ev':'No events yet','empty.data':'No data','empty.wait':'Waiting for requests...',
's.rows':'{n} in window','s.fail':'{p}% failed','s.nofail':'no failures','s.p50':'P50 {v}','s.max':'max {v}','s.reload':'{n} reload(s)',
's.started':'service started at {t}','s.panel.started':'panel started at {t}','s.events':'{n} event(s)','s.host':'App {h} · Panel :{p}',
'lock.title':'Debugging is disabled','lock.p1':'devpanel only captures when loyal.debug:on is present; the host reports debugging off, so nothing is recorded.',
'lock.p2':'Add a top-level loyal.debug:on line to .loyal, restart Loyal and reload this page.',
'lock.p3':'While disabled the hooks return immediately: no buffering, no stats, no overhead in production.',
'foot':'devpanel listens on loopback by default (a plugin command can rebind it) · raw request/response, no masking · requires loyal.debug:on',
'con.gateTitle':'Remote debugging is off','con.gate1':'Add a top-level loyal.debug.onlyport:off line to the app .loyal and restart Loyal to send commands from this page.',
'con.gate2':'Even when enabled, every command still requires the Debugger PIN printed at startup.',
'con.pinbanner':'The Debugger PIN is in the yellow startup banner in the terminal and changes on every restart.','con.pinbanner2':'The panel token opens this page; the Debugger PIN authorizes commands.',
'con.pin':'Debugger PIN (1234-ABCD)','con.cmd':'Command, e.g. status:"200"','con.send':'Send','con.clear':'Clear',
'con.history':'Command history','con.noHistory':'No command sent yet','con.note':'Commands are relayed by devpanel to the app port on this machine; the PIN is used per request only, never written to disk or logs.',
'con.need':'PIN and command are both required','con.sending':'Sending...','con.ok':'Sent','con.err':'Relay failed: ','con.noLpc':'host remote debugging is off',
'con.quick':'Quick commands:','con.status':'HTTP {s}',
'plu.title':'Plugin quick commands','plu.hint':'Type a plugin command such as devpanel.status; the optional _plu"..." wrapper is accepted. The same PIN is sent along.',
'plu.ph':'Plugin command, e.g. devpanel.status','plu.send':'Send','plu.clear':'Clear','plu.quick':'Quick:',
'plu.note':'Disclaimer: plugin quick commands and their side effects are the plugin developer\'s responsibility. Loyal only authenticates, dispatches, isolates failures and logs; it accepts no liability for security consequences. Load only plugins you built yourself.',
'plu.need':'PIN and plugin command are both required','plu.sending':'Sending...','plu.err':'Plugin command failed: ','plu.empty':'plugin command returned an empty result',
'plu.q1':'Panel status','plu.q2':'Allow other ports to reach the panel','plu.q3':'Loopback only again','plu.q4':'Panel ping','plu.q5':'middleware ping','plu.q6':'debugger routes',
'd.title':'Request detail','d.copyCurl':'Copy curl','d.copyJson':'Copy JSON','d.close':'Close','d.overview':'Overview',
'd.reqh':'Req headers','d.reqb':'Req body','d.resh':'Res headers','d.resb':'Res body',
'd.seq':'Seq','d.time':'Time','d.method':'Method','d.path':'Path','d.query':'Query','d.http':'HTTP','d.ip':'Client',
'd.status':'Status','d.dur':'Duration','d.resBytes':'Response size','d.reqBytes':'Request body','d.routeHit':'Matched route','d.nohit':'No (static/404/LPC)',
'd.trunc':'(truncated)','d.empty':'(empty)',
'toast.copied':'Copied','toast.copyFail':'Copy failed, select the text manually','toast.csv':'CSV exported ({n} rows)','toast.json':'JSON is generated and downloaded by the panel',
'toast.clearReq':'Clear all captured requests?','toast.lpcOff':'Remote debugging is off','toast.pinOnly':'PIN stays in memory and is cleared on reload',
'offline':'panel offline','csv.head':''}};
let lang=localStorage.getItem('dv-lang')||((navigator.language||'zh').toLowerCase().startsWith('zh')?'zh':'en');
function t(k,v){let s=(DICT[lang]&&DICT[lang][k])||DICT.en[k]||k;if(v)Object.keys(v).forEach(i=>{s=s.split('{'+i+'}').join(v[i]);});return s;}
function applyI18n(){
 document.documentElement.lang=lang==='zh'?'zh-CN':'en';
 document.querySelectorAll('[data-i18n]').forEach(el=>{el.textContent=t(el.dataset.i18n);});
 document.querySelectorAll('[data-i18n-ph]').forEach(el=>{el.placeholder=t(el.dataset.i18nPh);});
 $('bLang').textContent=lang==='zh'?'EN':'中文';
 renderLpcQuick();
 renderPluQuick();
 if(S)render();
}
let S=null,tab='overview',paused=false,detail=null,detailTab='overview';
let TOKEN=sessionStorage.getItem('dv-token')||'';
let sortKey='seq',sortDir=-1,onlyErr=false,onlyMatched=false,evKind='',lpcHist=[];
const F={text:'',method:'',cls:'',min:''};
const esc=s=>String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const fmtBytes=n=>{n=Number(n)||0;if(n<1024)return n+' B';if(n<1048576)return (n/1024).toFixed(1)+' KB';if(n<1073741824)return (n/1048576).toFixed(2)+' MB';return (n/1073741824).toFixed(2)+' GB';};
const fmtMs=v=>{v=Number(v)||0;return v<10?v.toFixed(2):v<1000?v.toFixed(1):(v/1000).toFixed(2)+'s';};
const fmtUp=ms=>{ms=Number(ms)||0;const s=Math.floor(ms/1000),m=Math.floor(s/60),h=Math.floor(m/60),d=Math.floor(h/24);return d?d+'d '+(h%24)+'h':h?h+'h '+(m%60)+'m':m?m+'m '+(s%60)+'s':s+'s';};
function toast(tx){const el=$('toast');el.textContent=tx;el.classList.add('on');clearTimeout(window._tt);window._tt=setTimeout(()=>el.classList.remove('on'),1800);}
async function copyText(tx){try{await navigator.clipboard.writeText(tx);return true;}catch(e){}
 const ta=document.createElement('textarea');ta.value=tx;ta.style.position='fixed';ta.style.opacity='0';document.body.appendChild(ta);ta.select();
 let ok=false;try{ok=document.execCommand('copy');}catch(e2){}document.body.removeChild(ta);return ok;}

/* 面板令牌：所有 /api/* 请求都带 X-Loyal-Panel-Token；401/429 时弹解锁层 */
function showAuth(msg){
 $('authGate').hidden=false;
 $('authMsg').textContent=msg||'';
 $('authMsg').className=msg?'':'ok';
 $('tokState').textContent=t('tok.lock');
 setTimeout(()=>{const el=$('authToken');if(el&&!el.value)el.focus();},80);
}
function hideAuth(){$('authGate').hidden=true;$('authMsg').textContent='';$('tokState').textContent=t('tok.ok');}
async function api(path,opt={}){
 opt.headers=Object.assign({},opt.headers||{},{'X-Loyal-Panel-Token':TOKEN});
 const r=await fetch(path,opt);
 if(r.status===401){showAuth(t('auth.bad'));}
 else if(r.status===429){showAuth(t('auth.locked'));}
 return r;
}
async function authCheck(tok,silent){
 try{
  const r=await fetch('/api/auth',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({token:tok})});
  if(r.ok){
   TOKEN=tok;sessionStorage.setItem('dv-token',tok);
   const j=await r.json();hideAuth();
   if(!silent)toast(t('auth.ok')+' · '+j.version);
   return true;
  }
  if(!silent)showAuth(r.status===429?t('auth.locked'):t('auth.bad'));
  else showAuth('');
 }catch(e){if(!silent)showAuth(e.message);}
 return false;
}
async function unlock(){
 const v=$('authToken').value.trim();
 if(!v)return;
 if(await authCheck(v,false)){$('authToken').value='';poll();}
}
const mclass=m=>m==='GET'?'get':m==='POST'?'post':(m==='PUT'||m==='PATCH')?'put':m==='DELETE'?'del':'other';
const sclass=s=>s>=500?'s5':s>=400?'s4':s>=300?'s3':'s2';
)JS"
        R"JS(function filtered(){
 return (S?.recent||[]).filter(r=>{
  if(onlyErr&&!(r.status>=400))return false;
  if(onlyMatched&&!r.matched)return false;
  if(F.method&&r.method!==F.method)return false;
  if(F.cls&&Math.floor(r.status/100)!==Number(F.cls))return false;
  if(F.min!==''&&Number(r.ms)<Number(F.min))return false;
  if(F.text){const q=F.text.toLowerCase();if(!(r.path.toLowerCase().includes(q)||(r.route||'').toLowerCase().includes(q)||(r.ip||'').includes(q)))return false;}
  return true;
 }).sort((a,b)=>{let x=a[sortKey],y=b[sortKey];
  if(sortKey==='time'||sortKey==='path'||sortKey==='method'||sortKey==='route'){x=String(x);y=String(y);return sortDir*x.localeCompare(y);}
  return sortDir*((Number(x)||0)-(Number(y)||0));});
}

function renderOverview(){
 const s=S?.stats||{};
 $('sTotal').textContent=s.total??0;
 $('sRows').textContent=t('s.rows',{n:(S?.recent?.length??0)});
 $('sErr').textContent=s.errors??0;
 $('sErrRate').textContent=(s.total?t('s.fail',{p:(s.errors/s.total*100).toFixed(1)}):t('s.nofail'));
 $('sAvg').textContent=fmtMs(s.avg_ms);
 $('sP50').textContent=t('s.p50',{v:fmtMs(s.p50_ms)});
 $('sP95').textContent=fmtMs(s.p95_ms);
 $('sMax').textContent=t('s.max',{v:fmtMs(s.max_ms)});
 $('sQps').textContent=(s.qps??0).toFixed(2);
 $('sBytes').textContent=fmtBytes(s.bytes);
 $('sRoutes').textContent=s.routes??0;
 $('sReload').textContent=t('s.reload',{n:s.reloads??0});
 $('sUp').textContent=fmtUp(S?.uptime_ms??0);
 $('sStarted').textContent=S?.service_started?t('s.started',{t:S.service_started}):'-';
 $('sPUp').textContent=fmtUp(S?.panel_uptime_ms??S?.uptime_ms??0);
 $('sPStarted').textContent=S?.panel_started?t('s.panel.started',{t:S.panel_started}):'-';
 const dist=S?.status_dist||[];const tot=dist.reduce((a,b)=>a+b.count,0)||1;
 $('latSub').textContent=`avg ${fmtMs(s.avg_ms)} · p95 ${fmtMs(s.p95_ms)} · max ${fmtMs(s.max_ms)}`;
 $('qpsSub').textContent=`now ${(s.qps??0).toFixed(2)} req/s · peak ${qpsPeak(S?.qps_series||[])} req/s`;
 $('lgStatus').innerHTML=dist.length?dist.map(d=>`<span><i style="background:${statusColor(d.code)}"></i>${d.code} <b>${d.count}</b> · ${(d.count/tot*100).toFixed(0)}%</span>`).join(''):'<span class="dim">'+t('empty.data')+'</span>';
 const top=(S?.top_routes||[]).slice(0,8);const tmax=Math.max(1,...top.map(x=>x.count));
 $('bTop').innerHTML=top.length?top.map(x=>`<div class="bar"><span class="t mono" title="${esc(x.route)}" style="overflow:hidden;text-overflow:ellipsis">${esc(x.route)}</span>
  <div class="track"><div class="fill" style="width:${Math.max(3,x.count/tmax*100)}%"></div></div><span class="n">${x.count} · ${fmtMs(x.avg_ms)}</span></div>`).join(''):'<div class="dim">'+t('empty.data')+'</div>';
 const md=S?.method_dist||[];const mmax=Math.max(1,...md.map(m=>m.count));
 $('bMethods').innerHTML=md.length?md.map(m=>`<div class="bar"><span class="t">${esc(m.method)}</span>
  <div class="track"><div class="fill" style="width:${Math.max(3,m.count/mmax*100)}%"></div></div><span class="n">${m.count}</span></div>`).join(''):'<div class="dim">'+t('empty.data')+'</div>';
 drawLatency(S?.timeline||[]);
 drawQps(S?.qps_series||[]);
 drawStatus(dist);
}

const cssVar=n=>getComputedStyle(document.documentElement).getPropertyValue(n).trim();
const statusColor=c=>c>=500?'#ff6b7a':c>=400?'#f5b544':c>=300?'#3ba7ff':'#31d0aa';
const qpsPeak=ser=>{const m=Math.max(0,...ser.map(Number));return (m/5).toFixed(2);};
let LAT=null;
function prep(id,h){
 const cv=$(id);if(!cv)return null;const box=cv.parentElement;
 const w=Math.max(120,box.clientWidth||300),hh=h||box.clientHeight||150;
 const dpr=window.devicePixelRatio||1;cv.width=Math.round(w*dpr);cv.height=Math.round(hh*dpr);
 const g=cv.getContext('2d');g.setTransform(dpr,0,0,dpr,0,0);g.clearRect(0,0,w,hh);
 return {g,w,h:hh};
}
function drawLatency(tl){
 const c=prep('cvLat',190);if(!c)return;const {g,w,h}=c;
 const padL=40,padR=12,padT=12,padB=22,pw=w-padL-padR,ph=h-padT-padB;
 const dim=cssVar('--dim')||'#94a0bf',line=cssVar('--line')||'rgba(255,255,255,.09)';
 g.strokeStyle=line;g.lineWidth=1;g.font='10px Consolas';g.fillStyle=dim;
 const maxRaw=Math.max(1,...tl.map(x=>Number(x.ms)||0));
 const maxV=maxRaw*1.12;
 for(let i=0;i<=4;i++){const y=padT+i*ph/4;g.beginPath();g.moveTo(padL,y);g.lineTo(w-padR,y);g.stroke();
  const v=maxV*(1-i/4);g.fillText(v<10?v.toFixed(1):Math.round(v)+'ms',2,y+3);}
 if(!tl.length){g.fillStyle=dim;g.font='12px Segoe UI';g.fillText(t('empty.wait'),padL+10,padT+ph/2);LAT=null;return;}
 const n=tl.length,step=n>1?pw/(n-1):0;
 const pts=tl.map((x,i)=>({x:padL+(n>1?i*step:pw/2),y:padT+ph*(1-Math.min(1,(Number(x.ms)||0)/maxV)),ms:Number(x.ms)||0,status:Number(x.status)||0,ago:Number(x.ago)||0}));
 const grad=g.createLinearGradient(0,padT,0,padT+ph);grad.addColorStop(0,'rgba(91,140,255,.34)');grad.addColorStop(1,'rgba(91,140,255,.02)');
 g.beginPath();g.moveTo(pts[0].x,padT+ph);pts.forEach(p=>g.lineTo(p.x,p.y));g.lineTo(pts[pts.length-1].x,padT+ph);g.closePath();g.fillStyle=grad;g.fill();
 g.beginPath();pts.forEach((p,i)=>i?g.lineTo(p.x,p.y):g.moveTo(p.x,p.y));g.strokeStyle='#5b8cff';g.lineWidth=2;g.lineJoin='round';g.stroke();
 const p95=Number(S?.stats?.p95_ms)||0;
 if(p95>0){const y=padT+ph*(1-Math.min(1,p95/maxV));g.setLineDash([4,4]);g.strokeStyle='rgba(245,181,68,.75)';g.lineWidth=1;
  g.beginPath();g.moveTo(padL,y);g.lineTo(w-padR,y);g.stroke();g.setLineDash([]);
  g.fillStyle='#f5b544';g.font='10px Consolas';g.fillText('p95 '+p95.toFixed(1),w-padR-58,y-4);}
 pts.forEach(p=>{if(p.status>=400){g.beginPath();g.arc(p.x,p.y,2.6,0,Math.PI*2);g.fillStyle=p.status>=500?'#ff6b7a':'#f5b544';g.fill();}});
 g.fillStyle=dim;g.font='10px Consolas';g.fillText('oldest',padL,h-6);g.fillText('now',w-padR-18,h-6);
 LAT={pts,padL,padR};
}
function drawQps(ser){
 const c=prep('cvQps',150);if(!c)return;const {g,w,h}=c;
 const padL=30,padR=8,padT=12,padB=18,pw=w-padL-padR,ph=h-padT-padB;
 const dim=cssVar('--dim')||'#94a0bf',line=cssVar('--line')||'rgba(255,255,255,.09)';
 const vals=ser.length?ser.map(Number):[];const peak=vals.length?Math.max(0,...vals)/5:0;
 const maxV=Math.max(1,peak*1.2);
 g.strokeStyle=line;g.lineWidth=1;g.font='10px Consolas';g.fillStyle=dim;
 for(let i=0;i<=3;i++){const y=padT+i*ph/3;g.beginPath();g.moveTo(padL,y);g.lineTo(w-padR,y);g.stroke();}
 if(!vals.length||peak===0){g.fillStyle=dim;g.font='12px Segoe UI';g.fillText(t('empty.wait'),padL+8,padT+ph/2);return;}
 const n=vals.length,slot=pw/n,bw=Math.max(2,slot-3);
 vals.forEach((v,i)=>{const qps=v/5;const bh=ph*Math.min(1,qps/maxV);const x=padL+i*slot+1.5,y=padT+ph-bh;
  const gr=g.createLinearGradient(0,y,0,padT+ph);gr.addColorStop(0,'#8b5cf6');gr.addColorStop(1,'rgba(91,140,255,.35)');
  g.fillStyle=gr;const r=Math.min(3,bw/2);g.beginPath();g.moveTo(x,padT+ph);g.lineTo(x,y+r);g.quadraticCurveTo(x,y,x+r,y);g.lineTo(x+bw-r,y);g.quadraticCurveTo(x+bw,y,x+bw,y+r);g.lineTo(x+bw,padT+ph);g.closePath();g.fill();});
 g.fillStyle=dim;g.fillText('60s',padL,h-5);g.fillText('now',w-padR-18,h-5);
 g.fillStyle='#8b5cf6';g.font='10px Consolas';g.fillText('peak '+(peak).toFixed(1),padL+2,padT-2);
}
function drawStatus(dist){
 const c=prep('cvStatus',150);if(!c)return;const {g,w,h}=c;
 const cx=w/2,cy=h/2,r=Math.min(w,h)/2-6,ir=r*0.62;
 const tot=dist.reduce((a,b)=>a+b.count,0);
 g.lineWidth=r-ir;
 if(!tot){g.strokeStyle='rgba(148,160,191,.25)';g.beginPath();g.arc(cx,cy,(r+ir)/2,0,Math.PI*2);g.stroke();}
 else{
  let a=-Math.PI/2;
  dist.forEach(d=>{const frac=d.count/tot;const a2=a+Math.PI*2*frac;
   g.strokeStyle=statusColor(d.code);g.beginPath();g.arc(cx,cy,(r+ir)/2,a,a2);g.stroke();a=a2;});
 }
 g.fillStyle=cssVar('--fg')||'#e8ecf8';g.font='700 20px Segoe UI';g.textAlign='center';g.textBaseline='middle';
 g.fillText(String(tot),cx,cy-5);
 g.fillStyle=cssVar('--dim')||'#94a0bf';g.font='10px Segoe UI';g.fillText('requests',cx,cy+14);
 g.textAlign='start';g.textBaseline='alphabetic';
}
function bindLatTip(){
 const cv=$('cvLat'),tip=$('latTip');if(!cv||!tip)return;
 cv.addEventListener('mousemove',e=>{
  if(!LAT||!LAT.pts.length){tip.hidden=true;return;}
  const rect=cv.getBoundingClientRect();const x=e.clientX-rect.left;
  let best=LAT.pts[0],bd=1e9;LAT.pts.forEach(p=>{const d=Math.abs(p.x-x);if(d<bd){bd=d;best=p;}});
  if(bd>24){tip.hidden=true;return;}
  tip.hidden=false;tip.style.left=best.x+'px';tip.style.top=best.y+'px';
  tip.textContent='#'+(LAT.pts.indexOf(best)+1)+' · '+fmtMs(best.ms)+' · HTTP '+best.status+' · '+Math.round(best.ago/1000)+'s ago';
 });
 cv.addEventListener('mouseleave',()=>{tip.hidden=true;});
}

function renderRequests(){
 const list=filtered();const tb=$('tbReq');
 $('reqEmpty').hidden=list.length>0;
 tb.innerHTML=list.slice(0,500).map(r=>`<tr data-id="${r.seq}">
  <td class="dim">${r.seq}</td><td class="mono dim">${esc(r.time)}</td>
  <td><span class="m ${mclass(r.method)}">${esc(r.method)}</span></td>
  <td class="mono path">${esc(r.path)}</td>
  <td><span class="st ${sclass(r.status)}">${r.status}</span></td>
  <td class="mono">${fmtMs(r.ms)}</td><td class="mono dim">${fmtBytes(r.bytes)}</td>
  <td>${r.route?'<span class="tag">'+esc(r.route)+'</span>':'<span class="dim">-</span>'}</td></tr>`).join('');
}

function renderRoutes(){
 const q=($('fRoute').value||'').toLowerCase();
 const list=(S?.routes||[]).filter(r=>!q||r.path.toLowerCase().includes(q)||r.method.toLowerCase().includes(q));
 $('routeEmpty').hidden=list.length>0;
 $('tbRoute').innerHTML=list.map(r=>`<tr data-route="${esc(r.path)}">
  <td><span class="m ${mclass(r.method)}">${esc(r.method)}</span></td>
  <td class="mono path">${esc(r.path)}</td><td>${r.count}</td>
  <td class="mono">${r.count?fmtMs(r.avg_ms):'-'}</td><td class="mono">${r.count?fmtMs(r.p95_ms):'-'}</td>
  <td class="mono ${r.errors?'st s5':''}">${r.errors}</td></tr>`).join('');
}

function renderEvents(){
 const all=S?.events||[];const kinds=[...new Set(all.map(e=>e.kind))];
 $('evChips').innerHTML=`<span class="chip ${evKind===''?'on':''}" data-k="">${lang==='zh'?'全部':'All'}</span>`+kinds.map(k=>`<span class="chip ${evKind===k?'on':''}" data-k="${esc(k)}">${esc(k)}</span>`).join('');
 const list=all.filter(e=>!evKind||e.kind===evKind);
 $('evCount').textContent=t('s.events',{n:list.length});
 $('evEmpty').hidden=list.length>0;
 $('evList').innerHTML=list.slice().reverse().map(e=>`<div class="ev"><div class="t">${esc(e.time)}</div><div class="k">${esc(e.kind)}</div><div>${esc(e.msg)}</div></div>`).join('');
}

function render(){
 if(!S)return;
 const dbg=!!S.debug;
 $('dDot').className='dot'+(dbg?'':' off');
 $('dTxt').textContent=t(dbg?'dbg.on':'dbg.off');
 $('pVer').textContent=S.version||'-';
 $('pHost').innerHTML=esc(t('s.host',{h:S.host||'-',p:S.endpoint_port}));
 $('locked').hidden=dbg;
 document.querySelector('nav.tabs').hidden=!dbg;
 $('tab-overview').hidden=!dbg||tab!=='overview';
 $('tab-requests').hidden=!dbg||tab!=='requests';
 $('tab-routes').hidden=!dbg||tab!=='routes';
 $('tab-events').hidden=!dbg||tab!=='events';
 $('tab-console').hidden=!dbg||tab!=='console';
 if(!dbg)return;
 renderOverview();renderRequests();renderRoutes();renderEvents();
 const lpcOk=!!(S.debug&&S.lpc_remote);
 $('consoleGate').hidden=lpcOk;
 $('consoleBox').hidden=!lpcOk;
 if($('pluBox'))$('pluBox').hidden=false;
 if(detail){const fresh=(S.recent||[]).find(r=>r.seq===detail.seq);if(fresh)Object.assign(detail,fresh);}
}

function renderDetail(){
 const b=$('dBody');if(!detail){b.innerHTML='';return;}
 const d=detail;
 $('dTitle').textContent=d.method+' '+d.path;
 document.querySelectorAll('#dTabs button').forEach(x=>x.classList.toggle('active',x.dataset.dt===detailTab));
 if(detailTab==='overview'){
  b.innerHTML=`<div class="kv">
   <div class="k">${t('d.seq')}</div><div class="v">#${d.seq}</div>
   <div class="k">${t('d.time')}</div><div class="v">${esc(d.time)}</div>
   <div class="k">${t('d.method')}</div><div class="v"><span class="m ${mclass(d.method)}">${esc(d.method)}</span></div>
   <div class="k">${t('d.path')}</div><div class="v mono">${esc(d.path)}</div>
   <div class="k">${t('d.query')}</div><div class="v mono">${esc(d.query||'-')}</div>
   <div class="k">${t('d.http')}</div><div class="v mono">${esc(d.ver||'-')}</div>
   <div class="k">${t('d.ip')}</div><div class="v mono">${esc(d.ip||'-')}</div>
   <div class="k">${t('d.status')}</div><div class="v"><span class="st ${sclass(d.status)}">${d.status}</span></div>
   <div class="k">${t('d.dur')}</div><div class="v">${fmtMs(d.ms)}</div>
   <div class="k">${t('d.resBytes')}</div><div class="v">${fmtBytes(d.bytes)}</div>
   <div class="k">${t('d.reqBytes')}</div><div class="v">${fmtBytes(d.req_body_bytes)}${d.req_body_trunc?t('d.trunc'):''}</div>
   <div class="k">${t('d.routeHit')}</div><div class="v">${d.matched?'<span class="tag">'+esc(d.route)+'</span>':t('d.nohit')}</div>
  </div>`;
 } else if(detailTab==='reqh') b.innerHTML=`<pre>${esc(d.req_headers||t('d.empty'))}</pre>`;
 else if(detailTab==='reqb') b.innerHTML=`<pre>${esc(d.req_body||t('d.empty'))}</pre>`;
 else if(detailTab==='resh') b.innerHTML=`<pre>${esc(d.res_headers||t('d.empty'))}</pre>`;
 else if(detailTab==='resb') b.innerHTML=`<pre>${esc(d.res_body||t('d.empty'))}</pre>`;
 else if(detailTab==='curl') b.innerHTML=`<pre>${esc(d.curl||'')}</pre>`;
 else if(detailTab==='json') b.innerHTML=`<pre>${esc(JSON.stringify(d,null,2))}</pre>`;
}

async function openDetail(id){
 try{
  const r=await api('/api/request?id='+encodeURIComponent(id));
  detail=await r.json();
  if(detail.error){toast(t('empty.req'));return;}
  detailTab='overview';$('drawer').classList.add('open');renderDetail();
 }catch(e){toast('detail: '+e.message);}
}
)JS"
        R"JS(const LPC_QUICK=[
 {c:'servers.shutdown',z:'关闭服务器',e:'Shutdown server'},
 {c:'servers.reboot',z:'重启服务器',e:'Reboot server'},
 {c:'status:"200"',z:'设置状态码',e:'Set status'},
 {c:'ban:"user"',z:'封禁用户',e:'Ban user'},
 {c:'unban:"user"',z:'解封用户',e:'Unban user'},
 {c:'kick:"user"',z:'踢出用户',e:'Kick user'},
 {c:'exc:"dir"',z:'执行 shell 命令',e:'Run shell command'},
 {c:'system:"ver"',z:'系统信息',e:'System info'},
 {c:'kill:1234',z:'结束指定 PID',e:'Kill pid'},
 {c:'return:"hello"',z:'直接返回文本',e:'Return text'},
 {c:'jump:"/"',z:'重定向到路径',e:'Redirect'}];

function renderLpcQuick(){
 const box=$('lpcQuick');if(!box)return;
 const dl=$('lpcCmds');
 box.innerHTML=`<span class="dim">${t('con.quick')}</span>`+LPC_QUICK.map(q=>`<span class="chip" data-cmd="${esc(q.c)}">${esc(lang==='zh'?q.z:q.e)}</span>`).join('');
 dl.innerHTML=LPC_QUICK.map(q=>`<option value="${esc(q.c)}">${esc(lang==='zh'?q.z:q.e)}</option>`).join('');
}

const PLU_QUICK=[
 {c:'devpanel.status',k:'plu.q1'},
 {c:'devpanel.remote:on',k:'plu.q2'},
 {c:'devpanel.remote:off',k:'plu.q3'},
 {c:'devpanel.ping',k:'plu.q4'},
 {c:'middleware.ping',k:'plu.q5'},
 {c:'debugger.routes',k:'plu.q6'}];

function renderPluQuick(){
 const box=$('pluQuick');if(!box)return;
 box.innerHTML=`<span class="dim">${t('plu.quick')}</span>`+PLU_QUICK.map(q=>`<span class="chip" data-pcmd="${esc(q.c)}">${esc(t(q.k))}</span>`).join('');
 $('pluCmds').innerHTML=PLU_QUICK.map(q=>`<option value="${esc(q.c)}">${esc(t(q.k))}</option>`).join('');
}

function stripPlu(cmd){
 const m=String(cmd||'').trim().match(/^_plu\s*"([\s\S]*)"$/);
 return m?m[1]:String(cmd||'').trim();
}

function pushHist(cmd,status,body){
 lpcHist.unshift({time:new Date().toLocaleTimeString(),cmd,status,body});
 lpcHist=lpcHist.slice(0,30);
 $('lpcHist').innerHTML=lpcHist.map(h=>`<div class="ev"><div class="t">${esc(h.time)}</div><div class="k">HTTP ${h.status}</div><div class="mono">${esc(h.cmd)}</div></div>`).join('');
}

async function sendLpc(){
 const pin=$('lpcPin').value.trim(),cmd=$('lpcCmd').value.trim();
 if(/^_plu(\s|")/.test(cmd)){await sendPlu(cmd);return;}
 if(!pin||!cmd){toast(t('con.need'));return;}
 if(!S||!S.lpc_remote){toast(t('toast.lpcOff'));return;}
 $('lpcState').textContent=t('con.sending');
 try{
  const r=await api('/api/lpc',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({pin:pin,cmd:cmd})});
  const j=await r.json();
  if(j.error){$('lpcState').textContent='';$('lpcOut').textContent=t('con.err')+j.error;toast(t('con.err')+j.error);return;}
  $('lpcState').textContent=t('con.status',{s:j.status});
  $('lpcOut').textContent='HTTP '+j.status+'\n\n'+(j.body||'');
  pushHist(cmd,j.status,j.body||'');
  toast(t('con.ok')+' · HTTP '+j.status);
 }catch(e){$('lpcState').textContent='';$('lpcOut').textContent=t('con.err')+e.message;toast(t('con.err')+e.message);}
}

async function sendPlu(arg){
 const pin=$('lpcPin').value.trim();
 const cmd=stripPlu(arg||$('pluCmd').value);
 if(!pin||!cmd){toast(t('plu.need'));return;}
 if(!S||!S.debug||!S.lpc_remote){toast(t('toast.lpcOff'));return;}
 $('pluState').textContent=t('plu.sending');
 try{
  const r=await api('/api/plu',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({pin:pin,cmd:cmd})});
  const j=await r.json();
  if(j.error){$('pluState').textContent='';$('pluOut').textContent=t('plu.err')+j.error;toast(t('plu.err')+j.error);return;}
  $('pluState').textContent=t('con.status',{s:j.status});
  $('pluOut').textContent='HTTP '+j.status+' · '+cmd+'\n\n'+((j.body&&j.body.length)?j.body:t('plu.empty'));
  pushHist('_plu"'+cmd+'"',j.status,j.body||'');
  toast(t('con.ok')+' · HTTP '+j.status);
 }catch(e){$('pluState').textContent='';$('pluOut').textContent=t('plu.err')+e.message;toast(t('plu.err')+e.message);}
}

async function poll(){
 try{
  const r=await api('/api/state',{cache:'no-store'});
  if(!r.ok)throw new Error('state '+r.status);
  S=await r.json();
  if(!S.version)throw new Error('bad state');
  render();
 }catch(e){
  $('dDot').className='dot off';$('dTxt').textContent=t('offline');
 }
 if(!$('authGate').hidden)return;
 if(!paused)setTimeout(poll,Number($('selRate').value)||1000);
}

function bind(){
 document.querySelectorAll('nav.tabs button').forEach(b=>b.addEventListener('click',()=>{
  tab=b.dataset.tab;document.querySelectorAll('nav.tabs button').forEach(x=>x.classList.toggle('active',x===b));render();
 }));
 $('bPause').addEventListener('click',()=>{paused=!paused;$('bPause').textContent=paused?t('btn.resume'):t('btn.pause');$('bPause').classList.toggle('on',paused);if(!paused)poll();});
 $('bTheme').addEventListener('click',()=>{const h=document.documentElement;const n=h.dataset.theme==='light'?'dark':'light';h.dataset.theme=n;localStorage.setItem('dv-theme',n);if(S)renderOverview();});
 $('bLang').addEventListener('click',()=>{lang=lang==='zh'?'en':'zh';localStorage.setItem('dv-lang',lang);applyI18n();});
 $('authGo').addEventListener('click',unlock);
 $('authToken').addEventListener('keydown',e=>{if(e.key==='Enter')unlock();});
 $('tokenPill').addEventListener('click',()=>{$('authToken').value='';showAuth('');});
 $('bOpen').addEventListener('click',()=>{if(S?.host_url)window.open(S.host_url,'_blank');});
 $('fText').addEventListener('input',e=>{F.text=e.target.value;renderRequests();});
 $('fMethod').addEventListener('change',e=>{F.method=e.target.value;renderRequests();});
 $('fClass').addEventListener('change',e=>{F.cls=e.target.value;renderRequests();});
 $('fMin').addEventListener('input',e=>{F.min=e.target.value;renderRequests();});
 $('fErr').addEventListener('click',()=>{onlyErr=!onlyErr;$('fErr').classList.toggle('on',onlyErr);renderRequests();});
 $('fMatched').addEventListener('click',()=>{onlyMatched=!onlyMatched;$('fMatched').classList.toggle('on',onlyMatched);renderRequests();});
 $('fRoute').addEventListener('input',renderRoutes);
 document.querySelectorAll('th[data-sort]').forEach(th=>th.addEventListener('click',()=>{
  const k=th.dataset.sort;if(sortKey===k)sortDir=-sortDir;else{sortKey=k;sortDir=k==='seq'||k==='time'?-1:1;}renderRequests();}));
 $('tbReq').addEventListener('click',e=>{const tr=e.target.closest('tr');if(tr)openDetail(tr.dataset.id);});
 $('tbRoute').addEventListener('click',e=>{const tr=e.target.closest('tr');if(!tr)return;
  $('fText').value=tr.dataset.route;F.text=tr.dataset.route;tab='requests';
  document.querySelectorAll('nav.tabs button').forEach(x=>x.classList.toggle('active',x.dataset.tab==='requests'));render();});
 $('evChips').addEventListener('click',e=>{const c=e.target.closest('.chip');if(!c)return;evKind=c.dataset.k;renderEvents();});
 $('bClose').addEventListener('click',()=>$('drawer').classList.remove('open'));
 document.querySelectorAll('#dTabs button').forEach(b=>b.addEventListener('click',()=>{detailTab=b.dataset.dt;renderDetail();}));
 $('bCopyJson').addEventListener('click',async()=>{if(!detail)return;toast(await copyText(JSON.stringify(detail,null,2))?t('toast.copied'):t('toast.copyFail'));});
 $('bCopyCurl').addEventListener('click',async()=>{if(!detail)return;toast(await copyText(detail.curl||'')?t('toast.copied'):t('toast.copyFail'));});
 $('bCsv').addEventListener('click',()=>{
  const list=filtered();const head=['seq','time','method','path','status','ms','bytes','route','ip','ver','matched'];
  const q=v=>'"'+String(v??'').replace(/"/g,'""')+'"';
  const csv=[head.join(',')].concat(list.map(r=>head.map(k=>q(k==='matched'?(r.matched?1:0):r[k])).join(','))).join('\n');
  const a=document.createElement('a');a.href=URL.createObjectURL(new Blob(['\ufeff'+csv],{type:'text/csv'}));
  a.download='loyal-requests-'+Date.now()+'.csv';a.click();URL.revokeObjectURL(a.href);toast(t('toast.csv',{n:list.length}));});
 $('bJson').addEventListener('click',()=>{window.open('/api/export?token='+encodeURIComponent(TOKEN),'_blank');toast(t('toast.json'));});
 $('bClearReq').addEventListener('click',async()=>{if(!confirm(t('toast.clearReq')))return;await api('/api/clear',{method:'POST'});detail=null;$('drawer').classList.remove('open');poll();});
 $('bClearEv').addEventListener('click',async()=>{await api('/api/clear-events',{method:'POST'});poll();});
 $('lpcQuick').addEventListener('click',e=>{const c=e.target.closest('.chip');if(!c)return;$('lpcCmd').value=c.dataset.cmd;$('lpcCmd').focus();});
 $('lpcSend').addEventListener('click',sendLpc);
 $('lpcCmd').addEventListener('keydown',e=>{if(e.key==='Enter')sendLpc();});
 $('lpcPin').addEventListener('focus',()=>{if(!window._pinHint){window._pinHint=1;toast(t('toast.pinOnly'));}});
 $('lpcClear').addEventListener('click',()=>{$('lpcOut').textContent='-';$('lpcState').textContent='';});
 $('pluSend').addEventListener('click',()=>sendPlu());
 $('pluCmd').addEventListener('keydown',e=>{if(e.key==='Enter')sendPlu();});
 $('pluClear').addEventListener('click',()=>{$('pluOut').textContent='-';$('pluState').textContent='';});
 $('pluQuick').addEventListener('click',e=>{const c=e.target.closest('.chip');if(!c)return;$('pluCmd').value=c.dataset.pcmd;sendPlu(c.dataset.pcmd);});
 document.addEventListener('keydown',e=>{if(e.key==='Escape')$('drawer').classList.remove('open');});
 bindLatTip();
}
document.documentElement.dataset.theme=localStorage.getItem('dv-theme')||'dark';
window.addEventListener('resize',()=>{clearTimeout(window._rt);window._rt=setTimeout(()=>{if(S)renderOverview();},160);});
applyI18n();bind();
(async()=>{
 const qt=new URLSearchParams(location.search).get('token');
 if(qt){TOKEN=qt;sessionStorage.setItem('dv-token',qt);history.replaceState(null,'',location.pathname);}
 if(TOKEN&&await authCheck(TOKEN,true))poll();
 else if(!TOKEN)showAuth('');
})();
)JS";
    /* ---- state serialization ---- */
    std::string build_state_json()
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        Stats st = compute_stats_locked();

        std::string j;
        j.reserve(16384);
        j += "{\"plugin\":\"devpanel\",\"version\":" + jstr(g_info.version);
        j += ",\"abi\":" + jnum(LOYAL_PLUGIN_ABI_VERSION);
        j += ",\"endpoint_port\":" + jnum(g_port);
        j += ",\"host\":" + jstr(g_host);
        j += ",\"host_url\":" + jstr("http://" + g_host + "/");
        j += ",\"debug\":" + std::string(g_debug.load() ? "true" : "false");
        j += ",\"lpc_remote\":" + std::string(g_lpc_remote.load() ? "true" : "false");
        j += ",\"panel_bind\":" + jstr(g_bind);
        j += ",\"started\":" + jstr(g_started);
        j += ",\"service_started\":" + jstr(g_service_started);
        j += ",\"panel_started\":" + jstr(g_started);
        j += ",\"now\":" + jstr(now_text());
        j += ",\"uptime_ms\":" + jnum(st.uptime_ms);
        j += ",\"panel_uptime_ms\":" + jnum(st.panel_uptime_ms);
        j += ",\"stats\":{";
        j += "\"total\":" + jnum(st.total) + ",\"errors\":" + jnum(st.errors);
        j += ",\"avg_ms\":" + jms(st.avg_ms);
        j += ",\"p50_ms\":" + jms(st.p50_ms);
        j += ",\"p95_ms\":" + jms(st.p95_ms);
        j += ",\"max_ms\":" + jms(st.max_ms);
        j += ",\"qps\":" + jms(st.qps);
        j += ",\"bytes\":" + std::to_string(st.bytes);
        j += ",\"routes\":" + jnum((long long)st.routes);
        j += ",\"reloads\":" + jnum(st.reloads);
        j += ",\"rows\":" + jnum(st.row_count);
        j += "}";

        long long cur = now_ms();
        /* 最近 60 秒按 5 秒分桶，给面板画吞吐图 */
        j += ",\"qps_series\":[";
        for (int b = 11; b >= 0; --b)
        {
            long long hi = cur - (long long)b * 5000;
            long long lo = hi - 5000;
            long long cnt = 0;
            for (long long t : g_qps_marks)
            {
                if (t >= lo && t < hi)
                    cnt++;
            }
            if (b != 11)
                j += ",";
            j += std::to_string(cnt);
        }
        j += "]";

        /* 状态分布 */
        long long dist[6] = {0, 0, 0, 0, 0, 0};
        long long mcount[5] = {0, 0, 0, 0, 0}; /* GET POST PUT/PATCH DELETE other */
        for (const auto &r : g_rows)
        {
            int band = r.status / 100;
            if (band >= 1 && band <= 5)
                dist[band]++;
            if (r.method == "GET")
                mcount[0]++;
            else if (r.method == "POST")
                mcount[1]++;
            else if (r.method == "PUT" || r.method == "PATCH")
                mcount[2]++;
            else if (r.method == "DELETE")
                mcount[3]++;
            else
                mcount[4]++;
        }
        j += ",\"status_dist\":[";
        bool first = true;
        for (int b = 1; b <= 5; b++)
        {
            if (!dist[b])
                continue;
            if (!first)
                j += ",";
            first = false;
            j += "{\"code\":" + jnum(b * 100) + ",\"count\":" + jnum(dist[b]) + "}";
        }
        j += "],\"method_dist\":[";
        const char *mnames[5] = {"GET", "POST", "PUT", "DELETE", "OTHER"};
        bool mfirst = true;
        for (int i = 0; i < 5; i++)
        {
            if (!mcount[i])
                continue;
            if (!mfirst)
                j += ",";
            mfirst = false;
            j += "{\"method\":" + jstr(mnames[i]) + ",\"count\":" + jnum(mcount[i]) + "}";
        }
        j += "]";

        /* 路由统计：声明路由 + 观察到的路由 */
        struct Agg
        {
            long long count = 0;
            long long errors = 0;
            long long sum_us = 0;
            std::vector<double> ms;
        };
        std::vector<std::string> order;
        std::vector<std::pair<std::string, std::string>> keys;
        std::map<std::string, bool> seen;
        for (const auto &rp : g_routes)
        {
            std::string key = rp.first + " " + rp.second;
            if (seen.count(key))
                continue;
            seen[key] = true;
            keys.push_back(rp);
            order.push_back(key);
        }
        std::map<std::string, Agg> agg;
        for (const auto &r : g_rows)
        {
            std::string key = r.method + " " + (r.route.empty() ? route_of(r.path) : r.route);
            auto it = agg.find(key);
            if (it == agg.end())
            {
                agg[key] = Agg();
                if (!seen.count(key))
                {
                    seen[key] = true;
                    keys.push_back({r.method, r.route.empty() ? route_of(r.path) : r.route});
                    order.push_back(key);
                }
            }
            Agg &a = agg[key];
            a.count++;
            a.sum_us += r.dur_us;
            a.ms.push_back(r.dur_us / 1000.0);
            if (r.status >= 400)
                a.errors++;
        }
        j += ",\"routes\":[";
        bool rfirst = true;
        for (size_t i = 0; i < keys.size(); i++)
        {
            const std::string &key = order[i];
            Agg a;
            auto it = agg.find(key);
            if (it != agg.end())
                a = it->second;
            double avg = a.count ? (a.sum_us / 1000.0 / a.count) : 0;
            double p95 = 0;
            if (!a.ms.empty())
            {
                std::sort(a.ms.begin(), a.ms.end());
                p95 = a.ms[(size_t)(0.95 * (a.ms.size() - 1))];
            }
            if (!rfirst)
                j += ",";
            rfirst = false;
            j += "{\"method\":" + jstr(keys[i].first) + ",\"path\":" + jstr(keys[i].second);
            j += ",\"count\":" + jnum(a.count) + ",\"errors\":" + jnum(a.errors);
            j += ",\"avg_ms\":" + jms(avg);
            j += ",\"p95_ms\":" + jms(p95) + "}";
        }
        j += "]";

        /* 请求最多的路由（按次数） */
        std::vector<std::pair<std::string, Agg *>> ranking;
        for (auto &kv : agg)
            ranking.push_back({kv.first, &kv.second});
        std::sort(ranking.begin(), ranking.end(),
                  [](const std::pair<std::string, Agg *> &a, const std::pair<std::string, Agg *> &b) {
                      return a.second->count > b.second->count;
                  });
        j += ",\"top_routes\":[";
        size_t limit = ranking.size() < 10 ? ranking.size() : 10;
        for (size_t i = 0; i < limit; i++)
        {
            if (i)
                j += ",";
            const std::string &key = ranking[i].first;
            Agg *a = ranking[i].second;
            double avg = a->count ? (a->sum_us / 1000.0 / a->count) : 0;
            j += "{\"route\":" + jstr(key) + ",\"count\":" + jnum(a->count);
            j += ",\"avg_ms\":" + jms(avg) + "}";
        }
        j += "]";

        /* 最近请求（不含头/体，详情走 /api/request） */
        j += ",\"recent\":[";
        bool recf = true;
        for (auto it = g_rows.rbegin(); it != g_rows.rend(); ++it)
        {
            const ReqRow &r = *it;
            if (!recf)
                j += ",";
            recf = false;
            j += "{\"seq\":" + jnum(r.seq) + ",\"time\":" + jstr(r.time);
            j += ",\"method\":" + jstr(r.method) + ",\"path\":" + jstr(r.path);
            j += ",\"route\":" + jstr(r.route) + ",\"ip\":" + jstr(r.ip);
            j += ",\"ver\":" + jstr(r.ver);
            j += ",\"status\":" + jnum(r.status);
            j += ",\"ms\":" + jms(r.dur_us / 1000.0);
            j += ",\"us\":" + jnum(r.dur_us);
            j += ",\"bytes\":" + std::to_string(r.bytes);
            j += ",\"req_body_bytes\":" + std::to_string(r.req_body_bytes);
            j += ",\"req_body_trunc\":" + std::string(r.req_body_trunc ? "true" : "false");
            j += ",\"matched\":" + std::string(r.matched ? "true" : "false") + "}";
        }
        j += "]";

        j += ",\"timeline\":[";
        bool tf = true;
        for (const auto &s : g_timeline)
        {
            if (!tf)
                j += ",";
            tf = false;
            j += "{\"ms\":" + jnum((long long)(s.dur_us / 1000)) +
                 ",\"status\":" + jnum(s.status) +
                 ",\"ago\":" + jnum(cur - s.at_ms) + "}";
        }
        j += "]";

        j += ",\"events\":[";
        bool ef = true;
        for (const auto &e : g_events)
        {
            if (!ef)
                j += ",";
            ef = false;
            j += "{\"seq\":" + jnum(e.seq) + ",\"time\":" + jstr(e.time);
            j += ",\"kind\":" + jstr(e.kind) + ",\"msg\":" + jstr(e.msg) + "}";
        }
        j += "],\"last_seq\":" + jnum(g_seq) + "}";
        return j;
    }

    std::string build_request_json(const std::string &id_text)
    {
        long long id = 0;
        try
        {
            id = std::stoll(id_text);
        }
        catch (...)
        {
            return "{\"error\":\"bad id\"}";
        }
        std::lock_guard<std::mutex> lk(g_mutex);
        for (const auto &r : g_rows)
        {
            if (r.seq != id)
                continue;
            std::string j = "{";
            j += "\"seq\":" + jnum(r.seq);
            j += ",\"time\":" + jstr(r.time);
            j += ",\"method\":" + jstr(r.method);
            j += ",\"path\":" + jstr(r.path);
            j += ",\"route\":" + jstr(r.route);
            j += ",\"ip\":" + jstr(r.ip);
            j += ",\"ver\":" + jstr(r.ver);
            j += ",\"status\":" + jnum(r.status);
            j += ",\"ms\":" + jms(r.dur_us / 1000.0);
            j += ",\"us\":" + jnum(r.dur_us);
            j += ",\"bytes\":" + std::to_string(r.bytes);
            j += ",\"query\":" + jstr(r.has_query ? r.path.substr(r.path.find('?') + 1) : std::string());
            j += ",\"matched\":" + std::string(r.matched ? "true" : "false");
            j += ",\"req_headers\":" + jstr(r.req_headers);
            j += ",\"req_body\":" + jstr(r.req_body);
            j += ",\"req_body_bytes\":" + std::to_string(r.req_body_bytes);
            j += ",\"req_body_trunc\":" + std::string(r.req_body_trunc ? "true" : "false");
            j += ",\"res_headers\":" + jstr(r.res_headers);
            j += ",\"res_body\":" + jstr(r.res_body);
            j += ",\"res_body_trunc\":" + std::string(r.res_body_trunc ? "true" : "false");
            j += ",\"curl\":" + jstr(curl_for(r));
            j += "}";
            return j;
        }
        return "{\"error\":\"not found\"}";
    }

    std::string build_export_json()
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        std::string j = "{\"plugin\":\"devpanel\",\"version\":" + jstr(g_info.version);
        j += ",\"host\":" + jstr(g_host) + ",\"exported\":" + jstr(now_text());
        j += ",\"count\":" + jnum((long long)g_rows.size()) + ",\"requests\":[";
        bool first = true;
        for (const auto &r : g_rows)
        {
            if (!first)
                j += ",";
            first = false;
            j += "{\"seq\":" + jnum(r.seq) + ",\"time\":" + jstr(r.time);
            j += ",\"method\":" + jstr(r.method) + ",\"path\":" + jstr(r.path);
            j += ",\"route\":" + jstr(r.route) + ",\"ip\":" + jstr(r.ip);
            j += ",\"status\":" + jnum(r.status) + ",\"us\":" + jnum(r.dur_us);
            j += ",\"bytes\":" + std::to_string(r.bytes);
            j += ",\"matched\":" + std::string(r.matched ? "true" : "false");
            j += ",\"req_headers\":" + jstr(r.req_headers);
            j += ",\"req_body\":" + jstr(r.req_body);
            j += ",\"res_headers\":" + jstr(r.res_headers);
            j += ",\"res_body\":" + jstr(r.res_body);
            j += "}";
        }
        j += "]}";
        return j;
    }

    std::string build_page()
    {
        std::string page;
        page.reserve(65536);
        page += kHtmlHead;
        page += kHtmlBody;
        page += "<script>";
        page += kHtmlJs;
        page += "</";
        page += "script></body></html>";
        return page;
    }

    /* ---- tiny HTTP server ---- */
    void send_all(SOCKET s, const std::string &data)
    {
        size_t sent = 0;
        while (sent < data.size())
        {
            int n = send(s, data.c_str() + sent, (int)(data.size() - sent), 0);
            if (n <= 0)
                break;
            sent += (size_t)n;
        }
    }

    void send_response(SOCKET s, int code, const char *reason, const std::string &ctype,
                       const std::string &body, const std::string &extra = std::string())
    {
        char head[2048];
        std::snprintf(head, sizeof(head),
                      "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                      "Cache-Control: no-store\r\nConnection: close\r\n"
                      "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
                      "Referrer-Policy: no-referrer\r\nCross-Origin-Resource-Policy: same-origin\r\n"
                      "Content-Security-Policy: default-src 'self'; script-src 'self' 'unsafe-inline'; "
                      "style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self'; "
                      "frame-ancestors 'none'; base-uri 'none'\r\n%s\r\n",
                      code, reason, ctype.c_str(), body.size(), extra.c_str());
        send_all(s, std::string(head) + body);
    }

    std::string url_decode(const std::string &in)
    {
        std::string out;
        for (size_t i = 0; i < in.size(); i++)
        {
            if (in[i] == '%' && i + 2 < in.size())
            {
                int v = 0;
                std::sscanf(in.c_str() + i + 1, "%2x", &v);
                out += (char)v;
                i += 2;
            }
            else if (in[i] == '+')
            {
                out += ' ';
            }
            else
            {
                out += in[i];
            }
        }
        return out;
    }

    std::string query_param(const std::string &target, const char *name)
    {
        size_t q = target.find('?');
        if (q == std::string::npos)
            return std::string();
        std::string qs = target.substr(q + 1);
        std::string key = std::string(name) + "=";
        size_t pos = 0;
        while (pos < qs.size())
        {
            size_t amp = qs.find('&', pos);
            if (amp == std::string::npos)
                amp = qs.size();
            std::string kv = qs.substr(pos, amp - pos);
            if (kv.rfind(key, 0) == 0)
                return url_decode(kv.substr(key.size()));
            pos = amp + 1;
        }
        return std::string();
    }

    std::string header_value(const std::string &req, const char *name)
    {
        std::string key = std::string(name) + ":";
        std::string lower_req = req;
        std::transform(lower_req.begin(), lower_req.end(), lower_req.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        std::string lower_key = key;
        std::transform(lower_key.begin(), lower_key.end(), lower_key.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        size_t pos = 0;
        while ((pos = lower_req.find(lower_key, pos)) != std::string::npos)
        {
            if (pos != 0 && lower_req[pos - 1] != '\n')
            {
                pos++;
                continue;
            }
            size_t vstart = pos + key.size();
            size_t eol = lower_req.find("\r\n", vstart);
            if (eol == std::string::npos)
                break;
            std::string v = req.substr(vstart, eol - vstart);
            while (!v.empty() && (v.front() == ' ' || v.front() == '\t'))
                v.erase(v.begin());
            return v;
        }
        return std::string();
    }

    /* 从 {"pin":"..","cmd":".."} 里取字符串字段（足够轻量，不引第三方 JSON） */
    std::string json_string_field(const std::string &body, const char *key)
    {
        std::string pat = std::string("\"") + key + "\"";
        size_t p = body.find(pat);
        if (p == std::string::npos)
            return std::string();
        p = body.find(':', p + pat.size());
        if (p == std::string::npos)
            return std::string();
        p = body.find('"', p + 1);
        if (p == std::string::npos)
            return std::string();
        std::string out;
        for (size_t i = p + 1; i < body.size(); i++)
        {
            char c = body[i];
            if (c == '\\' && i + 1 < body.size())
            {
                char n = body[i + 1];
                if (n == 'n')
                    out += '\n';
                else if (n == 'r')
                    out += '\r';
                else if (n == 't')
                    out += '\t';
                else
                    out += n;
                i++;
                continue;
            }
            if (c == '"')
                break;
            out += c;
        }
        return out;
    }

    /*
     * 把调试命令转发给应用端口：面板是浏览器唯一能到达的地方，宿主李生 socket
     * 从本机回环发 LPC，因此浏览器侧不需要 CORS，应用也不需要对外暴露。
     * PIN 只作为一次请求的头，不落盘、不进日志。
     */
    bool relay_app(const std::string &path, const std::string &pin, const std::string &cmd, int &out_status, std::string &out_body)
    {
        std::string host = g_host;
        int app_port = 8000;
        size_t colon = host.rfind(':');
        if (colon != std::string::npos)
        {
            app_port = std::atoi(host.substr(colon + 1).c_str());
            host = host.substr(0, colon);
        }
        if (host.empty() || app_port <= 0)
            return false;

        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET)
            return false;

        DWORD timeout = 4000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons((u_short)app_port);
        if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1)
        {
            closesocket(s);
            return false;
        }
        if (connect(s, (sockaddr *)&addr, sizeof(addr)) != 0)
        {
            closesocket(s);
            return false;
        }

        std::string req = "POST " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(app_port) +
                          "\r\nX-Loyal-Cmd: " + cmd + "\r\nX-Loyal-Pin: " + pin +
                          "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        size_t sent = 0;
        while (sent < req.size())
        {
            int n = send(s, req.c_str() + sent, (int)(req.size() - sent), 0);
            if (n <= 0)
                break;
            sent += (size_t)n;
        }

        std::string resp;
        char buf[4096];
        while (resp.size() < 262144)
        {
            int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0)
                break;
            resp.append(buf, n);
        }
        closesocket(s);

        if (resp.empty())
            return false;
        size_t eol = resp.find("\r\n");
        std::string line = eol == std::string::npos ? resp : resp.substr(0, eol);
        size_t sp1 = line.find(' ');
        out_status = 0;
        if (sp1 != std::string::npos)
            out_status = std::atoi(line.c_str() + sp1 + 1);
        size_t split = resp.find("\r\n\r\n");
        out_body = split == std::string::npos ? std::string() : resp.substr(split + 4);
        return out_status > 0;
    }

    void handle_client(SOCKET client, std::string peer)
    {
        auto done = [&]()
        {
            shutdown(client, SD_SEND);
            closesocket(client);
        };
        std::string req;
        char buf[4096];
        size_t total = 0;
        while (total < 262144)
        {
            int n = recv(client, buf, sizeof(buf), 0);
            if (n <= 0)
                break;
            req.append(buf, n);
            total += (size_t)n;
            size_t he = req.find("\r\n\r\n");
            if (he != std::string::npos)
            {
                size_t want = 0;
                std::string cl = header_value(req, "Content-Length");
                if (!cl.empty())
                    want = (size_t)std::atoi(cl.c_str());
                if (req.size() >= he + 4 + want)
                    break;
            }
        }

        std::string method = "GET";
        std::string target = "/";
        size_t sp1 = req.find(' ');
        if (sp1 != std::string::npos)
        {
            method = req.substr(0, sp1);
            size_t sp2 = req.find(' ', sp1 + 1);
            if (sp2 != std::string::npos)
                target = req.substr(sp1 + 1, sp2 - sp1 - 1);
        }
        std::string path = target;
        size_t qpos = path.find('?');
        if (qpos != std::string::npos)
            path = path.substr(0, qpos);

        size_t body_pos = req.find("\r\n\r\n");
        std::string body = body_pos == std::string::npos ? std::string() : req.substr(body_pos + 4);

        /* 所有 /api/* 都要面板令牌（/api/auth 是唯一计数失败次数的入口）。
         * 连续 5 次错误按来源 IP 锁 60 秒，和宿主 LPC 的策略一致。 */
        bool is_api = path.rfind("/api/", 0) == 0;
        if (is_api && path != "/api/auth")
        {
            std::string supplied = header_value(req, "X-Loyal-Panel-Token");
            if (supplied.empty())
                supplied = query_param(target, "token");
            AuthResult ar = check_panel_token(peer, supplied, false);
            if (ar == AUTH_LOCKED)
            {
                send_response(client, 429, "Too Many Requests", "application/json; charset=utf-8",
                              "{\"error\":\"too many invalid panel tokens; locked for 60 seconds\"}",
                              "Retry-After: 60\r\n");
                done();
                return;
            }
            if (ar != AUTH_OK)
            {
                send_response(client, 401, "Unauthorized", "application/json; charset=utf-8",
                              "{\"error\":\"panel token required\"}");
                done();
                return;
            }
        }

        if (path == "/api/auth" && method == "POST")
        {
            std::string supplied = json_string_field(body, "token");
            AuthResult ar = check_panel_token(peer, supplied, true);
            if (ar == AUTH_LOCKED)
            {
                send_response(client, 429, "Too Many Requests", "application/json; charset=utf-8",
                              "{\"error\":\"too many invalid panel tokens; locked for 60 seconds\"}",
                              "Retry-After: 60\r\n");
            }
            else if (ar != AUTH_OK)
            {
                send_response(client, 401, "Unauthorized", "application/json; charset=utf-8",
                              "{\"error\":\"invalid panel token\"}");
            }
            else
            {
                std::string j = "{\"ok\":true,\"version\":" + jstr(g_info.version) +
                                ",\"panel_bind\":" + jstr(g_bind) +
                                ",\"panel_port\":" + jnum(g_port) + "}";
                send_response(client, 200, "OK", "application/json; charset=utf-8", j);
            }
        }
        else if (path == "/api/state")
        {
            send_response(client, 200, "OK", "application/json; charset=utf-8", build_state_json());
        }
        else if (path == "/api/request")
        {
            send_response(client, 200, "OK", "application/json; charset=utf-8",
                          build_request_json(query_param(target, "id")));
        }
        else if (path == "/api/export")
        {
            send_response(client, 200, "OK", "application/json; charset=utf-8", build_export_json(),
                          "Content-Disposition: attachment; filename=\"loyal-requests.json\"\r\n");
        }
        else if (path == "/api/lpc" && method == "POST")
        {
            if (!g_debug.load() || !g_lpc_remote.load())
            {
                send_response(client, 403, "Forbidden", "application/json; charset=utf-8",
                              "{\"error\":\"remote debugging is off: add loyal.debug:on and loyal.debug.onlyport:off to .loyal\"}");
            }
            else
            {
                std::string pin = json_string_field(body, "pin");
                std::string cmd = json_string_field(body, "cmd");
                if (pin.empty() || cmd.empty())
                {
                    send_response(client, 400, "Bad Request", "application/json; charset=utf-8",
                                  "{\"error\":\"pin and cmd are required\"}");
                }
                else
                {
                    int st = 0;
                    std::string text;
                    if (!relay_app("/", pin, cmd, st, text))
                    {
                        send_response(client, 502, "Bad Gateway", "application/json; charset=utf-8",
                                      "{\"error\":\"cannot reach the app port\"}");
                    }
                    else
                    {
                        std::string j = "{\"status\":" + std::to_string(st) + ",\"body\":" +
                                        jstr(text) + "}";
                        send_response(client, 200, "OK", "application/json; charset=utf-8", j);
                        std::lock_guard<std::mutex> lk(g_mutex);
                        push_event_locked("lpc", "console: " + cmd.substr(0, 120) +
                                                     " -> " + std::to_string(st));
                    }
                }
            }
        }
        else if (path == "/api/plu" && method == "POST")
        {
            if (!g_debug.load() || !g_lpc_remote.load())
            {
                send_response(client, 403, "Forbidden", "application/json; charset=utf-8",
                              "{\"error\":\"remote debugging is off: add loyal.debug:on and loyal.debug.onlyport:off to .loyal\"}");
            }
            else
            {
                std::string pin = json_string_field(body, "pin");
                std::string cmd = json_string_field(body, "cmd");
                /* 面板允许直接粘贴 _plu"..."，这里统一去掉包装 */
                std::string raw = cmd;
                size_t p0 = raw.find_first_not_of(" \t\r\n");
                if (p0 != std::string::npos && raw.compare(p0, 4, "_plu") == 0)
                {
                    size_t q1 = raw.find('"', p0);
                    size_t q2 = raw.rfind('"');
                    if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1)
                        raw = raw.substr(q1 + 1, q2 - q1 - 1);
                }
                if (pin.empty() || raw.empty())
                {
                    send_response(client, 400, "Bad Request", "application/json; charset=utf-8",
                                  "{\"error\":\"pin and cmd are required\"}");
                }
                else if (raw.find('"') != std::string::npos)
                {
                    send_response(client, 400, "Bad Request", "application/json; charset=utf-8",
                                  "{\"error\":\"command must not contain a double quote\"}");
                }
                else
                {
                    int st = 0;
                    std::string text;
                    if (!relay_app("/__loyal/plu", pin, raw, st, text))
                    {
                        send_response(client, 502, "Bad Gateway", "application/json; charset=utf-8",
                                      "{\"error\":\"cannot reach the app port\"}");
                    }
                    else
                    {
                        std::string j = "{\"status\":" + std::to_string(st) + ",\"body\":" +
                                        jstr(text) + "}";
                        send_response(client, 200, "OK", "application/json; charset=utf-8", j);
                        std::lock_guard<std::mutex> lk(g_mutex);
                        push_event_locked("plu", "plugin cmd: " + raw.substr(0, 120) +
                                                     " -> " + std::to_string(st));
                    }
                }
            }
        }
        else if (path == "/api/clear" && method == "POST")
        {
            {
                std::lock_guard<std::mutex> lk(g_mutex);
                g_rows.clear();
                g_timeline.clear();
            }
            send_response(client, 200, "OK", "application/json", "{\"ok\":true}");
        }
        else if (path == "/api/clear-events" && method == "POST")
        {
            {
                std::lock_guard<std::mutex> lk(g_mutex);
                g_events.clear();
            }
            send_response(client, 200, "OK", "application/json", "{\"ok\":true}");
        }
        else if (path == "/favicon.ico")
        {
            send_response(client, 204, "No Content", "image/x-icon", std::string());
        }
        else if (path == "/" || path == "/index.html")
        {
            send_response(client, 200, "OK", "text/html; charset=utf-8", build_page());
        }
        else
        {
            send_response(client, 404, "Not Found", "application/json; charset=utf-8",
                          "{\"error\":\"not found\"}");
        }
        done();
    }

    void serve_loop(SOCKET listen_sock, int gen)
    {
        g_loop_alive.store(true);
        while (g_running.load() && g_listen_gen.load() == gen)
        {
            sockaddr_in addr{};
            int alen = sizeof(addr);
            SOCKET c = accept(listen_sock, (sockaddr *)&addr, &alen);
            if (c == INVALID_SOCKET)
            {
                if (!g_running.load() || g_listen_gen.load() != gen)
                    break;
                Sleep(20);
                continue;
            }
            char ipbuf[64] = {0};
            inet_ntop(AF_INET, &addr.sin_addr, ipbuf, sizeof(ipbuf));
            std::thread(handle_client, c, std::string(ipbuf)).detach();
        }
        closesocket(listen_sock);
        g_loop_alive.store(false);
    }

    void kick_listener(int port)
    {
        /* 开着 accept 的线程只有收到一个连接才会返回，用它自己把自己踢醒 */
        SOCKET kick = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (kick == INVALID_SOCKET)
            return;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons((u_short)port);
        addr.sin_addr.s_addr = inet_addr("127.0.0.1");
        connect(kick, (sockaddr *)&addr, sizeof(addr));
        closesocket(kick);
    }

    bool bind_listener(const std::string &ip, int port, SOCKET &out, std::string &err)
    {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET)
        {
            err = "socket() failed";
            return false;
        }
        /* SO_REUSEADDR：跨过上一实例留下的 TIME_WAIT，让重启/重绑后能立刻再绑 */
        BOOL reuse = TRUE;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, sizeof(reuse));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons((u_short)port);
        addr.sin_addr.s_addr = inet_addr(ip.c_str());
        if (addr.sin_addr.s_addr == INADDR_NONE)
        {
            closesocket(s);
            err = "invalid bind address: " + ip;
            return false;
        }
        if (bind(s, (sockaddr *)&addr, sizeof(addr)) != 0 || listen(s, 32) != 0)
        {
            closesocket(s);
            err = "cannot bind " + ip + ":" + std::to_string(port);
            return false;
        }
        out = s;
        return true;
    }

    void start_loop(SOCKET s)
    {
        int gen = g_listen_gen.fetch_add(1) + 1;
        std::thread(serve_loop, s, gen).detach();
    }

    /*
     * 插件快捷命令 devpanel.remote:on|off / devpanel.bind:<ip> 走这里：
     * 先让旧循环退出并关掉旧 socket，再在新地址上绑同一个端口；失败就回退原地址。
     */
    bool panel_rebind(const std::string &ip, std::string &err)
    {
        std::lock_guard<std::mutex> lk(g_rebind_mutex);
        std::string old = g_bind;
        g_listen_gen.fetch_add(1); /* 旧循环看到代次变化就会退出 */
        kick_listener(g_port);
        for (int i = 0; i < 150 && g_loop_alive.load(); ++i)
            Sleep(20);

        SOCKET s = INVALID_SOCKET;
        if (!bind_listener(ip, g_port, s, err))
        {
            SOCKET r = INVALID_SOCKET;
            std::string ignored;
            if (bind_listener(old, g_port, r, ignored))
            {
                g_bind = old;
                start_loop(r);
            }
            return false;
        }
        g_bind = ip;
        start_loop(s);
        return true;
    }

    void extract_routes(const std::string &msg)
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_routes.clear();
        size_t pos = 0;
        while (pos < msg.size())
        {
            size_t eol = msg.find('\n', pos);
            if (eol == std::string::npos)
                eol = msg.size();
            std::string line = msg.substr(pos, eol - pos);
            pos = eol + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                line.pop_back();
            size_t sp = line.find(' ');
            if (sp == std::string::npos)
                continue;
            g_routes.push_back({line.substr(0, sp), line.substr(sp + 1)});
        }
        std::string txt = "route table loaded: " + std::to_string(g_routes.size()) + " entry(ies)";
        log_line(0, txt);
        push_event_locked("routes", txt);
    }

    const char *kind_name(int kind)
    {
        switch (kind)
        {
        case LOYAL_DEBUG_SERVER_START: return "server";
        case LOYAL_DEBUG_SERVER_STOP: return "server-stop";
        case LOYAL_DEBUG_ROUTES: return "routes";
        case LOYAL_DEBUG_ROUTE_RELOAD: return "reload";
        case LOYAL_DEBUG_REQUEST: return "request";
        case LOYAL_DEBUG_LPC: return "lpc";
        case LOYAL_DEBUG_PLUGIN: return "plugin";
        default: return "other";
        }
    }
} // namespace

LOYAL_PLUGIN_EXPORT const loyal_plugin_info_t *loyal_plugin_info(void)
{
    return &g_info;
}

LOYAL_PLUGIN_EXPORT int loyal_plugin_init(const loyal_host_api_t *host)
{
    LOYAL_PLUGIN_BEGIN
    g_api = host;
    g_panel_start_ms = now_ms();
    g_service_start_ms = 0;
    g_service_started.clear();
    g_started = now_text();

    const char *port_env = std::getenv("LOYAL_DEVPANEL_PORT");
    if (port_env && *port_env)
    {
        int p = std::atoi(port_env);
        if (p > 0 && p < 65536)
            g_port = p;
    }
    /* 默认只绑回环；要看远程页面时设 LOYAL_DEVPANEL_BIND=0.0.0.0（命令仍要 PIN） */
    const char *bind_env = std::getenv("LOYAL_DEVPANEL_BIND");
    if (bind_env && *bind_env)
        g_bind = bind_env;

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
    {
        log_line(2, "devpanel: WSAStartup failed");
        return 1;
    }

    /* 先用回环连接探测端口：能连上说明确实有实例在跑（重复启动要明确报错） */
    {
        SOCKET probe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (probe != INVALID_SOCKET)
        {
            sockaddr_in pa{};
            pa.sin_family = AF_INET;
            pa.sin_port = htons((u_short)g_port);
            pa.sin_addr.s_addr = inet_addr("127.0.0.1");
            bool alive = connect(probe, (sockaddr *)&pa, sizeof(pa)) == 0;
            closesocket(probe);
            if (alive)
            {
                char msg[200];
                std::snprintf(msg, sizeof(msg),
                              "devpanel: port %d already serving (another Loyal instance?) set LOYAL_DEVPANEL_PORT",
                              g_port);
                log_line(2, msg);
                WSACleanup();
                return 1;
            }
        }
    }

    SOCKET s = INVALID_SOCKET;
    std::string bind_err;
    if (!bind_listener(g_bind, g_port, s, bind_err))
    {
        std::string msg = "devpanel: " + bind_err +
                          " (port busy or address unavailable? set LOYAL_DEVPANEL_PORT)";
        log_line(2, msg);
        WSACleanup();
        return 1;
    }

    g_running.store(true);
    start_loop(s);
    rotate_panel_token();
    print_token_banner(false);

    char msg[256];
    std::snprintf(msg, sizeof(msg),
                  "devpanel ready on %s (token required; gate opens when the host reports loyal.debug:on)",
                  panel_url().c_str());
    log_line(0, msg);
    if (g_bind != "127.0.0.1")
        log_line(1, "devpanel: listening on " + g_bind + ":" + std::to_string(g_port) +
                        " - anyone who can reach this port sees raw request/response data");

    const char *open_env = std::getenv("LOYAL_DEVPANEL_OPEN");
    if (open_env && std::string(open_env) == "1")
    {
        char url[64];
        std::snprintf(url, sizeof(url), "http://127.0.0.1:%d/", g_port);
        ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL);
    }
    return 0;
    LOYAL_PLUGIN_END_RETURN(1)
}

/*
 * 插件快捷命令：_plu"devpanel.xxx" / POST /__loyal/plu / 面板“插件快捷命令”都到这里。
 * 宿主只做鉴权与分发，下面的副作用（尤其是重绑监听地址）由本插件负责。
 */
LOYAL_PLUGIN_EXPORT int loyal_plugin_on_command(const char *cmd, char *out_buf,
                                                unsigned int out_size)
{
    LOYAL_PLUGIN_BEGIN
    if (!cmd || !out_buf || out_size == 0)
        return -1;
    std::string c(cmd);

    if (c == "devpanel.ping")
    {
        std::snprintf(out_buf, out_size, "pong from devpanel 1.6.0");
        return 1;
    }
    if (c == "devpanel.status")
    {
        long long reqs = 0;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            reqs = g_total;
        }
        std::snprintf(out_buf, out_size,
                      "devpanel: debug=%s lpc_remote=%s bind=%s:%d requests=%lld",
                      g_debug.load() ? "on" : "off", g_lpc_remote.load() ? "on" : "off",
                      g_bind.c_str(), g_port, reqs);
        return 1;
    }
    if (c == "devpanel.token")
    {
        std::snprintf(out_buf, out_size, "panel token: %s (full value only in the terminal)",
                      panel_token_masked().c_str());
        return 1;
    }
    if (c == "devpanel.token:rotate")
    {
        std::string nt = rotate_panel_token();
        print_token_banner(true);
        log_line(1, "devpanel: panel token rotated -> " + token_display(nt));
        std::snprintf(out_buf, out_size,
                      "panel token rotated: %s (also printed in the terminal; unlock the panel again)",
                      token_display(nt).c_str());
        return 1;
    }
    if (c == "devpanel.remote:on")
    {
        if (!g_debug.load())
        {
            std::snprintf(out_buf, out_size,
                          "devpanel.remote:on rejected: loyal.debug:on is not enabled in .loyal");
            return -1;
        }
        std::string err;
        if (!panel_rebind("0.0.0.0", err))
        {
            std::snprintf(out_buf, out_size, "rebind failed: %s", err.c_str());
            return -1;
        }
        log_line(1, "devpanel: panel rebound to 0.0.0.0:" + std::to_string(g_port) +
                        " - raw request/response is now reachable from other hosts");
        std::snprintf(out_buf, out_size,
                      "panel listening on 0.0.0.0:%d (other hosts can connect; raw data exposed, keep the PIN secret)",
                      g_port);
        return 1;
    }
    if (c == "devpanel.remote:off")
    {
        std::string err;
        if (!panel_rebind("127.0.0.1", err))
        {
            std::snprintf(out_buf, out_size, "rebind failed: %s", err.c_str());
            return -1;
        }
        log_line(0, "devpanel: panel rebound to loopback only");
        std::snprintf(out_buf, out_size, "panel listening on 127.0.0.1:%d (loopback only)", g_port);
        return 1;
    }
    if (c.rfind("devpanel.bind:", 0) == 0)
    {
        std::string ip = c.substr(std::string("devpanel.bind:").size());
        if (ip.empty() || inet_addr(ip.c_str()) == INADDR_NONE)
        {
            std::snprintf(out_buf, out_size, "devpanel.bind: invalid IPv4 address \"%s\"", ip.c_str());
            return -1;
        }
        std::string err;
        if (!panel_rebind(ip, err))
        {
            std::snprintf(out_buf, out_size, "rebind failed: %s", err.c_str());
            return -1;
        }
        std::snprintf(out_buf, out_size, "panel listening on %s:%d", ip.c_str(), g_port);
        return 1;
    }
    return 0; /* 不认识，交给下一个插件 */
    LOYAL_PLUGIN_END_RETURN(-1)
}

LOYAL_PLUGIN_EXPORT void loyal_plugin_shutdown(void)
{
    LOYAL_PLUGIN_BEGIN
    g_running.store(false);
    g_listen_gen.fetch_add(1);
    /* 关闭监听端口：serve_loop 内的 accept 会立刻返回并退出 */
    kick_listener(g_port);
    Sleep(60);
    WSACleanup();
    log_line(0, "devpanel stopped");
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT void on_request(const loyal_request_info_t *req)
{
    LOYAL_PLUGIN_BEGIN
    if (!req || !g_debug.load())
        return;
    (void)req;
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT void on_response(const loyal_request_info_t *req,
                                     const loyal_response_info_t *res)
{
    LOYAL_PLUGIN_BEGIN
    if (!req || !res || !g_debug.load())
        return;

    ReqRow row;
    row.time = now_text();
    row.method = req->method ? req->method : "";
    row.path = req->path ? req->path : "";
    row.ip = req->client_ip ? req->client_ip : "";
    row.ver = req->http_version ? req->http_version : "";
    row.status = res->status;
    row.dur_us = res->duration_us;
    row.bytes = res->body_bytes;
    row.matched = res->matched != 0;
    row.has_query = req->has_query != 0;
    row.route = route_of(row.path);
    row.req_headers = req->headers ? req->headers : "";
    row.req_body = req->body ? req->body : "";
    row.req_body_bytes = req->body_bytes;
    row.req_body_trunc = req->body_truncated != 0;
    row.res_headers = res->headers ? res->headers : "";
    row.res_body = res->body ? res->body : "";
    row.res_body_trunc = res->body_truncated != 0;

    /* 面板内存上限：头/体各留 8 KB 前缀，超出标记截断 */
    const size_t kStore = 8192;
    if (row.req_headers.size() > kStore)
        row.req_headers.resize(kStore);
    if (row.req_body.size() > kStore)
    {
        row.req_body.resize(kStore);
        row.req_body_trunc = true;
    }
    if (row.res_headers.size() > kStore)
        row.res_headers.resize(kStore);
    if (row.res_body.size() > kStore)
    {
        row.res_body.resize(kStore);
        row.res_body_trunc = true;
    }

    {
        std::lock_guard<std::mutex> lk(g_mutex);
        row.seq = ++g_seq;
        row.at_ms = now_ms();
        g_rows.push_back(row);
        while (g_rows.size() > kRecentMax)
        {
            g_rows.pop_front();
        }
        g_total++;
        g_errors += (row.status >= 400) ? 1 : 0;
        g_bytes_total += row.bytes;
        g_qps_marks.push_back(row.at_ms);
        while (!g_qps_marks.empty() && row.at_ms - g_qps_marks.front() > 60000)
            g_qps_marks.pop_front();
        Sample s;
        s.at_ms = row.at_ms;
        s.dur_us = row.dur_us;
        s.status = row.status;
        g_timeline.push_back(s);
        while (g_timeline.size() > kTimelineMax)
            g_timeline.pop_front();
    }
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT void on_debug_event(const loyal_debug_event_t *ev)
{
    LOYAL_PLUGIN_BEGIN
    if (!ev || !ev->message)
        return;
    std::string msg = ev->message;

    if (ev->kind == LOYAL_DEBUG_SERVER_START)
    {
        bool on = msg.find("(debug on") != std::string::npos;
        bool remote = msg.find("lpc-remote on") != std::string::npos;
        g_debug.store(on);
        g_lpc_remote.store(remote);
        size_t at = msg.find("listening on ");
        if (at != std::string::npos)
        {
            std::string rest = msg.substr(at + 13);
            size_t sp = rest.find(' ');
            g_host = sp == std::string::npos ? rest : rest.substr(0, sp);
        }
        std::lock_guard<std::mutex> lk(g_mutex);
        g_service_start_ms = now_ms();
        g_service_started = now_text();
        push_event_locked("server", msg);
        log_line(0, on ? "devpanel gate: on (capturing)" : "devpanel gate: off (add loyal.debug:on)");
        return;
    }

    if (!g_debug.load())
        return;

    if (ev->kind == LOYAL_DEBUG_ROUTES)
    {
        extract_routes(msg);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (ev->kind == LOYAL_DEBUG_ROUTE_RELOAD)
            g_reloads++;
        push_event_locked(kind_name(ev->kind), msg);
    }
    LOYAL_PLUGIN_END
}











