#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <iostream>
#include <string>
#include <vector>
#include "loyal_parser.hpp"
#include "loyal_http.hpp"

void print_usage()
{
    std::cout << "====================================\n";
    std::cout << "  Loyal Web Framework v2.0\n";
    std::cout << "====================================\n";
    std::cout << "Usage:\n";
    std::cout << "  loyal run <filename.loyal> [port:1234]\n";
    std::cout << "  loyal build <filename.loyal>\n";
    std::cout << "  loyal version\n";
    std::cout << "====================================\n";
}

int main(int argc, char *argv[])
{
    if (argc < 2)
    {
        print_usage();
        return 0;
    }

    std::string command = argv[1];

    if (command == "version")
    {
        std::cout << "Loyal Framework v2.0 (JIT Enabled)\n";
        return 0;
    }

    if (command == "run" || command == "build")
    {
        if (argc < 3)
        {
            std::cerr << "[Error] Missing filename.\n";
            return 1;
        }

        // 👈 完美获取你传入的文件名
        std::string entry_file = argv[2];
        if (entry_file.find(".loyal") == std::string::npos)
        {
            entry_file += ".loyal";
        }

        // 👈 解析你传入的那个文件
        std::cout << "[Loyal] Parsing " << entry_file << "..." << std::endl;
        auto result = loyal::parse_loyal_file(entry_file);
        if (!result.file_found)
        {
            std::cerr << "[Error] Cannot find " << entry_file << "\n";
            system("pause");
            return 1;
        }

        // JIT 编译
        std::cout << "[Loyal] Compiling C++ business logic to DLL..." << std::endl;
        std::string current_dll = "";
        if (!loyal::build_dll(result.routes, current_dll))
        {
            std::cerr << "[Error] JIT Compilation Failed!\n";
            system("pause");
            return 1;
        }
        std::cout << "[Loyal] Build Success -> " << current_dll << "\n";

        if (command == "build")
        {
            std::cout << "[Loyal] Build complete. Exiting.\n";
            return 0;
        }

        // 端口解析：优先用命令行传的，其次用文件里写的，最后默认 8000
        int final_port = (result.server_port != -1) ? result.server_port : 8000;

        // 如果你敲了 [port:1234]，覆盖端口
        if (argc >= 4)
        {
            std::string portArg = argv[3];
            if (portArg.rfind("port:", 0) == 0)
            {
                final_port = std::stoi(portArg.substr(5));
            }
        }

        std::cout << "\n* * * * * * *" << std::endl;
        std::cout << "SECURITY WARNING: Loyal can execute arbitrary C++ code. Please ensure data security." << std::endl;
        std::cout << "URL: http://localhost:" << final_port << std::endl;
        std::cout << "Press CTRL+C to quit" << std::endl;
        std::cout << "Running..." << std::endl;
        std::cout << "Debug Numbers: 200 OK" << std::endl;
        std::cout << "* * * * * * *\n"
                  << std::endl;

        // 👈 把 entry_file 传进去给服务器做监控
        loyal::start_server(final_port, true, entry_file);
        return 0;
    }

    std::cerr << "[Error] Unknown command: " << command << "\n";
    print_usage();
    return 1;
}