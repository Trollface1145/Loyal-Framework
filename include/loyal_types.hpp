<<<<<<< HEAD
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
=======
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
>>>>>>> 7a860fb (feat: Loyal 1.8.014 Alpha - code.cpp blocks, cookie, LPC debug PIN, packager, thread-safe hot reload)
}