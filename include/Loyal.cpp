#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include "loyal_parser.hpp"
#include "loyal_http.hpp"
#include "loyal/plugin_manager.hpp"

void print_usage()
{
    std::cout << "====================================\n";
    std::cout << "  Loyal Version: 1.19.0-Build 01-20261227-Beta\n";
    std::cout << "====================================\n";
    std::cout << "Usage:\n";
    std::cout << "  loyal run <app.loyal> [port:1234] [--host 0.0.0.0]\n";
    std::cout << "      [--plugin-dir <dir>] [--plugin <dll>]\n";
    std::cout << "      [--plugin-optional] [--no-plugin] [--release]\n";
    std::cout << "  loyal build <app.loyal>\n";
    std::cout << "  loyal package <app.loyal> [-o <dir>]\n";
    std::cout << "  loyal version\n";
    std::cout << "====================================\n";
}
using loyal::ParseResult;

// Ctrl+C / Ctrl+Break：第一次请求优雅退出（让插件 shutdown 有机会执行），
// 第二次恢复默认行为强制结束。
static BOOL WINAPI loyal_console_ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT)
    {
        static std::atomic<int> presses{0};
        if (presses.fetch_add(1) == 0)
        {
            std::cout << "\n[Loyal] Stopping (press Ctrl+C again to force quit)..." << std::endl;
            loyal::g_shutdown_flag = true;
            return TRUE;
        }
        return FALSE;
    }
    return FALSE;
}

int main(int argc, char *argv[])
{
    SetConsoleOutputCP(CP_UTF8);

    if (argc < 2)
    {
        print_usage();
        return 0;
    }

    std::string command = argv[1];

    if (command == "version")
    {
        std::cout << "Loyal Version: 1.19.0-Build 01-20261227-Beta" << std::endl;
        return 0;
    }

    if (command == "package")
    {
        if (argc < 3)
        {
            std::cerr << "[Error] Missing .loyal file\n";
            return 1;
        }

        std::string entry_file = argv[2];
        if (entry_file.find(".loyal") == std::string::npos)
            entry_file += ".loyal";

        std::filesystem::path entry_path(entry_file);
        std::string project_name = entry_path.stem().string();

        std::filesystem::path out_dir = std::filesystem::path("dist") / project_name;
        for (int i = 3; i < argc; ++i)
        {
            if (std::string(argv[i]) == "-o" && i + 1 < argc)
            {
                out_dir = argv[i + 1];
            }
        }

        std::filesystem::create_directories(out_dir);

        char exe_path[MAX_PATH];
        GetModuleFileNameA(NULL, exe_path, MAX_PATH);

        std::filesystem::copy_file(
            exe_path,
            out_dir / "loyal.exe",
            std::filesystem::copy_options::overwrite_existing);

        std::filesystem::copy_file(
            entry_path,
            out_dir / entry_path.filename(),
            std::filesystem::copy_options::overwrite_existing);

        if (std::filesystem::exists("app.econf"))
        {
            std::filesystem::copy_file(
                "app.econf",
                out_dir / "app.econf",
                std::filesystem::copy_options::overwrite_existing);
        }

        if (std::filesystem::exists("public"))
        {
            std::filesystem::copy(
                "public",
                out_dir / "public",
                std::filesystem::copy_options::recursive |
                    std::filesystem::copy_options::overwrite_existing);
        }

        std::ofstream bat(out_dir / "run.bat");
        bat << "@echo off\r\n";
        bat << "cd /d \"%~dp0\"\r\n";
        bat << "loyal.exe run " << entry_path.filename().string() << "\r\n";
        bat << "pause\r\n";
        bat.close();

        std::string zip_path = (out_dir.parent_path() / (project_name + ".zip")).string();
        std::string tar_cmd =
            "tar.exe -a -c -f \"" + zip_path + "\" -C \"" +
            out_dir.parent_path().string() + "\" \"" +
            out_dir.filename().string() + "\" > nul 2>&1";
        system(tar_cmd.c_str());

        std::cout << "[Loyal] Packaged to: " << out_dir.string() << std::endl;
        std::cout << "[Loyal] Zip: " << zip_path << std::endl;
        std::cout << "[Loyal] Note: target machine still needs MSVC cl.exe in PATH for JIT." << std::endl;
        return 0;
    }

    if (command == "run" || command == "build")
    {
        if (argc < 3)
        {
            std::cerr << "[Error] Missing .loyal file\n";
            return 1;
        }

        std::string entry_file = argv[2];
        if (entry_file.find(".loyal") == std::string::npos)
            entry_file += ".loyal";

        ParseResult parsed = loyal::parse_loyal_file(entry_file);
        if (!parsed.file_found)
        {
            std::cerr << "[Error] Cannot find " << entry_file << "\n";
            system("pause");
            return 1;
        }

        if (!parsed.errors.empty())
        {
            std::cerr << "[Error] " << parsed.errors.size() << " syntax error(s) in "
                      << entry_file << ". Aborting." << std::endl;
            for (const auto &e : parsed.errors)
            {
                /* .loyal line errors are already printed by the parser with
                 * "[Parser] error"; blueprint errors use file:line:column. */
                if (e.rfind("line ", 0) != 0)
                    std::cerr << "[Parser] error: " << e << std::endl;
            }
            return 1;
        }

        std::string dll_name;
        if (!loyal::build_dll(parsed, dll_name))
        {
            std::cerr << "[Error] JIT Compilation Failed\n";
            system("pause");
            return 1;
        }

        if (command == "build")
        {
            std::cout << "[Loyal] Build Success -> " << dll_name << "\n";
            return 0;
        }

        int final_port = (parsed.server_port != -1) ? parsed.server_port : 8000;
        std::string bind_addr = parsed.bind_addr;
        // loyal.debug.onlyport:off -> 允许非回环来源发 LPC（PIN 校验不变）
        loyal::g_lpc_remote.store(parsed.lpc_remote);

        loyal::PluginManager plugins;
        bool plugin_disabled = false;
        bool plugin_optional = false;
        bool release_mode = false;
        std::string plugin_dir;
        std::vector<std::string> plugin_dlls;

        for (int i = 3; i < argc; ++i)
        {
            std::string arg = argv[i];
            if (arg.rfind("port:", 0) == 0)
            {
                final_port = std::stoi(arg.substr(5));
            }
            else if (arg == "--host" && i + 1 < argc)
            {
                bind_addr = argv[++i];
            }
            else if (arg == "--plugin-dir" && i + 1 < argc)
            {
                plugin_dir = argv[++i];
            }
            else if (arg == "--plugin" && i + 1 < argc)
            {
                plugin_dlls.push_back(argv[++i]);
            }
            else if (arg == "--plugin-optional")
            {
                plugin_optional = true;
            }
            else if (arg == "--no-plugin")
            {
                plugin_disabled = true;
            }
            else if (arg == "--release")
            {
                release_mode = true;
            }
        }

        /* 发布/打包模式：dist\ 下运行的 exe 或 LOYAL_RELEASE=1 视为发布构建 */
        {
            const char *rel_env = std::getenv("LOYAL_RELEASE");
            if (rel_env && *rel_env && std::string(rel_env) != "0")
                release_mode = true;
            std::error_code ec;
            std::filesystem::path exe = std::filesystem::absolute(argv[0], ec);
            if (!ec && exe.has_parent_path() &&
                exe.parent_path().filename().string() == "dist")
                release_mode = true;
        }

        if (release_mode)
        {
            parsed.debug_mode = false;
            parsed.lpc_remote = false;
            loyal::g_release_mode.store(true);
            std::cout << "[Loyal] Release mode: debug endpoints (LPC, /__loyal/plu, debug panel) are disabled."
                      << std::endl;
        }
        loyal::g_lpc_remote.store(parsed.lpc_remote);

        HANDLE hCon = GetStdHandle(STD_OUTPUT_HANDLE);

        std::cout << "* * * * * * *" << std::endl;
        SetConsoleTextAttribute(
            hCon,
            BACKGROUND_RED | BACKGROUND_INTENSITY |
                FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
        std::cout << "SECURITY WARNING: Loyal can execute arbitrary C++ code on your device. When using Loyal Post Command for debugging, please pay attention to your environment's safety." << std::endl;
        SetConsoleTextAttribute(hCon, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);

        std::cout << "Loyal Version: 1.19.0-Build 01-20261227-Beta" << std::endl;
        std::cout << "Bind: " << bind_addr << ":" << final_port << std::endl;
        std::cout << "URL: http://" << bind_addr << ":" << final_port << std::endl;
        std::cout << "Press CTRL+C to quit" << std::endl;
        std::cout << "Running..." << std::endl;
        std::cout << "Debug Numbers: 200 OK" << std::endl;
        std::cout << "* * * * * * *\n"
                  << std::endl;

        loyal::g_shutdown_flag = false;
        loyal::g_reboot_flag = false;

        if (!plugin_dir.empty())
            plugins.set_scan_dir(plugin_dir);
        for (const auto &dll : plugin_dlls)
            plugins.add_explicit_dll(dll);
        plugins.set_disabled(plugin_disabled);
        plugins.set_optional(plugin_optional);
        plugins.set_manifest(parsed.plugins);
        {
            /* 相对插件路径以 .loyal 所在目录为基准 */
            std::error_code ec;
            std::filesystem::path loy(entry_file);
            std::filesystem::path base = loy.has_parent_path() ? loy.parent_path() : std::filesystem::path(".");
            plugins.set_manifest_base(std::filesystem::absolute(base, ec).string());
        }

        if (!plugins.start())
        {
            std::cerr << "[Error] Plugin startup failed (see [Plugin] error above). "
                         "Server not started."
                      << std::endl;
            return 1;
        }

        SetConsoleCtrlHandler(loyal_console_ctrl_handler, TRUE);

        loyal::start_server(final_port, true, entry_file, bind_addr, &plugins, &parsed);

        plugins.shutdown_all();

        if (loyal::g_reboot_flag.load())
        {
            char exe_path[MAX_PATH];
            GetModuleFileNameA(NULL, exe_path, MAX_PATH);

            std::string args;
            for (int i = 1; i < argc; ++i)
            {
                args += "\"" + std::string(argv[i]) + "\" ";
            }

            std::string cmd_line = "\"" + std::string(exe_path) + "\" " + args;

            STARTUPINFOA si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};

            CreateProcessA(NULL, &cmd_line[0], NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
            Sleep(200);
        }

        return 0;
    }

    std::cerr << "[Error] Unknown command: " << command << "\n";
    print_usage();
    return 1;
}
