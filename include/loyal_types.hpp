#pragma once
#include <string>
#include <map>
#include <vector>
#include <atomic>

namespace loyal
{
    struct RouteData
    {
        std::string cpp_code = "";
        bool is_easter_egg = false;
        std::string method = ""; // "GET" / "POST"，用于插件路由表展示
    };

    struct ParseResult
    {
        std::map<std::string, RouteData> routes;
        int server_port = -1;
        bool file_found = false;
        bool debug_mode = false;
        bool lpc_remote = false; /* loyal.debug.onlyport:off -> 允许非回环来源发 LPC（仍需 PIN） */
        std::string bind_addr = "127.0.0.1";
        // include path form plugin="路径"：按声明顺序、已去重的插件 DLL 路径（可为相对 .loyal 的路径）
        std::vector<std::string> plugins;
        // 顶层 _plu"命令"：启动后按出现顺序执行的插件快捷命令（原样保留，宿主不解释语义）
        std::vector<std::string> plugin_commands;
        // 语法错误：非空时宿主拒绝构建/启动
        std::vector<std::string> errors;
    };

    struct RouteResult
    {
        std::string body;
        int status = 200;
        std::string redirect_url;
        std::string cookie_header;
        bool matched = false; /* 是否命中 .loyal 路由（供插件统计/面板区分静态与 404） */
    };

    inline std::atomic<bool> g_shutdown_flag{false};
    inline std::atomic<bool> g_reboot_flag{false};
    /* LPC 是否允许非回环来源（loyal.debug.onlyport:off），PIN 校验始终保留 */
    inline std::atomic<bool> g_lpc_remote{false};
    /* 发布/打包模式：禁用 LPC、/__loyal/plu 与调试面板采集，调试开关被强制关闭 */
    inline std::atomic<bool> g_release_mode{false};
}