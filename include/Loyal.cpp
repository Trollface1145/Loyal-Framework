<<<<<<< HEAD
﻿#define WIN32_LEAN_AND_MEAN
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

void print_usage()
{
    std::cout << "====================================\n";
    std::cout << "  Loyal Version: 1.8.014 Build 00 261216 Alpha\n";
    std::cout << "====================================\n";
    std::cout << "Usage:\n";
    std::cout << "  loyal run <app.loyal> [port:1234]\n";
    std::cout << "  loyal build <app.loyal>\n";
    std::cout << "  loyal package <app.loyal> [-o <dir>]\n";
    std::cout << "  loyal version\n";
    std::cout << "====================================\n";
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
        std::cout << "Loyal Version: 1.8.014 Build 00 261216 Alpha" << std::endl;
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

        loyal::ParseResult parsed = loyal::parse_loyal_file(entry_file);
        if (!parsed.file_found)
        {
            std::cerr << "[Error] Cannot find " << entry_file << "\n";
            system("pause");
            return 1;
        }

        std::string dll_name;
        if (!loyal::build_dll(parsed.routes, dll_name))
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
        if (argc >= 4)
        {
            std::string port_arg = argv[3];
            if (port_arg.rfind("port:", 0) == 0)
            {
                final_port = std::stoi(port_arg.substr(5));
            }
        }

        HANDLE hCon = GetStdHandle(STD_OUTPUT_HANDLE);

        std::cout << "* * * * * * *" << std::endl;
        SetConsoleTextAttribute(
            hCon,
            BACKGROUND_RED | BACKGROUND_INTENSITY |
                FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
        std::cout << "SECURITY WARNING: Loyal can execute arbitrary C++ code on your device. When using Loyal Post Command for debugging, please pay attention to your environment's safety." << std::endl;
        SetConsoleTextAttribute(hCon, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);

        std::cout << "Loyal Version: 1.8.014 Build 00 261216 Alpha" << std::endl;
        std::cout << "URL: http://localhost:" << final_port << std::endl;
        std::cout << "Press CTRL+C to quit" << std::endl;
        std::cout << "Running..." << std::endl;
        std::cout << "Debug Numbers: 200 OK" << std::endl;
        std::cout << "* * * * * * *\n"
                  << std::endl;

        loyal::g_shutdown_flag = false;
        loyal::g_reboot_flag = false;

        loyal::start_server(final_port, true, entry_file);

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
=======
﻿#define WIN32_LEAN_AND_MEAN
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

void print_usage()
{
    std::cout << "====================================\n";
    std::cout << "  Loyal Version: 1.8.014 Build 00 261216 Alpha\n";
    std::cout << "====================================\n";
    std::cout << "Usage:\n";
    std::cout << "  loyal run <app.loyal> [port:1234]\n";
    std::cout << "  loyal build <app.loyal>\n";
    std::cout << "  loyal package <app.loyal> [-o <dir>]\n";
    std::cout << "  loyal version\n";
    std::cout << "====================================\n";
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
        std::cout << "Loyal Version: 1.8.014 Build 00 261216 Alpha" << std::endl;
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

        loyal::ParseResult parsed = loyal::parse_loyal_file(entry_file);
        if (!parsed.file_found)
        {
            std::cerr << "[Error] Cannot find " << entry_file << "\n";
            system("pause");
            return 1;
        }

        std::string dll_name;
        if (!loyal::build_dll(parsed.routes, dll_name))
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
        if (argc >= 4)
        {
            std::string port_arg = argv[3];
            if (port_arg.rfind("port:", 0) == 0)
            {
                final_port = std::stoi(port_arg.substr(5));
            }
        }

        HANDLE hCon = GetStdHandle(STD_OUTPUT_HANDLE);

        std::cout << "* * * * * * *" << std::endl;
        SetConsoleTextAttribute(
            hCon,
            BACKGROUND_RED | BACKGROUND_INTENSITY |
                FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
        std::cout << "SECURITY WARNING: Loyal can execute arbitrary C++ code on your device. When using Loyal Post Command for debugging, please pay attention to your environment's safety." << std::endl;
        SetConsoleTextAttribute(hCon, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);

        std::cout << "Loyal Version: 1.8.014 Build 00 261216 Alpha" << std::endl;
        std::cout << "URL: http://localhost:" << final_port << std::endl;
        std::cout << "Press CTRL+C to quit" << std::endl;
        std::cout << "Running..." << std::endl;
        std::cout << "Debug Numbers: 200 OK" << std::endl;
        std::cout << "* * * * * * *\n"
                  << std::endl;

        loyal::g_shutdown_flag = false;
        loyal::g_reboot_flag = false;

        loyal::start_server(final_port, true, entry_file);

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
>>>>>>> 7a860fb (feat: Loyal 1.8.014 Alpha - code.cpp blocks, cookie, LPC debug PIN, packager, thread-safe hot reload)
}