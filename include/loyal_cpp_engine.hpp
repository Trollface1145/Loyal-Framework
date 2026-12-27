#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>
#include <filesystem>
#include <atomic>
#include <system_error>
#include <cstdint>
#include <initializer_list>
#include <cstdio>
#include "loyal_types.hpp"

namespace loyal
{
    inline std::string bp_cpp_escape(const std::string &s)
    {
        std::string o;
        for (unsigned char c : s)
        {
            switch (c)
            {
            case '\\': o += "\\\\"; break;
            case '"': o += "\\\""; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\x%02x", c);
                    o += buf;
                }
                else
                    o += (char)c;
            }
        }
        return o;
    }

    inline std::string bp_cpp_literal(const std::string &s)
    {
        return "\"" + bp_cpp_escape(s) + "\"";
    }

    inline bool build_dll(const ParseResult &parsed, std::string &out_dll_name)
    {
        const std::map<std::string, RouteData> &routes = parsed.routes;
        const BlueprintProgram &blueprints = parsed.blueprints;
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
#include <atomic>
#include <mutex>
#include <system_error>
#include <cstdint>
#include <initializer_list>
#include <ostream>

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

inline void loyal_button(
    const std::string& text,
    const std::string& id,
    const std::string& url,
    const std::string& type
) {
    std::cout << "<button";
    if (!id.empty()) std::cout << " id=\"" << loyal_escape(id) << "\"";
    std::cout << " type=\"" << loyal_escape(type.empty() ? "button" : type) << "\"";

    if (type != "submit" && type != "reset" && !url.empty() && url != "#") {
        std::cout << " onclick=\"window.location.href='" << loyal_escape(url) << "'\"";
    }

    std::cout << ">" << loyal_escape(text) << "</button>\n";
}

inline void loyal_image(const std::string& src) {
    std::cout << "<img src=\"" << loyal_escape(src) << "\" />\n";
}

inline void loyal_input(
    const std::string& name,
    const std::string& ph,
    const std::string& type,
    const std::string& value
) {
    std::string t = type.empty() ? "text" : type;
    std::cout << "<input type=\"" << loyal_escape(t) << "\" name=\"" << loyal_escape(name) << "\"";

    if (!ph.empty() && t != "hidden") {
        std::cout << " placeholder=\"" << loyal_escape(ph) << "\"";
    }
    if (!value.empty()) {
        std::cout << " value=\"" << loyal_escape(value) << "\"";
    }

    std::cout << " />\n";
}

inline void loyal_form_start(
    const std::string& method,
    const std::string& action,
    const std::string& id
) {
    std::cout << "<form method=\"" << loyal_escape(method) << "\" action=\"" << loyal_escape(action) << "\"";
    if (!id.empty()) std::cout << " id=\"" << loyal_escape(id) << "\"";
    std::cout << ">\n";
}

inline void loyal_form_end() {
    std::cout << "</form>\n";
}

inline void loyal_textarea(
    const std::string& name,
    const std::string& ph,
    const std::string& rows,
    const std::string& cols
) {
    std::cout << "<textarea";
    if (!name.empty()) std::cout << " name=\"" << loyal_escape(name) << "\"";
    if (!ph.empty()) std::cout << " placeholder=\"" << loyal_escape(ph) << "\"";
    if (!rows.empty()) std::cout << " rows=\"" << loyal_escape(rows) << "\"";
    if (!cols.empty()) std::cout << " cols=\"" << loyal_escape(cols) << "\"";
    std::cout << "></textarea>\n";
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

inline std::string loyal_url_decode(const std::string& src) {
    std::string dst;
    for (size_t i = 0; i < src.length(); ++i) {
        if (src[i] == '+') dst += ' ';
        else if (src[i] == '%' && i + 2 < src.length()) {
            int val = 0;
            std::istringstream is(src.substr(i + 1, 2));
            if (is >> std::hex >> val) {
                dst += (char)val;
                i += 2;
            } else {
                dst += src[i];
            }
        } else {
            dst += src[i];
        }
    }
    return dst;
}

inline std::string loyal_query(const std::string& key) {
    std::string u = loyal_ctx.url;
    size_t q = u.find('?');
    if (q == std::string::npos) return "";

    std::string qs = u.substr(q + 1);
    size_t pos = 0;
    while (pos < qs.size()) {
        size_t amp = qs.find('&', pos);
        if (amp == std::string::npos) amp = qs.size();

        std::string pair = qs.substr(pos, amp - pos);
        size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            std::string k = loyal_url_decode(pair.substr(0, eq));
            std::string v = loyal_url_decode(pair.substr(eq + 1));
            if (k == key) return v;
        }

        pos = amp + 1;
    }
    return "";
}

std::string run_sandbox_process(
    const std::string& exe_path,
    const std::string& input_file,
    const std::string& output_file
) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hInput = CreateFileA(
        input_file.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        &sa,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );
    HANDLE hOutput = CreateFileA(
        output_file.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );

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
    std::string mutable_cmd = "\"" + exe_path + "\"";

    if (CreateProcessA(
        NULL,
        &mutable_cmd[0],
        NULL,
        NULL,
        TRUE,
        CREATE_NO_WINDOW,
        NULL,
        NULL,
        &si,
        &pi
    )) {
        if (WaitForSingleObject(pi.hProcess, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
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

std::string judge_code(
    const std::string& user_code,
    const std::string& input_data,
    const std::string& expected_output
) {
    // 串行化编译/判题，避免多线程同时调用 cl.exe 和资源冲突
    static std::mutex judge_mutex;
    std::lock_guard<std::mutex> judge_lock(judge_mutex);

    static std::atomic<int> seq{ 0 };
    int id = seq.fetch_add(1);
    std::string task_dir =
        "Bin\\Sandbox\\task_" +
        std::to_string(GetCurrentThreadId()) + "_" +
        std::to_string(id);

    std::error_code ec;
    std::filesystem::create_directories(task_dir, ec);
    if (ec) {
        return "System Error: Cannot create sandbox dir";
    }

    std::string cpp_path = task_dir + "\\sub.cpp";
    std::string obj_path = task_dir + "\\sub.obj";
    std::string exe_path = task_dir + "\\sub.exe";
    std::string in_path = task_dir + "\\input.txt";
    std::string out_path = task_dir + "\\output.txt";

    {
        std::ofstream out(cpp_path);
        if (!out.is_open()) {
            std::filesystem::remove_all(task_dir, ec);
            return "System Error: Cannot write sub.cpp";
        }
        out << "#define WIN32_LEAN_AND_MEAN\n#include <iostream>\n";
        out << user_code;
        out.close();
    }

    std::string compile_cmd =
        "cl /EHsc /MT /std:c++17 /utf-8 \"" + cpp_path + "\" "
        "/Fo\"" + obj_path + "\" "
        "/Fe\"" + exe_path + "\" > nul 2>&1";

    if (system(compile_cmd.c_str()) != 0) {
        std::filesystem::remove_all(task_dir, ec);
        return "Compilation Error (CE)";
    }

    {
        std::ofstream in(in_path);
        if (!in.is_open()) {
            std::filesystem::remove_all(task_dir, ec);
            return "System Error: Cannot write input";
        }
        in << input_data;
        in.close();
    }

    std::string res = run_sandbox_process(exe_path, in_path, out_path);
    if (res != "Executed") {
        std::filesystem::remove_all(task_dir, ec);
        return res;
    }

    std::string actual;
    {
        std::ifstream read_out(out_path, std::ios::binary);
        if (read_out.is_open()) {
            actual.assign(
                (std::istreambuf_iterator<char>(read_out)),
                std::istreambuf_iterator<char>()
            );
        }
    }

    std::filesystem::remove_all(task_dir, ec);

    if (actual == expected_output) return "Accepted (AC)";
    return "Wrong Answer (WA)";
}
)LOYAL";

        /* -----------------------------------------------------------------
         * Blueprint code generation
         *
         * Everything below is ordinary C++17 emitted into the same JIT
         * translation unit as the route functions.  No VM, bytecode or
         * third-party template engine is involved.
         * ----------------------------------------------------------------- */
        if (!blueprints.classes.empty())
        {
            out << "\n/* ---- blueprint class structs ---- */\n";
            for (const auto &cls : blueprints.classes)
            {
                out << "struct " << cls.name << " {\n";
                for (const auto &f : cls.fields)
                {
                    out << "    " << f.cpp_type << " " << f.name;
                    if (f.type == "ib" || f.type == "lib" || f.type == "fb" || f.type == "db")
                        out << " = 0";
                    out << ";\n";
                }
                out << "};\n\n";
            }
        }

        std::map<std::string, int> component_index;
        std::map<std::string, int> view_index;
        std::map<std::string, int> layout_index;
        for (size_t i = 0; i < blueprints.components.size(); ++i)
            component_index[blueprints.components[i].name] = (int)i;
        for (size_t i = 0; i < blueprints.views.size(); ++i)
            view_index[blueprints.views[i].name] = (int)i;
        for (size_t i = 0; i < blueprints.layouts.size(); ++i)
            layout_index[blueprints.layouts[i].name] = (int)i;

        if (!blueprints.components.empty() || !blueprints.views.empty() ||
            !blueprints.layouts.empty())
        {
            out << "using loyal_bp_vars = std::map<std::string, std::string>;\n\n";

            auto emit_template = [&](const BlueprintTemplate &tpl)
            {
                for (const auto &n : tpl.nodes)
                {
                    switch (n.kind)
                    {
                    case BlueprintNodeKind::Text:
                        if (!n.text.empty())
                            out << "    _o << " << bp_cpp_literal(n.text) << ";\n";
                        break;
                    case BlueprintNodeKind::Var:
                        out << "    _o << loyal_escape(_v.count(" << bp_cpp_literal(n.text)
                            << ") ? _v.at(" << bp_cpp_literal(n.text)
                            << ") : std::string());\n";
                        break;
                    case BlueprintNodeKind::Raw:
                        out << "    _o << (_v.count(" << bp_cpp_literal(n.text)
                            << ") ? _v.at(" << bp_cpp_literal(n.text)
                            << ") : std::string());\n";
                        break;
                    case BlueprintNodeKind::Slot:
                        out << "    _o << _slot_content;\n";
                        break;
                    case BlueprintNodeKind::Component:
                    {
                        auto it = component_index.find(n.text);
                        if (it == component_index.end())
                            break; /* parser already reported this */
                        out << "    {\n";
                        out << "        loyal_bp_vars _cv(_v);\n";
                        for (const auto &arg : n.args)
                            out << "        _cv[" << bp_cpp_literal(arg.first) << "] = "
                                << bp_cpp_literal(arg.second) << ";\n";
                        out << "        loyal_bp_component_" << it->second << "(_o, _cv);\n";
                        out << "    }\n";
                        break;
                    }
                    }
                }
            };

            /* Component prototypes make mutual/recursive composition legal. */
            for (size_t i = 0; i < blueprints.components.size(); ++i)
                out << "inline void loyal_bp_component_" << i
                    << "(std::ostream& _o, const loyal_bp_vars& _v);\n";
            if (!blueprints.components.empty())
                out << "\n";

            for (size_t i = 0; i < blueprints.components.size(); ++i)
            {
                out << "inline void loyal_bp_component_" << i
                    << "(std::ostream& _o, const loyal_bp_vars& _v) {\n";
                emit_template(blueprints.components[i].body);
                out << "}\n\n";
            }

            for (size_t i = 0; i < blueprints.layouts.size(); ++i)
            {
                out << "inline void loyal_bp_layout_" << i
                    << "(std::ostream& _o, const loyal_bp_vars& _v, "
                    << "const std::string& _slot_content) {\n";
                emit_template(blueprints.layouts[i].body);
                out << "}\n\n";
            }

            for (size_t i = 0; i < blueprints.views.size(); ++i)
            {
                out << "inline void loyal_bp_view_" << i
                    << "(std::ostream& _o, const loyal_bp_vars& _v) {\n";
                emit_template(blueprints.views[i].body);
                out << "}\n\n";
            }

            out << "constexpr bool loyal_bp_streq(const char* _a, const char* _b) {\n";
            out << "    while (*_a && *_a == *_b) { ++_a; ++_b; }\n";
            out << "    return *_a == *_b;\n";
            out << "}\n\n";
            out << "constexpr bool loyal_view_exists(const char* _n) {\n";
            if (blueprints.views.empty())
                out << "    (void)_n; return false;\n";
            else
            {
                out << "    return ";
                for (size_t i = 0; i < blueprints.views.size(); ++i)
                {
                    if (i)
                        out << " || ";
                    out << "loyal_bp_streq(_n, "
                        << bp_cpp_literal(blueprints.views[i].name) << ")";
                }
                out << ";\n";
            }
            out << "}\n\n";

            out << "inline void loyal_render_impl(const std::string& _view, "
                   "std::initializer_list<std::pair<std::string, std::string>> _vars) {\n";
            out << "    loyal_bp_vars _v(_vars.begin(), _vars.end());\n";
            out << "    std::ostringstream _out;\n";
            out << "    bool _known = false;\n";
            for (size_t i = 0; i < blueprints.views.size(); ++i)
            {
                const auto &v = blueprints.views[i];
                out << "    if (_view == " << bp_cpp_literal(v.name) << ") {\n";
                out << "        _known = true;\n";
                out << "        std::ostringstream _body;\n";
                out << "        loyal_bp_view_" << i << "(_body, _v);\n";
                if (!v.layout.empty())
                {
                    auto it = layout_index.find(v.layout);
                    if (it != layout_index.end())
                        out << "        loyal_bp_layout_" << it->second
                            << "(_out, _v, _body.str());\n";
                    else
                        out << "        _out << _body.str();\n";
                }
                else
                    out << "        _out << _body.str();\n";
                out << "    }\n";
            }
            out << "    if (!_known) {\n";
            out << "        std::cout << \"500 Internal Server Error: unknown view\";\n";
            out << "        return;\n";
            out << "    }\n";
            out << "    std::cout << _out.str();\n";
            out << "}\n\n";
            out << "#define loyal_render(_view, ...) \\\n";
            out << "    ([&]() { \\\n";
            out << "        static_assert(loyal_view_exists(_view), \\\n";
            out << "            \"loyal_render: unknown view (declare it in an imported .loyalbp)\"); \\\n";
            out << "        loyal_render_impl(_view, __VA_ARGS__); \\\n";
            out << "    }())\n\n";
        }

        int index = 0;
        for (const auto &pair : routes)
        {
            std::string func_name = "loyal_route_" + std::to_string(index++);

            out << "extern \"C\" __declspec(dllexport) void " << func_name << "() {\n";
            out << "    std::streambuf* old_buf = std::cout.rdbuf(loyal_capture_stream.rdbuf());\n";
            out << "    try {\n";

            if (pair.second.is_easter_egg)
            {
                out << "        std::cout << \"<h1 style='color:red;font-size:50px;'>Fuck!!!</h1>\";\n";
            }
            else
            {
                out << pair.second.cpp_code << "\n";
            }

            out << "    } catch (const std::exception& e) {\n";
            out << "        std::cout << \"500 Internal Server Error: \" << loyal_escape(e.what());\n";
            out << "    } catch (...) {\n";
            out << "        std::cout << \"500 Internal Server Error\";\n";
            out << "    }\n";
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
        std::string cmd =
            "cl /LD /MT /EHsc /std:c++17 /utf-8 \"Bin\\loyal_temp.cpp\" "
            "/Fo\"Bin\\\\\" /Fe\"" +
            out_dll_name + "\" > Bin\\compile_error.log 2>&1";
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
                    rr.matched = true;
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
}