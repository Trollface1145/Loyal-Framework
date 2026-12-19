<<<<<<< HEAD
﻿#pragma once
#include <fstream>
#include <string>
#include <map>
#include <sstream>
#include <regex>
#include <iostream>
#include <algorithm>
#include <cctype>
#include "loyal_types.hpp"

namespace loyal
{
    inline std::string trim_copy(const std::string &s)
    {
        size_t first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return "";
        size_t last = s.find_last_not_of(" \t\r\n");
        return s.substr(first, last - first + 1);
    }

    inline std::string strip_line_comment(const std::string &line)
    {
        bool in_double = false;
        bool in_single = false;
        bool esc = false;

        for (size_t i = 0; i < line.size(); ++i)
        {
            char c = line[i];

            if (esc)
            {
                esc = false;
                continue;
            }

            if (in_double)
            {
                if (c == '\\')
                    esc = true;
                else if (c == '"')
                    in_double = false;
                continue;
            }

            if (in_single)
            {
                if (c == '\\')
                    esc = true;
                else if (c == '\'')
                    in_single = false;
                continue;
            }

            if (c == '"')
            {
                in_double = true;
                continue;
            }
            if (c == '\'')
            {
                in_single = true;
                continue;
            }

            if (c == '/' && i + 1 < line.size() && line[i + 1] == '/')
            {
                return line.substr(0, i);
            }
        }

        return line;
    }

    inline std::string escape_cpp_string(const std::string &str)
    {
        std::string out;
        for (char c : str)
        {
            if (c == '\\')
                out += "\\\\";
            else if (c == '"')
                out += "\\\"";
            else if (c == '\n')
                out += "\\n";
            else if (c == '\r')
                out += "\\r";
            else if (c == '\t')
                out += "\\t";
            else
                out += c;
        }
        return out;
    }

    inline ParseResult parse_loyal_file(const std::string &filename)
    {
        ParseResult result;
        std::ifstream file(filename);
        if (!file.is_open())
            return result;
        result.file_found = true;

        std::string line;
        std::string current_path;
        std::string route_code;
        bool route_easter = false;
        bool in_route = false;

        bool in_cpp = false;
        int cpp_depth = 0;
        int cpp_state = 0; // 0 normal, 1 double quote, 2 single quote, 3 line comment, 4 block comment, 5 raw
        std::string raw_marker;
        int line_no = 0;

        auto scan_cpp_segment = [&](const std::string &text, std::string &chunk) -> bool
        {
            for (size_t i = 0; i < text.size();)
            {
                if (cpp_state == 3)
                {
                    chunk += text.substr(i);
                    break;
                }

                if (cpp_state == 4)
                {
                    if (i + 1 < text.size() && text[i] == '*' && text[i + 1] == '/')
                    {
                        chunk += "*/";
                        i += 2;
                        cpp_state = 0;
                    }
                    else
                    {
                        chunk += text[i++];
                    }
                    continue;
                }

                if (cpp_state == 5)
                {
                    if (text.compare(i, raw_marker.size(), raw_marker) == 0)
                    {
                        chunk += raw_marker;
                        i += raw_marker.size();
                        cpp_state = 0;
                        raw_marker.clear();
                    }
                    else
                    {
                        chunk += text[i++];
                    }
                    continue;
                }

                if (cpp_state == 1)
                {
                    char c = text[i++];
                    chunk += c;
                    if (c == '\\' && i < text.size())
                        chunk += text[i++];
                    else if (c == '"')
                        cpp_state = 0;
                    continue;
                }

                if (cpp_state == 2)
                {
                    char c = text[i++];
                    chunk += c;
                    if (c == '\\' && i < text.size())
                        chunk += text[i++];
                    else if (c == '\'')
                        cpp_state = 0;
                    continue;
                }

                char c = text[i];

                if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
                {
                    cpp_state = 3;
                    chunk += "//";
                    i += 2;
                    continue;
                }

                if (c == '/' && i + 1 < text.size() && text[i + 1] == '*')
                {
                    cpp_state = 4;
                    chunk += "/*";
                    i += 2;
                    continue;
                }

                if (c == 'R' && i + 1 < text.size() && text[i + 1] == '"')
                {
                    size_t j = i + 2;
                    std::string delim;
                    while (j < text.size() && text[j] != '(')
                    {
                        delim += text[j];
                        j++;
                    }
                    if (j < text.size() && text[j] == '(')
                    {
                        chunk += text.substr(i, j + 1 - i);
                        raw_marker = ")" + delim + "\"";
                        cpp_state = 5;
                        i = j + 1;
                        continue;
                    }
                }

                if (c == '"')
                {
                    cpp_state = 1;
                    chunk += c;
                    i++;
                    continue;
                }

                if (c == '\'')
                {
                    cpp_state = 2;
                    chunk += c;
                    i++;
                    continue;
                }

                if (c == '{')
                {
                    cpp_depth++;
                    chunk += c;
                    i++;
                    continue;
                }

                if (c == '}')
                {
                    cpp_depth--;
                    i++;
                    if (cpp_depth == 0)
                        return true;
                    chunk += c;
                    continue;
                }

                chunk += c;
                i++;
            }

            return false;
        };

        std::regex tag_re("^tag:([A-Za-z0-9_]+):\"(.*)\"$");
        std::regex text_re("^text:\"(.*)\"$");
        std::regex prop_re("([A-Za-z_.]+):\"([^\"]*)\"");

        while (std::getline(file, line))
        {
            line_no++;

            if (in_cpp)
            {
                std::string chunk;
                bool ended = scan_cpp_segment(line, chunk);
                route_code += chunk;

                if (ended)
                {
                    in_cpp = false;
                    cpp_depth = 0;
                    cpp_state = 0;
                    raw_marker.clear();
                    route_code += "\n";
                }
                else
                {
                    route_code += "\n";
                    if (cpp_state == 3)
                        cpp_state = 0;
                }
                continue;
            }

            std::string clean = trim_copy(strip_line_comment(line));
            if (clean.empty())
                continue;

            if (clean.rfind("loyal.debug:", 0) == 0)
            {
                std::string v = trim_copy(clean.substr(12));
                result.debug_mode = (v == "on" || v == "true" || v == "1");
                continue;
            }

            if (!in_route)
            {
                if (clean.rfind("servers:", 0) == 0)
                {
                    size_t num_start = clean.find_first_of("0123456789", 8);
                    if (num_start != std::string::npos)
                    {
                        size_t num_end = clean.find_first_not_of("0123456789", num_start);
                        result.server_port = std::stoi(clean.substr(num_start, num_end - num_start));
                    }
                    continue;
                }

                size_t w = clean.find("web get:\"");
                size_t skip = 9;
                if (w == std::string::npos)
                {
                    w = clean.find("web post:\"");
                    skip = 10;
                }

                if (w != std::string::npos)
                {
                    w += skip;
                    size_t e = clean.find("\"", w);
                    if (e != std::string::npos)
                    {
                        current_path = clean.substr(w, e - w);
                        route_code.clear();
                        route_easter = false;
                        in_route = true;
                    }
                }
                continue;
            }

            size_t cpp_pos = line.find("code.cpp{");
            if (cpp_pos != std::string::npos && trim_copy(line.substr(0, cpp_pos)).empty())
            {
                in_cpp = true;
                cpp_depth = 1;
                cpp_state = 0;
                raw_marker.clear();

                std::string after = line.substr(cpp_pos + 9);
                std::string chunk;
                bool ended = scan_cpp_segment(after, chunk);
                route_code += chunk;

                if (ended)
                {
                    in_cpp = false;
                    cpp_depth = 0;
                    cpp_state = 0;
                    raw_marker.clear();
                    route_code += "\n";
                }
                else
                {
                    route_code += "\n";
                    if (cpp_state == 3)
                        cpp_state = 0;
                }
                continue;
            }

            if (clean.rfind("end.get", 0) == 0)
            {
                RouteData rd;
                rd.cpp_code = route_code;
                rd.is_easter_egg = route_easter;
                result.routes[current_path] = rd;
                in_route = false;
                current_path.clear();
                route_code.clear();
                route_easter = false;
                continue;
            }

            if (clean.rfind("EasterEgg:\"", 0) == 0)
            {
                route_easter = true;
                continue;
            }

            if (clean.rfind("css:\"", 0) == 0)
            {
                size_t start = 5;
                size_t end = clean.rfind("\"");
                if (end != std::string::npos && end > start)
                {
                    std::string content = clean.substr(start, end - start);
                    route_code += "    loyal_css(\"" + escape_cpp_string(content) + "\");\n";
                }
                continue;
            }

            std::smatch m;
            if (std::regex_match(clean, m, tag_re))
            {
                std::string tag = m[1].str();
                std::string content = m[2].str();
                route_code += "    loyal_tag(\"" + escape_cpp_string(tag) + "\", \"" + escape_cpp_string(content) + "\");\n";
                continue;
            }

            if (std::regex_match(clean, m, text_re))
            {
                std::string content = m[1].str();
                route_code += "    loyal_text(\"" + escape_cpp_string(content) + "\");\n";
                continue;
            }

            if (clean.rfind("button:\"", 0) == 0)
            {
                size_t start = 8;
                size_t end = clean.find("\"", start);
                if (end != std::string::npos)
                {
                    std::string btn_text = clean.substr(start, end - start);
                    std::string btn_id;
                    std::string jump_url = "#";

                    auto begin = std::sregex_iterator(clean.begin(), clean.end(), prop_re);
                    auto finish = std::sregex_iterator();
                    for (auto it = begin; it != finish; ++it)
                    {
                        std::smatch mm = *it;
                        if (mm[1].str() == "id")
                            btn_id = mm[2].str();
                        if (mm[1].str() == "jump.web.get")
                            jump_url = mm[2].str();
                    }

                    route_code += "    loyal_button(\"" + escape_cpp_string(btn_text) + "\", \"" + escape_cpp_string(btn_id) + "\", \"" + escape_cpp_string(jump_url) + "\");\n";
                }
                continue;
            }

            if (clean.rfind("image:\"", 0) == 0)
            {
                size_t start = 7;
                size_t end = clean.rfind("\"");
                if (end != std::string::npos && end > start)
                {
                    std::string src = clean.substr(start, end - start);
                    route_code += "    loyal_image(\"" + escape_cpp_string(src) + "\");\n";
                }
                continue;
            }

            if (clean.rfind("input:\"", 0) == 0)
            {
                size_t start = 7;
                size_t end = clean.find("\"", start);
                if (end != std::string::npos)
                {
                    std::string ph = clean.substr(start, end - start);
                    std::string name = "input";

                    auto begin = std::sregex_iterator(clean.begin(), clean.end(), prop_re);
                    auto finish = std::sregex_iterator();
                    for (auto it = begin; it != finish; ++it)
                    {
                        std::smatch mm = *it;
                        if (mm[1].str() == "name")
                            name = mm[2].str();
                    }

                    route_code += "    loyal_input(\"" + escape_cpp_string(name) + "\", \"" + escape_cpp_string(ph) + "\");\n";
                }
                continue;
            }

            std::cerr << "[Parser] Ignored bare code outside code.cpp{} at line " << line_no << ": " << clean << std::endl;
        }

        if (in_cpp)
        {
            std::cerr << "[Parser] Unclosed code.cpp{} block." << std::endl;
        }

        return result;
    }
=======
﻿#pragma once
#include <fstream>
#include <string>
#include <map>
#include <sstream>
#include <regex>
#include <iostream>
#include <algorithm>
#include <cctype>
#include "loyal_types.hpp"

namespace loyal
{
    inline std::string trim_copy(const std::string &s)
    {
        size_t first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return "";
        size_t last = s.find_last_not_of(" \t\r\n");
        return s.substr(first, last - first + 1);
    }

    inline std::string strip_line_comment(const std::string &line)
    {
        bool in_double = false;
        bool in_single = false;
        bool esc = false;

        for (size_t i = 0; i < line.size(); ++i)
        {
            char c = line[i];

            if (esc)
            {
                esc = false;
                continue;
            }

            if (in_double)
            {
                if (c == '\\')
                    esc = true;
                else if (c == '"')
                    in_double = false;
                continue;
            }

            if (in_single)
            {
                if (c == '\\')
                    esc = true;
                else if (c == '\'')
                    in_single = false;
                continue;
            }

            if (c == '"')
            {
                in_double = true;
                continue;
            }
            if (c == '\'')
            {
                in_single = true;
                continue;
            }

            if (c == '/' && i + 1 < line.size() && line[i + 1] == '/')
            {
                return line.substr(0, i);
            }
        }

        return line;
    }

    inline std::string escape_cpp_string(const std::string &str)
    {
        std::string out;
        for (char c : str)
        {
            if (c == '\\')
                out += "\\\\";
            else if (c == '"')
                out += "\\\"";
            else if (c == '\n')
                out += "\\n";
            else if (c == '\r')
                out += "\\r";
            else if (c == '\t')
                out += "\\t";
            else
                out += c;
        }
        return out;
    }

    inline ParseResult parse_loyal_file(const std::string &filename)
    {
        ParseResult result;
        std::ifstream file(filename);
        if (!file.is_open())
            return result;
        result.file_found = true;

        std::string line;
        std::string current_path;
        std::string route_code;
        bool route_easter = false;
        bool in_route = false;

        bool in_cpp = false;
        int cpp_depth = 0;
        int cpp_state = 0; // 0 normal, 1 double quote, 2 single quote, 3 line comment, 4 block comment, 5 raw
        std::string raw_marker;
        int line_no = 0;

        auto scan_cpp_segment = [&](const std::string &text, std::string &chunk) -> bool
        {
            for (size_t i = 0; i < text.size();)
            {
                if (cpp_state == 3)
                {
                    chunk += text.substr(i);
                    break;
                }

                if (cpp_state == 4)
                {
                    if (i + 1 < text.size() && text[i] == '*' && text[i + 1] == '/')
                    {
                        chunk += "*/";
                        i += 2;
                        cpp_state = 0;
                    }
                    else
                    {
                        chunk += text[i++];
                    }
                    continue;
                }

                if (cpp_state == 5)
                {
                    if (text.compare(i, raw_marker.size(), raw_marker) == 0)
                    {
                        chunk += raw_marker;
                        i += raw_marker.size();
                        cpp_state = 0;
                        raw_marker.clear();
                    }
                    else
                    {
                        chunk += text[i++];
                    }
                    continue;
                }

                if (cpp_state == 1)
                {
                    char c = text[i++];
                    chunk += c;
                    if (c == '\\' && i < text.size())
                        chunk += text[i++];
                    else if (c == '"')
                        cpp_state = 0;
                    continue;
                }

                if (cpp_state == 2)
                {
                    char c = text[i++];
                    chunk += c;
                    if (c == '\\' && i < text.size())
                        chunk += text[i++];
                    else if (c == '\'')
                        cpp_state = 0;
                    continue;
                }

                char c = text[i];

                if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
                {
                    cpp_state = 3;
                    chunk += "//";
                    i += 2;
                    continue;
                }

                if (c == '/' && i + 1 < text.size() && text[i + 1] == '*')
                {
                    cpp_state = 4;
                    chunk += "/*";
                    i += 2;
                    continue;
                }

                if (c == 'R' && i + 1 < text.size() && text[i + 1] == '"')
                {
                    size_t j = i + 2;
                    std::string delim;
                    while (j < text.size() && text[j] != '(')
                    {
                        delim += text[j];
                        j++;
                    }
                    if (j < text.size() && text[j] == '(')
                    {
                        chunk += text.substr(i, j + 1 - i);
                        raw_marker = ")" + delim + "\"";
                        cpp_state = 5;
                        i = j + 1;
                        continue;
                    }
                }

                if (c == '"')
                {
                    cpp_state = 1;
                    chunk += c;
                    i++;
                    continue;
                }

                if (c == '\'')
                {
                    cpp_state = 2;
                    chunk += c;
                    i++;
                    continue;
                }

                if (c == '{')
                {
                    cpp_depth++;
                    chunk += c;
                    i++;
                    continue;
                }

                if (c == '}')
                {
                    cpp_depth--;
                    i++;
                    if (cpp_depth == 0)
                        return true;
                    chunk += c;
                    continue;
                }

                chunk += c;
                i++;
            }

            return false;
        };

        std::regex tag_re("^tag:([A-Za-z0-9_]+):\"(.*)\"$");
        std::regex text_re("^text:\"(.*)\"$");
        std::regex prop_re("([A-Za-z_.]+):\"([^\"]*)\"");

        while (std::getline(file, line))
        {
            line_no++;

            if (in_cpp)
            {
                std::string chunk;
                bool ended = scan_cpp_segment(line, chunk);
                route_code += chunk;

                if (ended)
                {
                    in_cpp = false;
                    cpp_depth = 0;
                    cpp_state = 0;
                    raw_marker.clear();
                    route_code += "\n";
                }
                else
                {
                    route_code += "\n";
                    if (cpp_state == 3)
                        cpp_state = 0;
                }
                continue;
            }

            std::string clean = trim_copy(strip_line_comment(line));
            if (clean.empty())
                continue;

            if (clean.rfind("loyal.debug:", 0) == 0)
            {
                std::string v = trim_copy(clean.substr(12));
                result.debug_mode = (v == "on" || v == "true" || v == "1");
                continue;
            }

            if (!in_route)
            {
                if (clean.rfind("servers:", 0) == 0)
                {
                    size_t num_start = clean.find_first_of("0123456789", 8);
                    if (num_start != std::string::npos)
                    {
                        size_t num_end = clean.find_first_not_of("0123456789", num_start);
                        result.server_port = std::stoi(clean.substr(num_start, num_end - num_start));
                    }
                    continue;
                }

                size_t w = clean.find("web get:\"");
                size_t skip = 9;
                if (w == std::string::npos)
                {
                    w = clean.find("web post:\"");
                    skip = 10;
                }

                if (w != std::string::npos)
                {
                    w += skip;
                    size_t e = clean.find("\"", w);
                    if (e != std::string::npos)
                    {
                        current_path = clean.substr(w, e - w);
                        route_code.clear();
                        route_easter = false;
                        in_route = true;
                    }
                }
                continue;
            }

            size_t cpp_pos = line.find("code.cpp{");
            if (cpp_pos != std::string::npos && trim_copy(line.substr(0, cpp_pos)).empty())
            {
                in_cpp = true;
                cpp_depth = 1;
                cpp_state = 0;
                raw_marker.clear();

                std::string after = line.substr(cpp_pos + 9);
                std::string chunk;
                bool ended = scan_cpp_segment(after, chunk);
                route_code += chunk;

                if (ended)
                {
                    in_cpp = false;
                    cpp_depth = 0;
                    cpp_state = 0;
                    raw_marker.clear();
                    route_code += "\n";
                }
                else
                {
                    route_code += "\n";
                    if (cpp_state == 3)
                        cpp_state = 0;
                }
                continue;
            }

            if (clean.rfind("end.get", 0) == 0)
            {
                RouteData rd;
                rd.cpp_code = route_code;
                rd.is_easter_egg = route_easter;
                result.routes[current_path] = rd;
                in_route = false;
                current_path.clear();
                route_code.clear();
                route_easter = false;
                continue;
            }

            if (clean.rfind("EasterEgg:\"", 0) == 0)
            {
                route_easter = true;
                continue;
            }

            if (clean.rfind("css:\"", 0) == 0)
            {
                size_t start = 5;
                size_t end = clean.rfind("\"");
                if (end != std::string::npos && end > start)
                {
                    std::string content = clean.substr(start, end - start);
                    route_code += "    loyal_css(\"" + escape_cpp_string(content) + "\");\n";
                }
                continue;
            }

            std::smatch m;
            if (std::regex_match(clean, m, tag_re))
            {
                std::string tag = m[1].str();
                std::string content = m[2].str();
                route_code += "    loyal_tag(\"" + escape_cpp_string(tag) + "\", \"" + escape_cpp_string(content) + "\");\n";
                continue;
            }

            if (std::regex_match(clean, m, text_re))
            {
                std::string content = m[1].str();
                route_code += "    loyal_text(\"" + escape_cpp_string(content) + "\");\n";
                continue;
            }

            if (clean.rfind("button:\"", 0) == 0)
            {
                size_t start = 8;
                size_t end = clean.find("\"", start);
                if (end != std::string::npos)
                {
                    std::string btn_text = clean.substr(start, end - start);
                    std::string btn_id;
                    std::string jump_url = "#";

                    auto begin = std::sregex_iterator(clean.begin(), clean.end(), prop_re);
                    auto finish = std::sregex_iterator();
                    for (auto it = begin; it != finish; ++it)
                    {
                        std::smatch mm = *it;
                        if (mm[1].str() == "id")
                            btn_id = mm[2].str();
                        if (mm[1].str() == "jump.web.get")
                            jump_url = mm[2].str();
                    }

                    route_code += "    loyal_button(\"" + escape_cpp_string(btn_text) + "\", \"" + escape_cpp_string(btn_id) + "\", \"" + escape_cpp_string(jump_url) + "\");\n";
                }
                continue;
            }

            if (clean.rfind("image:\"", 0) == 0)
            {
                size_t start = 7;
                size_t end = clean.rfind("\"");
                if (end != std::string::npos && end > start)
                {
                    std::string src = clean.substr(start, end - start);
                    route_code += "    loyal_image(\"" + escape_cpp_string(src) + "\");\n";
                }
                continue;
            }

            if (clean.rfind("input:\"", 0) == 0)
            {
                size_t start = 7;
                size_t end = clean.find("\"", start);
                if (end != std::string::npos)
                {
                    std::string ph = clean.substr(start, end - start);
                    std::string name = "input";

                    auto begin = std::sregex_iterator(clean.begin(), clean.end(), prop_re);
                    auto finish = std::sregex_iterator();
                    for (auto it = begin; it != finish; ++it)
                    {
                        std::smatch mm = *it;
                        if (mm[1].str() == "name")
                            name = mm[2].str();
                    }

                    route_code += "    loyal_input(\"" + escape_cpp_string(name) + "\", \"" + escape_cpp_string(ph) + "\");\n";
                }
                continue;
            }

            std::cerr << "[Parser] Ignored bare code outside code.cpp{} at line " << line_no << ": " << clean << std::endl;
        }

        if (in_cpp)
        {
            std::cerr << "[Parser] Unclosed code.cpp{} block." << std::endl;
        }

        return result;
    }
>>>>>>> 7a860fb (feat: Loyal 1.8.014 Alpha - code.cpp blocks, cookie, LPC debug PIN, packager, thread-safe hot reload)
}