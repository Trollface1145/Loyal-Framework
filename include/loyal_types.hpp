#pragma once
#include <string>
#include <map>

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
    };

    struct HttpRequest
    {
        std::string method;
        std::string url;
        std::map<std::string, std::string> form_data;
        std::map<std::string, std::string> cookies;
    };
}