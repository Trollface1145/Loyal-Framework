<<<<<<< HEAD
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <filesystem>
#include "loyal_types.hpp"

namespace loyal
{
    inline bool build_dll(const std::map<std::string, RouteData> &routes, std::string &out_dll_name)
    {
        std::filesystem::create_directory("Bin");

        static int build_count = 0;
        out_dll_name = "Bin\\loyal_app_v" + std::to_string(build_count++) + ".dll";

        std::string temp_cpp_path = "Bin\\loyal_temp.cpp";
        std::ofstream out(temp_cpp_path);
        if (!out.is_open())
            return false;

        out << "#define WIN32_LEAN_AND_MEAN\n";
        out << R"LOYAL(
#include <iostream>
#include <string>
#include <sstream>
#include <map>
#include <windows.h>
#include <fstream>
#include <filesystem>
#include <vector>

inline std::string loyal_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else if (c == '\'') o += "&#39;";
        else o += c;
    }
    return o;
}

inline void loyal_css(const std::string& css) {
    std::cout << "<style>" << css << "</style>\n";
}

inline void loyal_text(const std::string& t) {
    std::cout << loyal_escape(t) << "\n";
}

inline void loyal_tag(const std::string& tag, const std::string& t) {
    std::cout << "<" << tag << ">" << loyal_escape(t) << "</" << tag << ">\n";
}

inline void loyal_button(const std::string& text, const std::string& id, const std::string& url) {
    std::cout << "<button id=\"" << loyal_escape(id)
              << "\" onclick=\"window.location.href='" << loyal_escape(url)
              << "'\">" << loyal_escape(text) << "</button>\n";
}

inline void loyal_image(const std::string& src) {
    std::cout << "<img src=\"" << loyal_escape(src) << "\" />\n";
}

inline void loyal_input(const std::string& name, const std::string& ph) {
    std::cout << "<input type=\"text\" name=\"" << loyal_escape(name)
              << "\" placeholder=\"" << loyal_escape(ph) << "\" />\n";
}

struct Context {
    std::string method;
    std::string url;
    std::map<std::string, std::string> form_data;
    std::map<std::string, std::string> cookies;
    std::map<std::string, std::string> response_cookies;
    int status = 200;
    std::string redirect_url;

    void set_cookie(const std::string& k, const std::string& v) {
        response_cookies[k] = v;
    }

    void redirect(const std::string& u) {
        status = 302;
        redirect_url = u;
    }
};

thread_local Context loyal_ctx;
thread_local std::stringstream loyal_capture_stream;

std::string run_sandbox_process(const std::string& cmd, const std::string& input_file, const std::string& output_file) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hInput = CreateFileA(input_file.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hOutput = CreateFileA(output_file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    if (hInput == INVALID_HANDLE_VALUE || hOutput == INVALID_HANDLE_VALUE) {
        if (hInput != INVALID_HANDLE_VALUE) CloseHandle(hInput);
        if (hOutput != INVALID_HANDLE_VALUE) CloseHandle(hOutput);
        return "System Error: IO";
    }

    STARTUPINFOA si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hInput;
    si.hStdOutput = hOutput;
    si.hStdError = hOutput;

    PROCESS_INFORMATION pi;
    std::string mutable_cmd = cmd;

    if (CreateProcessA(NULL, &mutable_cmd[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            CloseHandle(hInput);
            CloseHandle(hOutput);
            return "Time Limit Exceeded (TLE)";
        }

        DWORD exit_code = 0;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        CloseHandle(hInput);
        CloseHandle(hOutput);

        if (exit_code != 0) return "Runtime Error (RE)";
        return "Executed";
    }

    CloseHandle(hInput);
    CloseHandle(hOutput);
    return "System Error: CreateProcess Failed";
}

std::string judge_code(const std::string& user_code, const std::string& input_data, const std::string& expected_output) {
    std::filesystem::create_directories("Bin\\Sandbox");

    std::ofstream out("Bin\\Sandbox\\sub.cpp");
    out << "#define WIN32_LEAN_AND_MEAN\n#include <iostream>\n";
    out << user_code;
    out.close();

    if (system("cl /EHsc /MT /std:c++17 /utf-8 Bin\\Sandbox\\sub.cpp /Fe:Bin\\Sandbox\\sub.exe > nul 2>&1") != 0) {
        return "Compilation Error (CE)";
    }

    std::ofstream in("Bin\\Sandbox\\input.txt");
    in << input_data;
    in.close();

    std::string res = run_sandbox_process("Bin\\Sandbox\\sub.exe", "Bin\\Sandbox\\input.txt", "Bin\\Sandbox\\output.txt");
    if (res != "Executed") return res;

    std::ifstream read_out("Bin\\Sandbox\\output.txt");
    std::string actual((std::istreambuf_iterator<char>(read_out)), std::istreambuf_iterator<char>());
    read_out.close();

    system("del Bin\\Sandbox\\sub.cpp Bin\\Sandbox\\sub.exe Bin\\Sandbox\\input.txt Bin\\Sandbox\\output.txt > nul 2>&1");

    if (actual == expected_output) return "Accepted (AC)";
    return "Wrong Answer (WA)";
}
)LOYAL";

        int index = 0;
        for (const auto &pair : routes)
        {
            std::string func_name = "loyal_route_" + std::to_string(index++);

            out << "extern \"C\" __declspec(dllexport) void " << func_name << "() {\n";
            out << "    std::streambuf* old_buf = std::cout.rdbuf(loyal_capture_stream.rdbuf());\n";

            if (pair.second.is_easter_egg)
            {
                out << "    std::cout << \"<h1 style='color:red;font-size:50px;'>Fuck!!!</h1>\";\n";
            }
            else
            {
                out << pair.second.cpp_code << "\n";
            }

            out << "    std::cout.rdbuf(old_buf);\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) const char* get_out_" << func_name << "() {\n";
            out << "    static thread_local std::string safe_result;\n";
            out << "    safe_result = loyal_capture_stream.str();\n";
            out << "    return safe_result.c_str();\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) void clear_out_" << func_name << "() {\n";
            out << "    loyal_capture_stream.str(\"\");\n";
            out << "    loyal_ctx.form_data.clear();\n";
            out << "    loyal_ctx.cookies.clear();\n";
            out << "    loyal_ctx.response_cookies.clear();\n";
            out << "    loyal_ctx.status = 200;\n";
            out << "    loyal_ctx.redirect_url.clear();\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) void set_ctx_" << func_name
                << "(const char* method, const char* url, const char* form_raw, const char* cookie_raw) {\n";
            out << "    loyal_ctx.method = method ? method : \"\";\n";
            out << "    loyal_ctx.url = url ? url : \"\";\n";
            out << "    loyal_ctx.form_data.clear();\n";
            out << "    loyal_ctx.cookies.clear();\n";
            out << "    std::string f = form_raw ? form_raw : \"\";\n";
            out << "    size_t pos = 0;\n";
            out << "    while (pos < f.size()) {\n";
            out << "        size_t rec = f.find('\\x1e', pos);\n";
            out << "        if (rec == std::string::npos) rec = f.size();\n";
            out << "        std::string item = f.substr(pos, rec - pos);\n";
            out << "        size_t sep = item.find('\\x1f');\n";
            out << "        if (sep != std::string::npos) {\n";
            out << "            loyal_ctx.form_data[item.substr(0, sep)] = item.substr(sep + 1);\n";
            out << "        }\n";
            out << "        pos = rec + 1;\n";
            out << "    }\n";
            out << "    std::string c = cookie_raw ? cookie_raw : \"\";\n";
            out << "    pos = 0;\n";
            out << "    while (pos < c.size()) {\n";
            out << "        size_t rec = c.find('\\x1e', pos);\n";
            out << "        if (rec == std::string::npos) rec = c.size();\n";
            out << "        std::string item = c.substr(pos, rec - pos);\n";
            out << "        size_t sep = item.find('\\x1f');\n";
            out << "        if (sep != std::string::npos) {\n";
            out << "            loyal_ctx.cookies[item.substr(0, sep)] = item.substr(sep + 1);\n";
            out << "        }\n";
            out << "        pos = rec + 1;\n";
            out << "    }\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) int get_status_" << func_name << "() {\n";
            out << "    return loyal_ctx.status;\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) const char* get_redirect_" << func_name << "() {\n";
            out << "    static thread_local std::string r;\n";
            out << "    r = loyal_ctx.redirect_url;\n";
            out << "    return r.c_str();\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) const char* get_cookie_" << func_name << "() {\n";
            out << "    static thread_local std::string h;\n";
            out << "    h.clear();\n";
            out << "    for (const auto& kv : loyal_ctx.response_cookies) {\n";
            out << "        h += \"Set-Cookie: \" + kv.first + \"=\" + kv.second + \"; Path=/\\r\\n\";\n";
            out << "    }\n";
            out << "    return h.c_str();\n";
            out << "}\n\n";
        }

        out.close();

        system("del Bin\\loyal_temp.obj > nul 2>&1");
        std::string cmd = "cl /LD /MT /EHsc /std:c++17 /utf-8 \"Bin\\loyal_temp.cpp\" /Fo\"Bin\\\\\" /Fe\"" + out_dll_name + "\" > Bin\\compile_error.log 2>&1";
        int ret = system(cmd.c_str());

        if (ret != 0)
        {
            std::cerr << "[Error] cl.exe failed to compile generated C++ code\n";
            system("type Bin\\compile_error.log");
            return false;
        }

        return true;
    }

    inline RouteResult execute_route(
        const std::map<std::string, RouteData> &routes,
        const std::string &method,
        const std::string &path,
        const std::map<std::string, std::string> &form_data,
        const std::map<std::string, std::string> &cookies,
        HMODULE hDll)
    {
        std::string route_key = path;
        size_t qpos = route_key.find('?');
        if (qpos != std::string::npos)
            route_key = route_key.substr(0, qpos);

        int index = 0;
        for (const auto &pair : routes)
        {
            if (pair.first == route_key)
            {
                std::string fn = "loyal_route_" + std::to_string(index);
                std::string get_out_name = "get_out_" + fn;
                std::string clear_name = "clear_out_" + fn;
                std::string set_ctx_name = "set_ctx_" + fn;
                std::string status_name = "get_status_" + fn;
                std::string redirect_name = "get_redirect_" + fn;
                std::string cookie_name = "get_cookie_" + fn;

                typedef void (*VoidFn)();
                typedef const char *(*StrFn)();
                typedef void (*SetCtxFn)(const char *, const char *, const char *, const char *);
                typedef int (*IntFn)();

                VoidFn run = (VoidFn)GetProcAddress(hDll, fn.c_str());
                StrFn get_out = (StrFn)GetProcAddress(hDll, get_out_name.c_str());
                VoidFn clear_out = (VoidFn)GetProcAddress(hDll, clear_name.c_str());
                SetCtxFn set_ctx = (SetCtxFn)GetProcAddress(hDll, set_ctx_name.c_str());
                IntFn get_status = (IntFn)GetProcAddress(hDll, status_name.c_str());
                StrFn get_redirect = (StrFn)GetProcAddress(hDll, redirect_name.c_str());
                StrFn get_cookie = (StrFn)GetProcAddress(hDll, cookie_name.c_str());

                if (run && get_out && clear_out && set_ctx && get_status && get_redirect && get_cookie)
                {
                    clear_out();

                    std::string form_str;
                    for (const auto &p : form_data)
                    {
                        form_str += p.first;
                        form_str.push_back('\x1f');
                        form_str += p.second;
                        form_str.push_back('\x1e');
                    }

                    std::string cookie_str;
                    for (const auto &p : cookies)
                    {
                        cookie_str += p.first;
                        cookie_str.push_back('\x1f');
                        cookie_str += p.second;
                        cookie_str.push_back('\x1e');
                    }

                    set_ctx(method.c_str(), path.c_str(), form_str.c_str(), cookie_str.c_str());
                    run();

                    RouteResult rr;
                    rr.body = get_out();
                    rr.status = get_status();
                    rr.redirect_url = get_redirect();
                    rr.cookie_header = get_cookie();
                    return rr;
                }

                RouteResult err;
                err.body = "500 DLL Execution Error";
                err.status = 500;
                return err;
            }
            index++;
        }

        RouteResult not_found;
        not_found.body = "404 Not Found";
        not_found.status = 404;
        return not_found;
    }
=======
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <filesystem>
#include "loyal_types.hpp"

namespace loyal
{
    inline bool build_dll(const std::map<std::string, RouteData> &routes, std::string &out_dll_name)
    {
        std::filesystem::create_directory("Bin");

        static int build_count = 0;
        out_dll_name = "Bin\\loyal_app_v" + std::to_string(build_count++) + ".dll";

        std::string temp_cpp_path = "Bin\\loyal_temp.cpp";
        std::ofstream out(temp_cpp_path);
        if (!out.is_open())
            return false;

        out << "#define WIN32_LEAN_AND_MEAN\n";
        out << R"LOYAL(
#include <iostream>
#include <string>
#include <sstream>
#include <map>
#include <windows.h>
#include <fstream>
#include <filesystem>
#include <vector>

inline std::string loyal_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else if (c == '\'') o += "&#39;";
        else o += c;
    }
    return o;
}

inline void loyal_css(const std::string& css) {
    std::cout << "<style>" << css << "</style>\n";
}

inline void loyal_text(const std::string& t) {
    std::cout << loyal_escape(t) << "\n";
}

inline void loyal_tag(const std::string& tag, const std::string& t) {
    std::cout << "<" << tag << ">" << loyal_escape(t) << "</" << tag << ">\n";
}

inline void loyal_button(const std::string& text, const std::string& id, const std::string& url) {
    std::cout << "<button id=\"" << loyal_escape(id)
              << "\" onclick=\"window.location.href='" << loyal_escape(url)
              << "'\">" << loyal_escape(text) << "</button>\n";
}

inline void loyal_image(const std::string& src) {
    std::cout << "<img src=\"" << loyal_escape(src) << "\" />\n";
}

inline void loyal_input(const std::string& name, const std::string& ph) {
    std::cout << "<input type=\"text\" name=\"" << loyal_escape(name)
              << "\" placeholder=\"" << loyal_escape(ph) << "\" />\n";
}

struct Context {
    std::string method;
    std::string url;
    std::map<std::string, std::string> form_data;
    std::map<std::string, std::string> cookies;
    std::map<std::string, std::string> response_cookies;
    int status = 200;
    std::string redirect_url;

    void set_cookie(const std::string& k, const std::string& v) {
        response_cookies[k] = v;
    }

    void redirect(const std::string& u) {
        status = 302;
        redirect_url = u;
    }
};

thread_local Context loyal_ctx;
thread_local std::stringstream loyal_capture_stream;

std::string run_sandbox_process(const std::string& cmd, const std::string& input_file, const std::string& output_file) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hInput = CreateFileA(input_file.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hOutput = CreateFileA(output_file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    if (hInput == INVALID_HANDLE_VALUE || hOutput == INVALID_HANDLE_VALUE) {
        if (hInput != INVALID_HANDLE_VALUE) CloseHandle(hInput);
        if (hOutput != INVALID_HANDLE_VALUE) CloseHandle(hOutput);
        return "System Error: IO";
    }

    STARTUPINFOA si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hInput;
    si.hStdOutput = hOutput;
    si.hStdError = hOutput;

    PROCESS_INFORMATION pi;
    std::string mutable_cmd = cmd;

    if (CreateProcessA(NULL, &mutable_cmd[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            CloseHandle(hInput);
            CloseHandle(hOutput);
            return "Time Limit Exceeded (TLE)";
        }

        DWORD exit_code = 0;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        CloseHandle(hInput);
        CloseHandle(hOutput);

        if (exit_code != 0) return "Runtime Error (RE)";
        return "Executed";
    }

    CloseHandle(hInput);
    CloseHandle(hOutput);
    return "System Error: CreateProcess Failed";
}

std::string judge_code(const std::string& user_code, const std::string& input_data, const std::string& expected_output) {
    std::filesystem::create_directories("Bin\\Sandbox");

    std::ofstream out("Bin\\Sandbox\\sub.cpp");
    out << "#define WIN32_LEAN_AND_MEAN\n#include <iostream>\n";
    out << user_code;
    out.close();

    if (system("cl /EHsc /MT /std:c++17 /utf-8 Bin\\Sandbox\\sub.cpp /Fe:Bin\\Sandbox\\sub.exe > nul 2>&1") != 0) {
        return "Compilation Error (CE)";
    }

    std::ofstream in("Bin\\Sandbox\\input.txt");
    in << input_data;
    in.close();

    std::string res = run_sandbox_process("Bin\\Sandbox\\sub.exe", "Bin\\Sandbox\\input.txt", "Bin\\Sandbox\\output.txt");
    if (res != "Executed") return res;

    std::ifstream read_out("Bin\\Sandbox\\output.txt");
    std::string actual((std::istreambuf_iterator<char>(read_out)), std::istreambuf_iterator<char>());
    read_out.close();

    system("del Bin\\Sandbox\\sub.cpp Bin\\Sandbox\\sub.exe Bin\\Sandbox\\input.txt Bin\\Sandbox\\output.txt > nul 2>&1");

    if (actual == expected_output) return "Accepted (AC)";
    return "Wrong Answer (WA)";
}
)LOYAL";

        int index = 0;
        for (const auto &pair : routes)
        {
            std::string func_name = "loyal_route_" + std::to_string(index++);

            out << "extern \"C\" __declspec(dllexport) void " << func_name << "() {\n";
            out << "    std::streambuf* old_buf = std::cout.rdbuf(loyal_capture_stream.rdbuf());\n";

            if (pair.second.is_easter_egg)
            {
                out << "    std::cout << \"<h1 style='color:red;font-size:50px;'>Fuck!!!</h1>\";\n";
            }
            else
            {
                out << pair.second.cpp_code << "\n";
            }

            out << "    std::cout.rdbuf(old_buf);\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) const char* get_out_" << func_name << "() {\n";
            out << "    static thread_local std::string safe_result;\n";
            out << "    safe_result = loyal_capture_stream.str();\n";
            out << "    return safe_result.c_str();\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) void clear_out_" << func_name << "() {\n";
            out << "    loyal_capture_stream.str(\"\");\n";
            out << "    loyal_ctx.form_data.clear();\n";
            out << "    loyal_ctx.cookies.clear();\n";
            out << "    loyal_ctx.response_cookies.clear();\n";
            out << "    loyal_ctx.status = 200;\n";
            out << "    loyal_ctx.redirect_url.clear();\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) void set_ctx_" << func_name
                << "(const char* method, const char* url, const char* form_raw, const char* cookie_raw) {\n";
            out << "    loyal_ctx.method = method ? method : \"\";\n";
            out << "    loyal_ctx.url = url ? url : \"\";\n";
            out << "    loyal_ctx.form_data.clear();\n";
            out << "    loyal_ctx.cookies.clear();\n";
            out << "    std::string f = form_raw ? form_raw : \"\";\n";
            out << "    size_t pos = 0;\n";
            out << "    while (pos < f.size()) {\n";
            out << "        size_t rec = f.find('\\x1e', pos);\n";
            out << "        if (rec == std::string::npos) rec = f.size();\n";
            out << "        std::string item = f.substr(pos, rec - pos);\n";
            out << "        size_t sep = item.find('\\x1f');\n";
            out << "        if (sep != std::string::npos) {\n";
            out << "            loyal_ctx.form_data[item.substr(0, sep)] = item.substr(sep + 1);\n";
            out << "        }\n";
            out << "        pos = rec + 1;\n";
            out << "    }\n";
            out << "    std::string c = cookie_raw ? cookie_raw : \"\";\n";
            out << "    pos = 0;\n";
            out << "    while (pos < c.size()) {\n";
            out << "        size_t rec = c.find('\\x1e', pos);\n";
            out << "        if (rec == std::string::npos) rec = c.size();\n";
            out << "        std::string item = c.substr(pos, rec - pos);\n";
            out << "        size_t sep = item.find('\\x1f');\n";
            out << "        if (sep != std::string::npos) {\n";
            out << "            loyal_ctx.cookies[item.substr(0, sep)] = item.substr(sep + 1);\n";
            out << "        }\n";
            out << "        pos = rec + 1;\n";
            out << "    }\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) int get_status_" << func_name << "() {\n";
            out << "    return loyal_ctx.status;\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) const char* get_redirect_" << func_name << "() {\n";
            out << "    static thread_local std::string r;\n";
            out << "    r = loyal_ctx.redirect_url;\n";
            out << "    return r.c_str();\n";
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) const char* get_cookie_" << func_name << "() {\n";
            out << "    static thread_local std::string h;\n";
            out << "    h.clear();\n";
            out << "    for (const auto& kv : loyal_ctx.response_cookies) {\n";
            out << "        h += \"Set-Cookie: \" + kv.first + \"=\" + kv.second + \"; Path=/\\r\\n\";\n";
            out << "    }\n";
            out << "    return h.c_str();\n";
            out << "}\n\n";
        }

        out.close();

        system("del Bin\\loyal_temp.obj > nul 2>&1");
        std::string cmd = "cl /LD /MT /EHsc /std:c++17 /utf-8 \"Bin\\loyal_temp.cpp\" /Fo\"Bin\\\\\" /Fe\"" + out_dll_name + "\" > Bin\\compile_error.log 2>&1";
        int ret = system(cmd.c_str());

        if (ret != 0)
        {
            std::cerr << "[Error] cl.exe failed to compile generated C++ code\n";
            system("type Bin\\compile_error.log");
            return false;
        }

        return true;
    }

    inline RouteResult execute_route(
        const std::map<std::string, RouteData> &routes,
        const std::string &method,
        const std::string &path,
        const std::map<std::string, std::string> &form_data,
        const std::map<std::string, std::string> &cookies,
        HMODULE hDll)
    {
        std::string route_key = path;
        size_t qpos = route_key.find('?');
        if (qpos != std::string::npos)
            route_key = route_key.substr(0, qpos);

        int index = 0;
        for (const auto &pair : routes)
        {
            if (pair.first == route_key)
            {
                std::string fn = "loyal_route_" + std::to_string(index);
                std::string get_out_name = "get_out_" + fn;
                std::string clear_name = "clear_out_" + fn;
                std::string set_ctx_name = "set_ctx_" + fn;
                std::string status_name = "get_status_" + fn;
                std::string redirect_name = "get_redirect_" + fn;
                std::string cookie_name = "get_cookie_" + fn;

                typedef void (*VoidFn)();
                typedef const char *(*StrFn)();
                typedef void (*SetCtxFn)(const char *, const char *, const char *, const char *);
                typedef int (*IntFn)();

                VoidFn run = (VoidFn)GetProcAddress(hDll, fn.c_str());
                StrFn get_out = (StrFn)GetProcAddress(hDll, get_out_name.c_str());
                VoidFn clear_out = (VoidFn)GetProcAddress(hDll, clear_name.c_str());
                SetCtxFn set_ctx = (SetCtxFn)GetProcAddress(hDll, set_ctx_name.c_str());
                IntFn get_status = (IntFn)GetProcAddress(hDll, status_name.c_str());
                StrFn get_redirect = (StrFn)GetProcAddress(hDll, redirect_name.c_str());
                StrFn get_cookie = (StrFn)GetProcAddress(hDll, cookie_name.c_str());

                if (run && get_out && clear_out && set_ctx && get_status && get_redirect && get_cookie)
                {
                    clear_out();

                    std::string form_str;
                    for (const auto &p : form_data)
                    {
                        form_str += p.first;
                        form_str.push_back('\x1f');
                        form_str += p.second;
                        form_str.push_back('\x1e');
                    }

                    std::string cookie_str;
                    for (const auto &p : cookies)
                    {
                        cookie_str += p.first;
                        cookie_str.push_back('\x1f');
                        cookie_str += p.second;
                        cookie_str.push_back('\x1e');
                    }

                    set_ctx(method.c_str(), path.c_str(), form_str.c_str(), cookie_str.c_str());
                    run();

                    RouteResult rr;
                    rr.body = get_out();
                    rr.status = get_status();
                    rr.redirect_url = get_redirect();
                    rr.cookie_header = get_cookie();
                    return rr;
                }

                RouteResult err;
                err.body = "500 DLL Execution Error";
                err.status = 500;
                return err;
            }
            index++;
        }

        RouteResult not_found;
        not_found.body = "404 Not Found";
        not_found.status = 404;
        return not_found;
    }
>>>>>>> 7a860fb (feat: Loyal 1.8.014 Alpha - code.cpp blocks, cookie, LPC debug PIN, packager, thread-safe hot reload)
}