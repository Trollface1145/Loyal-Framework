// Loyal 插件示例：最小 debugger
// 控制台面板：显示路由表、最近的请求（脱敏：方法/路径/状态/耗时）与热重载事件。
//
// 编译（VS 2022 开发环境命令行，仓库根目录执行）：
//   cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT Plugin\debugger\debugger.cpp ^
//      /Fo:Plugin\build\ /Fe:Plugin\debugger.dll
// 或者直接运行 Plugin\build_plugins.bat。
//
// 注意：Debugger PIN、LPC 凭据、Cookie 原文永远不会到达这里，面板也不会打印它们。

#include <windows.h>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "../../include/loyal/plugin_api.hpp"

namespace
{
    const loyal_plugin_info_t g_info = {
        LOYAL_PLUGIN_ABI_VERSION,
        "debugger",
        "1.0.0",
        LOYAL_PLUGIN_TYPE_DEBUGGER};

    struct Recent
    {
        std::string method;
        std::string path;
        int status = 0;
        double ms = 0.0;
    };

    std::mutex g_mu;                     // on_request/on_response 并发，面板需要串行化
    std::deque<Recent> g_recent;         // 最近请求队列（最多 kRecentMax 条）
    std::vector<std::string> g_routes;   // 当前路由表
    unsigned long long g_seen = 0;       // 累计请求数

    const size_t kRecentMax = 8;
    const unsigned long long kPanelEvery = 5; // 每 5 个请求重绘一次完整面板

    thread_local unsigned long long tl_start_ms = 0;
    thread_local std::string tl_method;
    thread_local std::string tl_path;

    void emit(const std::string &text)
    {
        std::fputs(text.c_str(), stdout);
        std::fflush(stdout);
    }

    std::string join_routes()
    {
        std::string out;
        for (size_t i = 0; i < g_routes.size(); ++i)
        {
            if (i)
                out += "  |  ";
            out += g_routes[i];
        }
        if (out.empty())
            out = "(empty)";
        return out;
    }

    void print_panel()
    {
        std::string s;
        s += "+-- Loyal debugger ------------------------------------------------\n";
        s += "| routes (" + std::to_string(g_routes.size()) + "): " + join_routes() + "\n";
        s += "| recent requests:\n";
        if (g_recent.empty())
        {
            s += "|   (none yet)\n";
        }
        else
        {
            for (const auto &r : g_recent)
            {
                char line[256];
                std::snprintf(line, sizeof(line), "|   %-4s %-30s %3d %7.2fms\n",
                              r.method.c_str(), r.path.c_str(), r.status, r.ms);
                s += line;
            }
        }
        s += "+----------------------------------------------------------------\n";
        emit(s);
    }

    void split_routes(const std::string &msg)
    {
        g_routes.clear();
        size_t pos = 0;
        while (pos <= msg.size())
        {
            size_t nl = msg.find('\n', pos);
            if (nl == std::string::npos)
                nl = msg.size();
            std::string line = msg.substr(pos, nl - pos);
            if (!line.empty())
                g_routes.push_back(line);
            if (nl >= msg.size())
                break;
            pos = nl + 1;
        }
    }
}

LOYAL_PLUGIN_EXPORT const loyal_plugin_info_t *loyal_plugin_info(void)
{
    return &g_info;
}

LOYAL_PLUGIN_EXPORT int loyal_plugin_init(const loyal_host_api_t *host)
{
    LOYAL_PLUGIN_BEGIN
        if (host && host->log)
            host->log(0, "debugger ready: route table + recent requests panel");
        return 0;
    LOYAL_PLUGIN_END_RETURN(1)
}

LOYAL_PLUGIN_EXPORT void on_request(const loyal_request_info_t *req)
{
    LOYAL_PLUGIN_BEGIN
        if (!req)
            return;
        tl_start_ms = GetTickCount64();
        tl_method = req->method ? req->method : "?";
        tl_path = req->path ? req->path : "/";
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT void on_response(const loyal_request_info_t *req,
                                     const loyal_response_info_t *res)
{
    LOYAL_PLUGIN_BEGIN
        if (!req || !res)
            return;

        std::lock_guard<std::mutex> lock(g_mu);

        Recent r;
        r.method = req->method ? req->method : "?";
        r.path = req->path ? req->path : "/";
        r.status = res->status;
        r.ms = (double)res->duration_us / 1000.0;
        g_recent.push_back(r);
        while (g_recent.size() > kRecentMax)
            g_recent.pop_front();

        g_seen++;

        if (g_seen % kPanelEvery == 0)
        {
            print_panel();
        }
        else
        {
            char line[256];
            std::snprintf(line, sizeof(line), "[debugger] %s %s -> %d %.2fms\n",
                          r.method.c_str(), r.path.c_str(), r.status, r.ms);
            emit(line);
        }
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT void on_debug_event(const loyal_debug_event_t *ev)
{
    LOYAL_PLUGIN_BEGIN
        if (!ev)
            return;

        std::lock_guard<std::mutex> lock(g_mu);
        const std::string msg = ev->message ? ev->message : "";

        switch (ev->kind)
        {
        case LOYAL_DEBUG_SERVER_START:
            emit("[debugger] server start: " + msg + "\n");
            break;

        case LOYAL_DEBUG_SERVER_STOP:
            emit("[debugger] server stop (uptime " + std::to_string(ev->uptime_ms) + "ms)\n");
            print_panel();
            break;

        case LOYAL_DEBUG_ROUTES:
        {
            split_routes(msg);
            emit("[debugger] route table updated: " + std::to_string(g_routes.size()) +
                 " route(s)\n");
            print_panel();
            break;
        }

        case LOYAL_DEBUG_ROUTE_RELOAD:
            emit("[debugger] hot reload: " + msg + "\n");
            break;

        case LOYAL_DEBUG_LPC:
            emit("[debugger] " + msg + "\n"); // 已脱敏：只有状态码
            break;

        default:
            emit("[debugger] event " + std::to_string(ev->kind) + ": " + msg + "\n");
            break;
        }
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT int loyal_plugin_on_command(const char *cmd, char *out_buf,
                                                unsigned int out_size)
{
    LOYAL_PLUGIN_BEGIN
        if (!cmd || !out_buf || out_size == 0)
            return -1;

        if (std::string(cmd) == "debugger.ping")
        {
            std::snprintf(out_buf, out_size, "pong from debugger 1.0.0");
            return 1;
        }
        if (std::string(cmd) == "debugger.routes")
        {
            std::lock_guard<std::mutex> lock(g_mu);
            std::snprintf(out_buf, out_size, "%s", join_routes().c_str());
            return 1;
        }
        return 0;
    LOYAL_PLUGIN_END_RETURN(-1)
}

LOYAL_PLUGIN_EXPORT void loyal_plugin_shutdown(void)
{
    LOYAL_PLUGIN_BEGIN
        std::lock_guard<std::mutex> lock(g_mu);
        emit("[debugger] shutdown, " + std::to_string(g_seen) + " request(s) observed\n");
    LOYAL_PLUGIN_END
}
