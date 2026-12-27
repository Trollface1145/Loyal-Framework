#pragma once
#include <string>
#include <map>
#include <atomic>

namespace loyal
{
    struct RouteData
    {
        std::string cpp_code = "";
        bool is_easter_egg = false;
    };

    struct ParseResult
    {
        std::map<std::string, RouteData> routes;
        int server_port = -1;
        bool file_found = false;
        bool debug_mode = false;
        std::string bind_addr = "127.0.0.1";
    };

    struct RouteResult
    {
        std::string body;
        int status = 200;
        std::string redirect_url;
        std::string cookie_header;
    };

    inline std::atomic<bool> g_shutdown_flag{false};
    inline std::atomic<bool> g_reboot_flag{false};
}