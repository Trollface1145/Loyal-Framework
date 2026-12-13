#pragma once
#include <fstream>
#include <string>
#include <map>
#include <sstream>
#include <regex>
#include "loyal_types.hpp"

namespace loyal
{
    // 👈 核心新增：C++ 字符串防爆转义（防止路径里的 \ 和 " 破坏代码）
    inline std::string escape_cpp_string(const std::string &str)
    {
        std::string result;
        for (char c : str)
        {
            if (c == '\\')
                result += "\\\\";
            else if (c == '"')
                result += "\\\"";
            else
                result += c;
        }
        return result;
    }

    inline ParseResult parse_loyal_file(const std::string &filename)
    {
        ParseResult result;
        std::ifstream file(filename);
        if (!file.is_open())
            return result;
        result.file_found = true;

        std::string line;
        std::string current_path = "";
        bool in_code_block = false;
        std::string current_code = "";

        // 预编译正则，匹配 key:"value" 格式
        std::regex prop_regex("([a-zA-Z_]+):\"([^\"]*)\"");

        while (std::getline(file, line))
        {
            size_t comment_pos = line.find("//");
            std::string clean_line = line;
            if (comment_pos != std::string::npos)
            {
                clean_line = line.substr(0, comment_pos);
                size_t first_non_space = clean_line.find_first_not_of(" \t");
                if (first_non_space == std::string::npos)
                    continue;
            }

            size_t sStart = clean_line.find("servers:");
            if (sStart != std::string::npos)
            {
                size_t numStart = clean_line.find_first_of("0123456789", sStart + 8);
                if (numStart != std::string::npos)
                {
                    size_t numEnd = clean_line.find_first_not_of("0123456789", numStart);
                    result.server_port = std::stoi(clean_line.substr(numStart, numEnd - numStart));
                }
                continue;
            }

            size_t wStart = clean_line.find("web get:\"");
            size_t skip_len = 9;
            if (wStart == std::string::npos)
            {
                wStart = clean_line.find("web post:\"");
                skip_len = 10;
            }

            if (wStart != std::string::npos)
            {
                wStart += skip_len;
                size_t wEnd = clean_line.find("\"", wStart);
                current_path = clean_line.substr(wStart, wEnd - wStart);
                in_code_block = true;
                current_code = "";
                continue;
            }

            if (clean_line.find("end.get") != std::string::npos && in_code_block)
            {
                result.routes[current_path].cpp_code = current_code;
                in_code_block = false;
                continue;
            }

            if (in_code_block && clean_line.find("EasterEgg:\"") != std::string::npos)
            {
                result.routes[current_path].is_easter_egg = true;
                continue;
            }

            if (in_code_block)
            {
                // ---- 解析 CSS ----
                if (clean_line.find("css:\"") != std::string::npos)
                {
                    std::smatch match;
                    if (std::regex_search(clean_line, match, prop_regex))
                    {
                        std::string css = escape_cpp_string(match[2].str());
                        current_code += "    std::cout << \"<style>" + css + "</style>\\n\";\n";
                    }
                    continue;
                }

                // ---- 解析 Button ----
                if (clean_line.find("button:\"") != std::string::npos)
                {
                    std::smatch match;
                    if (std::regex_search(clean_line, match, prop_regex))
                    {
                        std::string btnText = escape_cpp_string(match[2].str());
                        std::string btnId = "";
                        std::string jumpUrl = "#";

                        auto words_begin = std::sregex_iterator(clean_line.begin(), clean_line.end(), prop_regex);
                        auto words_end = std::sregex_iterator();
                        for (std::sregex_iterator i = words_begin; i != words_end; ++i)
                        {
                            std::smatch m = *i;
                            if (m[1].str() == "id")
                                btnId = escape_cpp_string(m[2].str());
                            if (m[1].str() == "jump.web.get")
                                jumpUrl = escape_cpp_string(m[2].str());
                        }

                        current_code += "    std::cout << \"<button id='" + btnId + "' onclick=\\\"window.location.href='" + jumpUrl + "'\\\">" + btnText + "</button>\\n\";\n";
                    }
                    continue;
                }

                // ---- 解析 Image (核心修复) ----
                if (clean_line.find("image:\"") != std::string::npos)
                {
                    std::smatch match;
                    if (std::regex_search(clean_line, match, prop_regex))
                    {
                        std::string imgSrc = escape_cpp_string(match[2].str());
                        // 加上 width 和 height 属性，并且用双引号包裹 src
                        current_code += "    std::cout << \"<img src=\\\"" + imgSrc + "\\\" />\\n\";\n";
                    }
                    continue;
                }

                // ---- 解析 Input ----
                if (clean_line.find("input:\"") != std::string::npos)
                {
                    std::smatch match;
                    if (std::regex_search(clean_line, match, prop_regex))
                    {
                        std::string placeholder = escape_cpp_string(match[2].str());
                        std::string inName = "input";

                        auto words_begin = std::sregex_iterator(clean_line.begin(), clean_line.end(), prop_regex);
                        auto words_end = std::sregex_iterator();
                        for (std::sregex_iterator i = words_begin; i != words_end; ++i)
                        {
                            std::smatch m = *i;
                            if (m[1].str() == "name")
                                inName = escape_cpp_string(m[2].str());
                        }

                        current_code += "    std::cout << \"<input type='text' name='" + inName + "' placeholder='" + placeholder + "' />\\n\";\n";
                    }
                    continue;
                }
            }

            if (in_code_block)
            {
                current_code += line + "\n";
            }
        }
        return result;
    }
}