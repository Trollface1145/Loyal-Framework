#pragma once
#include <string>
#include <sstream>

namespace loyal
{
    // 解析 button 语法
    inline std::string render_button(const std::string &text, const std::string &id, const std::string &jump_url)
    {
        std::stringstream ss;
        ss << "<button id=\"" << id << "\" onclick=\"window.location.href='" << jump_url << "'\">" << text << "</button>";
        return ss.str();
    }

    // 解析 form 语法
    inline std::string render_form(const std::string &action, const std::string &method, const std::string &inner_html)
    {
        std::stringstream ss;
        ss << "<form action=\"" << action << "\" method=\"" << method << "\">\n";
        ss << inner_html;
        ss << "\n</form>";
        return ss.str();
    }
}