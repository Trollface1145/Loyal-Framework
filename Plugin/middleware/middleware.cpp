// Loyal 插件示例：最小 middleware
// 只观察，不修改：打印每个请求的方法 / URL / 最终状态码 / 耗时。
//
// 编译（VS 2022 开发环境命令行，仓库根目录执行）：
//   cl /nologo /LD /EHsc /std:c++17 /utf-8 /MT Plugin\middleware\middleware.cpp ^
//      /Fo:Plugin\build\ /Fe:Plugin\middleware.dll
// 或者直接运行 Plugin\build_plugins.bat。
//
// 产物 Plugin\middleware.dll 会被 `loyal run` 默认扫描加载。

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

#include "../../include/loyal/plugin_api.hpp"

namespace
{
    const loyal_plugin_info_t g_info = {
        LOYAL_PLUGIN_ABI_VERSION,
        "middleware",
        "1.0.0",
        LOYAL_PLUGIN_TYPE_MIDDLEWARE};

    std::mutex g_out;                       // 控制台输出串行化
    std::atomic<long long> g_requests{0};   // 统计已处理请求数
    // 钩子会被宿主线程池并发调用，所以每线程各自记录自己的请求起点
    thread_local unsigned long long tl_start_ms = 0;

    void write_line(const std::string &line)
    {
        std::lock_guard<std::mutex> lock(g_out);
        std::fputs(line.c_str(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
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
            host->log(0, "middleware ready: logging method/url/status/duration");
        return 0;
    LOYAL_PLUGIN_END_RETURN(1)
}

LOYAL_PLUGIN_EXPORT void on_request(const loyal_request_info_t *req)
{
    LOYAL_PLUGIN_BEGIN
        if (!req)
            return;
        tl_start_ms = GetTickCount64();

        std::string line = "[middleware] --> ";
        line += req->method ? req->method : "?";
        line += " ";
        line += req->path ? req->path : "/";
        if (req->has_query)
            line += " (query)"; // 查询串内容不传给插件，只标记存在
        write_line(line);
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT void on_response(const loyal_request_info_t *req,
                                     const loyal_response_info_t *res)
{
    LOYAL_PLUGIN_BEGIN
        if (!req || !res)
            return;

        unsigned long long wall_ms =
            tl_start_ms ? (GetTickCount64() - tl_start_ms) : 0;

        char buf[320];
        std::snprintf(buf, sizeof(buf),
                      "[middleware] <-- %s %s %d %.3fms %lluB (wall %llums)",
                      req->method ? req->method : "?",
                      req->path ? req->path : "/",
                      res->status,
                      (double)res->duration_us / 1000.0,
                      res->body_bytes,
                      wall_ms);
        write_line(buf);
        g_requests.fetch_add(1);
    LOYAL_PLUGIN_END
}

LOYAL_PLUGIN_EXPORT int loyal_plugin_on_command(const char *cmd, char *out_buf,
                                                unsigned int out_size)
{
    LOYAL_PLUGIN_BEGIN
        if (!cmd || !out_buf || out_size == 0)
            return -1;

        if (std::string(cmd) == "middleware.ping")
        {
            std::snprintf(out_buf, out_size, "pong from middleware 1.0.0");
            return 1;
        }
        if (std::string(cmd) == "middleware.stats")
        {
            std::snprintf(out_buf, out_size, "middleware handled %lld request(s)",
                          (long long)g_requests.load());
            return 1;
        }
        return 0; /* 不认识，交给下一个插件 */
    LOYAL_PLUGIN_END_RETURN(-1)
}

LOYAL_PLUGIN_EXPORT void loyal_plugin_shutdown(void)
{
    LOYAL_PLUGIN_BEGIN
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "[middleware] shutdown, handled %lld request(s)",
                      (long long)g_requests.load());
        write_line(buf);
    LOYAL_PLUGIN_END
}
