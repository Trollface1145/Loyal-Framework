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
        out << "#include <iostream>\n#include <string>\n#include <sstream>\n#include <map>\n";
        out << "#include <windows.h>\n#include <fstream>\n#include <filesystem>\n\n";

        // 注入带 Cookie 的 Context
        out << "struct Context {\n";
        out << "    std::string method;\n";
        out << "    std::string url;\n";
        out << "    std::map<std::string, std::string> form_data;\n";
        out << "    std::map<std::string, std::string> cookies;\n";
        out << "};\n";
        out << "thread_local Context loyal_ctx;\n\n";
        out << "thread_local std::stringstream loyal_capture_stream;\n\n";

        // ==========================================
        // 注入沙箱判题函数（包含防死锁与超时强杀）
        // ==========================================
        out << "std::string run_sandbox_process(const std::string& cmd, const std::string& input_file, const std::string& output_file) {\n";
        out << "    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);\n"; // 核心：防止崩溃弹窗卡死
        out << "    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };\n";
        out << "    HANDLE hInput = CreateFileA(input_file.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);\n";
        out << "    HANDLE hOutput = CreateFileA(output_file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);\n";
        out << "    if (hInput == INVALID_HANDLE_VALUE || hOutput == INVALID_HANDLE_VALUE) return \"System Error: IO\";\n";
        out << "    STARTUPINFOA si = { sizeof(si) }; si.dwFlags = STARTF_USESTDHANDLES; si.hStdInput = hInput; si.hStdOutput = hOutput; si.hStdError = hOutput;\n";
        out << "    PROCESS_INFORMATION pi; std::string mutable_cmd = cmd;\n";
        out << "    if (CreateProcessA(NULL, &mutable_cmd[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {\n";
        out << "        if (WaitForSingleObject(pi.hProcess, 2000) == WAIT_TIMEOUT) { TerminateProcess(pi.hProcess, 1); CloseHandle(hInput); CloseHandle(hOutput); return \"Time Limit Exceeded (TLE)\"; }\n";
        out << "        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);\n";
        out << "    }\n";
        out << "    CloseHandle(hInput); CloseHandle(hOutput); return \"Executed\";\n";
        out << "}\n";

        out << "std::string judge_code(const std::string& user_code, const std::string& input_data, const std::string& expected_output) {\n";
        out << "    std::filesystem::create_directories(\"Bin\\\\Sandbox\");\n";
        out << "    std::ofstream out(\"Bin\\\\Sandbox\\\\sub.cpp\"); out << \"#define WIN32_LEAN_AND_MEAN\\n#include <iostream>\\n\" << user_code; out.close();\n";
        out << "    if (system(\"cl /EHsc /MT /std:c++17 Bin\\\\Sandbox\\\\sub.cpp /Fe:Bin\\\\Sandbox\\\\sub.exe > nul 2>&1\") != 0) return \"Compilation Error (CE)\";\n";
        out << "    std::ofstream in(\"Bin\\\\Sandbox\\\\input.txt\"); in << input_data; in.close();\n";
        out << "    std::string res = run_sandbox_process(\"Bin\\\\Sandbox\\\\sub.exe\", \"Bin\\\\Sandbox\\\\input.txt\", \"Bin\\\\Sandbox\\\\output.txt\");\n";
        out << "    if (res != \"Executed\") return res;\n";
        out << "    std::ifstream read_out(\"Bin\\\\Sandbox\\\\output.txt\"); std::string actual((std::istreambuf_iterator<char>(read_out)), std::istreambuf_iterator<char>()); read_out.close();\n";
        out << "    system(\"del Bin\\\\Sandbox\\\\sub.cpp Bin\\\\Sandbox\\\\sub.exe Bin\\\\Sandbox\\\\input.txt Bin\\\\Sandbox\\\\output.txt > nul 2>&1\");\n";
        out << "    if (actual == expected_output) return \"Accepted (AC)\"; else return \"Wrong Answer (WA)\";\n";
        out << "}\n\n";

        // ==========================================
        // 生成路由函数
        // ==========================================
        int index = 0;
        for (const auto &pair : routes)
        {
            std::string func_name = "loyal_route_" + std::to_string(index++);

            out << "extern \"C\" __declspec(dllexport) void " << func_name << "() {\n";
            out << "    std::streambuf* old_buf = std::cout.rdbuf(loyal_capture_stream.rdbuf());\n";
            if (pair.second.is_easter_egg)
            {
                out << "    std::cout << \"<h1 style='color:red; font-size:50px;'>Fuck!!!</h1>\";\n";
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
            out << "}\n\n";

            out << "extern \"C\" __declspec(dllexport) void set_ctx_" << func_name << "(const char* method, const char* url, const char* form_raw, const char* cookie_raw) {\n";
            out << "    loyal_ctx.method = method; loyal_ctx.url = url;\n";
            out << "    loyal_ctx.form_data.clear(); loyal_ctx.cookies.clear();\n";
            out << "    std::string f_str = form_raw ? form_raw : \"\"; std::stringstream ss(f_str); std::string pair;\n";
            out << "    while (std::getline(ss, pair, '&')) { size_t eq = pair.find('='); if (eq != std::string::npos) loyal_ctx.form_data[pair.substr(0, eq)] = pair.substr(eq + 1); }\n";
            out << "    std::string c_str = cookie_raw ? cookie_raw : \"\"; std::stringstream sc(c_str); std::string cp;\n";
            out << "    while (std::getline(sc, cp, ';')) { size_t eq = cp.find('='); if (eq != std::string::npos) { std::string k = cp.substr(0, eq); k.erase(0, k.find_first_not_of(\" \\t\")); loyal_ctx.cookies[k] = cp.substr(eq + 1); } }\n";
            out << "}\n\n";
        }
        out.close();

        system("del Bin\\loyal_temp.obj > nul 2>&1");
        std::string cmd = "cl /LD /MT /EHsc /std:c++17 /utf-8 \"Bin\\loyal_temp.cpp\" /Fo\"Bin\\\\\" /Fe\"" + out_dll_name + "\" > Bin\\compile_error.log 2>&1";
        int ret = system(cmd.c_str());
        if (ret != 0)
        {
            std::cerr << "[Error] cl.exe failed to compile the generated C++ code!\n";
            system("type Bin\\compile_error.log");
            return false;
        }
        return true;
    }

    inline std::string execute_route(const std::map<std::string, RouteData> &routes, const std::string &method, const std::string &path,
                                     const std::map<std::string, std::string> &form_data, const std::map<std::string, std::string> &cookies, HMODULE hDll)
    {

        // 👈 核心修复：剥离 URL 里的 Query 参数，只用来匹配路由
        std::string route_key = path;
        size_t q_pos = route_key.find('?');
        if (q_pos != std::string::npos)
        {
            route_key = route_key.substr(0, q_pos);
        }

        int index = 0;
        for (const auto &pair : routes)
        {
            // 用剥离了参数的 route_key 进行匹配
            if (pair.first == route_key)
            {
                std::string func_name = "loyal_route_" + std::to_string(index);
                std::string get_out_name = "get_out_" + func_name;
                std::string clear_out_name = "clear_out_" + func_name;
                std::string set_ctx_name = "set_ctx_" + func_name;

                typedef void (*RouteFunc)();
                typedef const char *(*OutFunc)();
                typedef void (*SetCtxFunc)(const char *, const char *, const char *, const char *);

                RouteFunc run = (RouteFunc)GetProcAddress(hDll, func_name.c_str());
                OutFunc get_out = (OutFunc)GetProcAddress(hDll, get_out_name.c_str());
                OutFunc clear_out = (OutFunc)GetProcAddress(hDll, clear_out_name.c_str());
                SetCtxFunc set_ctx = (SetCtxFunc)GetProcAddress(hDll, set_ctx_name.c_str());

                if (run && get_out && clear_out && set_ctx)
                {
                    clear_out();

                    std::string form_str = "";
                    for (const auto &p : form_data)
                        form_str += p.first + "=" + p.second + "&";
                    std::string cookie_str = "";
                    for (const auto &p : cookies)
                        cookie_str += p.first + "=" + p.second + ";";

                    // 👈 注意这里传的是完整的 path，保证业务代码能拿到 ?id=1001
                    set_ctx(method.c_str(), path.c_str(), form_str.c_str(), cookie_str.c_str());
                    run();
                    return get_out();
                }
                return "500 DLL Execution Error";
            }
            index++;
        }
        return "404 Not Found";
    }
}