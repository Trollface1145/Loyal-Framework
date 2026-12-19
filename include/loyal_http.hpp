<<<<<<< HEAD
﻿#pragma once
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <iostream>
#include <filesystem>
#include <thread>
#include <chrono>
#include <map>
#include <sstream>
#include <fstream>
#include <mutex>
#include <memory>
#include <set>
#include <random>
#include <regex>
#include <cstdlib>
#include <atomic>
#include "loyal_types.hpp"
#include "loyal_parser.hpp"
#include "loyal_cpp_engine.hpp"
#include "loyal_threadpool.hpp"

#pragma comment(lib, "ws2_32.lib")

namespace loyal
{
    inline std::mutex g_ban_mutex;
    inline std::set<std::string> g_banned_users;

    inline std::mutex g_lpc_mutex;
    inline int g_lpc_fail_count = 0;
    inline std::chrono::steady_clock::time_point g_lpc_lock_until = std::chrono::steady_clock::now();

    struct DllModule
    {
        HMODULE h = nullptr;
        std::string path;

        ~DllModule()
        {
            if (h)
            {
                FreeLibrary(h);
                h = nullptr;
            }
            if (!path.empty())
            {
                std::error_code ec;
                std::filesystem::remove(path, ec);
            }
        }
    };

    struct AppState
    {
        std::shared_ptr<DllModule> dll;
        std::map<std::string, RouteData> routes;
        bool debug_mode = false;
    };

    inline std::string url_decode(const std::string &src)
    {
        std::string dst;
        for (size_t i = 0; i < src.length(); ++i)
        {
            if (src[i] == '+')
                dst += ' ';
            else if (src[i] == '%' && i + 2 < src.length())
            {
                int val;
                std::istringstream is(src.substr(i + 1, 2));
                if (is >> std::hex >> val)
                {
                    dst += (char)val;
                    i += 2;
                }
            }
            else
            {
                dst += src[i];
            }
        }
        return dst;
    }

    inline std::map<std::string, std::string> parse_form_body(const std::string &body)
    {
        std::map<std::string, std::string> data;
        std::stringstream ss(body);
        std::string pair;
        while (std::getline(ss, pair, '&'))
        {
            size_t eq = pair.find('=');
            if (eq != std::string::npos)
            {
                data[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
            }
        }
        return data;
    }

    inline std::map<std::string, std::string> parse_cookies(const std::string &cookie_str)
    {
        std::map<std::string, std::string> cookies;
        std::stringstream ss(cookie_str);
        std::string pair;
        while (std::getline(ss, pair, ';'))
        {
            size_t eq = pair.find('=');
            if (eq != std::string::npos)
            {
                std::string k = pair.substr(0, eq);
                size_t a = k.find_first_not_of(" \t\r\n");
                if (a != std::string::npos)
                    k = k.substr(a);
                cookies[k] = pair.substr(eq + 1);
            }
        }
        return cookies;
    }

    inline std::string get_header_value(const std::string &req, const std::string &name)
    {
        std::string key = name + ": ";
        size_t pos = req.find(key);
        if (pos == std::string::npos)
            return "";
        pos += key.size();
        size_t end = req.find("\r\n", pos);
        if (end == std::string::npos)
            return "";
        return req.substr(pos, end - pos);
    }

    inline std::string get_mime_type(const std::string &ext)
    {
        if (ext == "css")
            return "text/css";
        if (ext == "js")
            return "application/javascript";
        if (ext == "png")
            return "image/png";
        if (ext == "jpg" || ext == "jpeg")
            return "image/jpeg";
        if (ext == "gif")
            return "image/gif";
        if (ext == "ico")
            return "image/x-icon";
        if (ext == "svg")
            return "image/svg+xml";
        if (ext == "json")
            return "application/json";
        return "text/plain";
    }

    inline bool serve_static_file(const std::string &url, std::string &out_response)
    {
        if (url.find("..") != std::string::npos)
            return false;

        std::string clean_url = url;
        size_t q_pos = clean_url.find('?');
        if (q_pos != std::string::npos)
            clean_url = clean_url.substr(0, q_pos);
        clean_url = url_decode(clean_url);

        if (clean_url.empty() || clean_url[0] != '/')
            return false;

        std::string filepath = "public/" + clean_url.substr(1);
        std::ifstream file(filepath, std::ios::binary);
        if (!file.is_open())
            return false;

        size_t dot_pos = filepath.find_last_of('.');
        std::string ext = (dot_pos != std::string::npos) ? filepath.substr(dot_pos + 1) : "";
        std::string mime = get_mime_type(ext);

        std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

        out_response =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: " +
            mime + "\r\n"
                   "Content-Length: " +
            std::to_string(content.length()) + "\r\n"
                                               "Connection: close\r\n"
                                               "Cache-Control: no-cache\r\n\r\n" +
            content;
        return true;
    }

    inline std::string generate_pin()
    {
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<> d(0, 9);
        std::uniform_int_distribution<> a(0, 25);

        std::string pin;
        for (int i = 0; i < 4; ++i)
            pin += char('0' + d(gen));
        pin += '-';
        for (int i = 0; i < 4; ++i)
            pin += char('A' + a(gen));
        return pin;
    }

    inline bool constant_time_eq(const std::string &a, const std::string &b)
    {
        if (a.size() != b.size())
            return false;
        unsigned char diff = 0;
        for (size_t i = 0; i < a.size(); ++i)
        {
            diff |= (unsigned char)(a[i] ^ b[i]);
        }
        return diff == 0;
    }

    inline std::string run_lpc_command(const std::string &cmd)
    {
        std::filesystem::create_directory("Bin");
        std::string out_file = "Bin\\lpc_out.txt";
        std::string full = "cmd /c " + cmd + " > \"" + out_file + "\" 2>&1";
        system(full.c_str());

        std::ifstream f(out_file, std::ios::binary);
        if (!f.is_open())
            return "";
        std::string out((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return out;
    }

    inline std::string status_text(int code)
    {
        if (code == 200)
            return "OK";
        if (code == 302)
            return "Found";
        if (code == 400)
            return "Bad Request";
        if (code == 403)
            return "Forbidden";
        if (code == 404)
            return "Not Found";
        if (code == 500)
            return "Internal Server Error";
        return "OK";
    }

    inline std::string build_http_response(const RouteResult &res)
    {
        std::stringstream ss;
        int code = res.status;
        if (!res.redirect_url.empty())
            code = 302;

        ss << "HTTP/1.1 " << code << " " << status_text(code) << "\r\n";

        if (code == 302)
        {
            ss << "Location: " << res.redirect_url << "\r\n";
            ss << "Content-Length: 0\r\n";
        }
        else
        {
            ss << "Content-Type: text/html; charset=utf-8\r\n";
            ss << "Content-Length: " << res.body.length() << "\r\n";
        }

        if (!res.cookie_header.empty())
            ss << res.cookie_header;
        ss << "Connection: close\r\n\r\n";
        if (code != 302)
            ss << res.body;
        return ss.str();
    }

    inline bool process_lpc(
        const std::string &client_ip,
        bool debug_mode,
        const std::string &expected_pin,
        const std::string &cmd_val,
        const std::string &supplied_pin,
        RouteResult &out_res)
    {
        if (cmd_val.empty() || !debug_mode)
            return false;

        if (client_ip.rfind("127.", 0) != 0)
        {
            out_res.status = 403;
            out_res.body = "LPC denied: loopback only";
            return true;
        }

        {
            std::lock_guard<std::mutex> lock(g_lpc_mutex);
            auto now = std::chrono::steady_clock::now();
            if (now < g_lpc_lock_until)
            {
                out_res.status = 403;
                out_res.body = "LPC locked";
                return true;
            }
        }

        if (!constant_time_eq(supplied_pin, expected_pin))
        {
            std::lock_guard<std::mutex> lock(g_lpc_mutex);
            g_lpc_fail_count++;
            if (g_lpc_fail_count >= 5)
            {
                g_lpc_lock_until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
                g_lpc_fail_count = 0;
            }
            out_res.status = 403;
            out_res.body = "LPC invalid PIN";
            return true;
        }

        {
            std::lock_guard<std::mutex> lock(g_lpc_mutex);
            g_lpc_fail_count = 0;
        }

        if (cmd_val == "servers.shutdown")
        {
            g_shutdown_flag = true;
            out_res.status = 200;
            out_res.body = "LPC: server shutdown requested";
            return true;
        }

        if (cmd_val == "servers.reboot")
        {
            g_reboot_flag = true;
            g_shutdown_flag = true;
            out_res.status = 200;
            out_res.body = "LPC: server reboot requested";
            return true;
        }

        std::smatch m;
        std::regex kill_re("kill:([0-9]+)");
        if (std::regex_search(cmd_val, m, kill_re))
        {
            DWORD pid = (DWORD)std::stoul(m[1].str());
            if (pid == GetCurrentProcessId())
            {
                out_res.status = 400;
                out_res.body = "LPC: refuse to kill self";
            }
            else
            {
                HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
                if (h)
                {
                    TerminateProcess(h, 1);
                    CloseHandle(h);
                    out_res.status = 200;
                    out_res.body = "LPC: killed pid";
                }
                else
                {
                    out_res.status = 400;
                    out_res.body = "LPC: OpenProcess failed";
                }
            }
            return true;
        }

        std::regex kv_re("([a-zA-Z0-9_.]+):\"([^\"]*)\"");
        if (std::regex_search(cmd_val, m, kv_re))
        {
            std::string key = m[1].str();
            std::string val = m[2].str();

            if (key == "return")
            {
                out_res.status = 200;
                out_res.body = val;
                return true;
            }

            if (key == "jump")
            {
                out_res.status = 302;
                out_res.redirect_url = val;
                return true;
            }

            if (key == "status")
            {
                out_res.status = std::stoi(val);
                out_res.body = "LPC: status set";
                return true;
            }

            if (key == "ban")
            {
                std::lock_guard<std::mutex> lock(g_ban_mutex);
                g_banned_users.insert(val);
                out_res.status = 200;
                out_res.body = "LPC: banned " + val;
                return true;
            }

            if (key == "unban")
            {
                std::lock_guard<std::mutex> lock(g_ban_mutex);
                g_banned_users.erase(val);
                out_res.status = 200;
                out_res.body = "LPC: unbanned " + val;
                return true;
            }

            if (key == "kick")
            {
                std::lock_guard<std::mutex> lock(g_ban_mutex);
                g_banned_users.insert(val);
                out_res.status = 200;
                out_res.body = "LPC: kicked " + val;
                return true;
            }

            if (key == "exc" || key == "system")
            {
                out_res.status = 200;
                out_res.body = run_lpc_command(val);
                return true;
            }
        }

        out_res.status = 400;
        out_res.body = "LPC: unknown command";
        return true;
    }

    inline void start_server(int port, bool activity, const std::string &entry_file)
    {
        WSADATA wsaData;
        WSAStartup(MAKEWORD(2, 2), &wsaData);

        SOCKET serverSocket = socket(AF_INET, SOCK_STREAM, 0);
        int opt = 1;
        setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

        sockaddr_in serverAddr{};
        serverAddr.sin_family = AF_INET;
        serverAddr.sin_addr.s_addr = INADDR_ANY;
        serverAddr.sin_port = htons(port);

        if (bind(serverSocket, (sockaddr *)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR)
        {
            std::cerr << "[Error] Bind failed on port " << port << std::endl;
            return;
        }

        listen(serverSocket, SOMAXCONN);

        std::filesystem::create_directory("public");

        ParseResult initial = parse_loyal_file(entry_file);
        std::string initial_dll;
        if (!build_dll(initial.routes, initial_dll))
        {
            std::cerr << "[Error] Initial JIT build failed." << std::endl;
            closesocket(serverSocket);
            WSACleanup();
            return;
        }

        HMODULE initial_h = LoadLibraryA(initial_dll.c_str());
        if (!initial_h)
        {
            std::cerr << "[Error] Initial DLL load failed." << std::endl;
            closesocket(serverSocket);
            WSACleanup();
            return;
        }

        auto initial_mod = std::make_shared<DllModule>();
        initial_mod->h = initial_h;
        initial_mod->path = initial_dll;

        auto app_state = std::make_shared<AppState>();
        app_state->dll = initial_mod;
        app_state->routes = initial.routes;
        app_state->debug_mode = initial.debug_mode;

        std::mutex state_mutex;

        std::filesystem::file_time_type last_write_time;
        if (std::filesystem::exists(entry_file))
        {
            last_write_time = std::filesystem::last_write_time(entry_file);
        }

        std::string lpc_pin = generate_pin();

        ThreadPool pool(4);

        std::cout << "[Loyal] Server is listening on port " << port << "..." << std::endl;
        if (initial.debug_mode)
        {
            std::cout << "[LPC] Debugger PIN: " << lpc_pin << std::endl;
            std::cout << "[LPC] Only 127.0.0.1 is allowed." << std::endl;
        }

        while (!g_shutdown_flag.load())
        {
            if (std::filesystem::exists(entry_file))
            {
                auto new_write_time = std::filesystem::last_write_time(entry_file);
                if (new_write_time != last_write_time)
                {
                    std::cout << "\n[Loyal] File changed. Recompiling C++..." << std::endl;
                    ParseResult new_parsed = parse_loyal_file(entry_file);
                    std::string new_dll;

                    if (build_dll(new_parsed.routes, new_dll))
                    {
                        HMODULE new_h = LoadLibraryA(new_dll.c_str());
                        if (new_h)
                        {
                            auto new_mod = std::make_shared<DllModule>();
                            new_mod->h = new_h;
                            new_mod->path = new_dll;

                            auto new_state = std::make_shared<AppState>();
                            new_state->dll = new_mod;
                            new_state->routes = new_parsed.routes;
                            new_state->debug_mode = new_parsed.debug_mode;

                            std::shared_ptr<AppState> old_state;
                            {
                                std::lock_guard<std::mutex> lock(state_mutex);
                                old_state = app_state;
                                app_state = new_state;
                            }
                            old_state.reset();
                            last_write_time = new_write_time;
                            std::cout << "[Loyal] Hot-swapped to " << new_dll << std::endl;
                        }
                    }
                    else
                    {
                        std::cout << "[Loyal] Rebuild failed. Keeping old version." << std::endl;
                    }
                }
            }

            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(serverSocket, &rfds);
            timeval tv{};
            tv.tv_sec = 0;
            tv.tv_usec = 100000;
            int sel = select(0, &rfds, nullptr, nullptr, &tv);
            if (sel <= 0)
                continue;

            sockaddr_in clientAddr{};
            int addrLen = sizeof(clientAddr);
            SOCKET clientSocket = accept(serverSocket, (sockaddr *)&clientAddr, &addrLen);
            if (clientSocket == INVALID_SOCKET)
                continue;

            std::string client_ip = inet_ntoa(clientAddr.sin_addr);

            std::shared_ptr<AppState> state_copy;
            {
                std::lock_guard<std::mutex> lock(state_mutex);
                state_copy = app_state;
            }

            std::string pin_copy = lpc_pin;

            pool.enqueue([clientSocket, client_ip, state_copy, pin_copy, activity]()
                         {
                try {
                    std::string request_data;
                    char buffer[4096];
                    int bytes;
                    bool headers_received = false;
                    size_t content_length = 0;
                    size_t header_end_pos = 0;

                    while ((bytes = recv(clientSocket, buffer, sizeof(buffer) - 1, 0)) > 0) {
                        buffer[bytes] = '\0';
                        request_data.append(buffer, bytes);

                        if (!headers_received) {
                            header_end_pos = request_data.find("\r\n\r\n");
                            if (header_end_pos != std::string::npos) {
                                headers_received = true;
                                size_t cl_pos = request_data.find("Content-Length: ");
                                if (cl_pos != std::string::npos) {
                                    size_t cl_end = request_data.find("\r\n", cl_pos);
                                    if (cl_end != std::string::npos) {
                                        content_length = std::stoul(request_data.substr(cl_pos + 16, cl_end - cl_pos - 16));
                                    }
                                }
                            }
                        }

                        if (headers_received) {
                            size_t body_len = request_data.length() - (header_end_pos + 4);
                            if (body_len >= content_length) break;
                        }
                    }

                    if (bytes <= 0) {
                        closesocket(clientSocket);
                        return;
                    }

                    std::string method;
                    std::string url;
                    std::string body;

                    size_t firstSpace = request_data.find(' ');
                    size_t secondSpace = request_data.find(' ', firstSpace + 1);
                    if (firstSpace != std::string::npos && secondSpace != std::string::npos) {
                        method = request_data.substr(0, firstSpace);
                        url = request_data.substr(firstSpace + 1, secondSpace - firstSpace - 1);
                        if (headers_received && content_length > 0) {
                            body = request_data.substr(header_end_pos + 4, content_length);
                        }
                    }

                    std::string static_response;
                    if (serve_static_file(url, static_response)) {
                        if (activity) std::cout << "[Activity] GET " << url << " (Static File)" << std::endl;
                        send(clientSocket, static_response.c_str(), (int)static_response.length(), 0);
                        closesocket(clientSocket);
                        return;
                    }

                    if (activity) std::cout << "[Activity] " << method << " " << url << std::endl;

                    std::map<std::string, std::string> form_data;
                    if (method == "POST") form_data = parse_form_body(body);

                    std::map<std::string, std::string> req_cookies;
                    size_t cookie_pos = request_data.find("Cookie: ");
                    if (cookie_pos != std::string::npos) {
                        size_t cookie_end = request_data.find("\r\n", cookie_pos);
                        std::string cookie_str = request_data.substr(cookie_pos + 8, cookie_end - cookie_pos - 8);
                        req_cookies = parse_cookies(cookie_str);
                    }

                    std::string user_name;
                    if (req_cookies.count("user")) user_name = req_cookies["user"];
                    if (user_name.empty() && form_data.count("username")) user_name = form_data["username"];

                    if (!user_name.empty()) {
                        std::lock_guard<std::mutex> lock(g_ban_mutex);
                        if (g_banned_users.count(user_name)) {
                            RouteResult forbidden;
                            forbidden.status = 403;
                            forbidden.body = "403 Forbidden";
                            std::string resp = build_http_response(forbidden);
                            send(clientSocket, resp.c_str(), (int)resp.length(), 0);
                            closesocket(clientSocket);
                            return;
                        }
                    }

                    std::string lpc_cmd;
                    if (form_data.count("_loyal.cmd")) lpc_cmd = form_data["_loyal.cmd"];
                    else lpc_cmd = get_header_value(request_data, "X-Loyal-Cmd");

                    std::string lpc_pin_req;
                    if (form_data.count("_loyal.pin")) lpc_pin_req = form_data["_loyal.pin"];
                    else lpc_pin_req = get_header_value(request_data, "X-Loyal-Pin");

                    if (!lpc_cmd.empty() && state_copy->debug_mode) {
                        RouteResult lpc_res;
                        if (process_lpc(client_ip, state_copy->debug_mode, pin_copy, lpc_cmd, lpc_pin_req, lpc_res)) {
                            std::string resp = build_http_response(lpc_res);
                            send(clientSocket, resp.c_str(), (int)resp.length(), 0);
                            closesocket(clientSocket);
                            return;
                        }
                    }

                    RouteResult rr = execute_route(
                        state_copy->routes,
                        method,
                        url,
                        form_data,
                        req_cookies,
                        state_copy->dll->h
                    );

                    std::string response = build_http_response(rr);
                    send(clientSocket, response.c_str(), (int)response.length(), 0);
                } catch (...) {
                }

                closesocket(clientSocket); });
        }

        closesocket(serverSocket);
        WSACleanup();
    }
=======
﻿#pragma once
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <iostream>
#include <filesystem>
#include <thread>
#include <chrono>
#include <map>
#include <sstream>
#include <fstream>
#include <mutex>
#include <memory>
#include <set>
#include <random>
#include <regex>
#include <cstdlib>
#include <atomic>
#include "loyal_types.hpp"
#include "loyal_parser.hpp"
#include "loyal_cpp_engine.hpp"
#include "loyal_threadpool.hpp"

#pragma comment(lib, "ws2_32.lib")

namespace loyal
{
    inline std::mutex g_ban_mutex;
    inline std::set<std::string> g_banned_users;

    inline std::mutex g_lpc_mutex;
    inline int g_lpc_fail_count = 0;
    inline std::chrono::steady_clock::time_point g_lpc_lock_until = std::chrono::steady_clock::now();

    struct DllModule
    {
        HMODULE h = nullptr;
        std::string path;

        ~DllModule()
        {
            if (h)
            {
                FreeLibrary(h);
                h = nullptr;
            }
            if (!path.empty())
            {
                std::error_code ec;
                std::filesystem::remove(path, ec);
            }
        }
    };

    struct AppState
    {
        std::shared_ptr<DllModule> dll;
        std::map<std::string, RouteData> routes;
        bool debug_mode = false;
    };

    inline std::string url_decode(const std::string &src)
    {
        std::string dst;
        for (size_t i = 0; i < src.length(); ++i)
        {
            if (src[i] == '+')
                dst += ' ';
            else if (src[i] == '%' && i + 2 < src.length())
            {
                int val;
                std::istringstream is(src.substr(i + 1, 2));
                if (is >> std::hex >> val)
                {
                    dst += (char)val;
                    i += 2;
                }
            }
            else
            {
                dst += src[i];
            }
        }
        return dst;
    }

    inline std::map<std::string, std::string> parse_form_body(const std::string &body)
    {
        std::map<std::string, std::string> data;
        std::stringstream ss(body);
        std::string pair;
        while (std::getline(ss, pair, '&'))
        {
            size_t eq = pair.find('=');
            if (eq != std::string::npos)
            {
                data[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
            }
        }
        return data;
    }

    inline std::map<std::string, std::string> parse_cookies(const std::string &cookie_str)
    {
        std::map<std::string, std::string> cookies;
        std::stringstream ss(cookie_str);
        std::string pair;
        while (std::getline(ss, pair, ';'))
        {
            size_t eq = pair.find('=');
            if (eq != std::string::npos)
            {
                std::string k = pair.substr(0, eq);
                size_t a = k.find_first_not_of(" \t\r\n");
                if (a != std::string::npos)
                    k = k.substr(a);
                cookies[k] = pair.substr(eq + 1);
            }
        }
        return cookies;
    }

    inline std::string get_header_value(const std::string &req, const std::string &name)
    {
        std::string key = name + ": ";
        size_t pos = req.find(key);
        if (pos == std::string::npos)
            return "";
        pos += key.size();
        size_t end = req.find("\r\n", pos);
        if (end == std::string::npos)
            return "";
        return req.substr(pos, end - pos);
    }

    inline std::string get_mime_type(const std::string &ext)
    {
        if (ext == "css")
            return "text/css";
        if (ext == "js")
            return "application/javascript";
        if (ext == "png")
            return "image/png";
        if (ext == "jpg" || ext == "jpeg")
            return "image/jpeg";
        if (ext == "gif")
            return "image/gif";
        if (ext == "ico")
            return "image/x-icon";
        if (ext == "svg")
            return "image/svg+xml";
        if (ext == "json")
            return "application/json";
        return "text/plain";
    }

    inline bool serve_static_file(const std::string &url, std::string &out_response)
    {
        if (url.find("..") != std::string::npos)
            return false;

        std::string clean_url = url;
        size_t q_pos = clean_url.find('?');
        if (q_pos != std::string::npos)
            clean_url = clean_url.substr(0, q_pos);
        clean_url = url_decode(clean_url);

        if (clean_url.empty() || clean_url[0] != '/')
            return false;

        std::string filepath = "public/" + clean_url.substr(1);
        std::ifstream file(filepath, std::ios::binary);
        if (!file.is_open())
            return false;

        size_t dot_pos = filepath.find_last_of('.');
        std::string ext = (dot_pos != std::string::npos) ? filepath.substr(dot_pos + 1) : "";
        std::string mime = get_mime_type(ext);

        std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

        out_response =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: " +
            mime + "\r\n"
                   "Content-Length: " +
            std::to_string(content.length()) + "\r\n"
                                               "Connection: close\r\n"
                                               "Cache-Control: no-cache\r\n\r\n" +
            content;
        return true;
    }

    inline std::string generate_pin()
    {
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<> d(0, 9);
        std::uniform_int_distribution<> a(0, 25);

        std::string pin;
        for (int i = 0; i < 4; ++i)
            pin += char('0' + d(gen));
        pin += '-';
        for (int i = 0; i < 4; ++i)
            pin += char('A' + a(gen));
        return pin;
    }

    inline bool constant_time_eq(const std::string &a, const std::string &b)
    {
        if (a.size() != b.size())
            return false;
        unsigned char diff = 0;
        for (size_t i = 0; i < a.size(); ++i)
        {
            diff |= (unsigned char)(a[i] ^ b[i]);
        }
        return diff == 0;
    }

    inline std::string run_lpc_command(const std::string &cmd)
    {
        std::filesystem::create_directory("Bin");
        std::string out_file = "Bin\\lpc_out.txt";
        std::string full = "cmd /c " + cmd + " > \"" + out_file + "\" 2>&1";
        system(full.c_str());

        std::ifstream f(out_file, std::ios::binary);
        if (!f.is_open())
            return "";
        std::string out((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return out;
    }

    inline std::string status_text(int code)
    {
        if (code == 200)
            return "OK";
        if (code == 302)
            return "Found";
        if (code == 400)
            return "Bad Request";
        if (code == 403)
            return "Forbidden";
        if (code == 404)
            return "Not Found";
        if (code == 500)
            return "Internal Server Error";
        return "OK";
    }

    inline std::string build_http_response(const RouteResult &res)
    {
        std::stringstream ss;
        int code = res.status;
        if (!res.redirect_url.empty())
            code = 302;

        ss << "HTTP/1.1 " << code << " " << status_text(code) << "\r\n";

        if (code == 302)
        {
            ss << "Location: " << res.redirect_url << "\r\n";
            ss << "Content-Length: 0\r\n";
        }
        else
        {
            ss << "Content-Type: text/html; charset=utf-8\r\n";
            ss << "Content-Length: " << res.body.length() << "\r\n";
        }

        if (!res.cookie_header.empty())
            ss << res.cookie_header;
        ss << "Connection: close\r\n\r\n";
        if (code != 302)
            ss << res.body;
        return ss.str();
    }

    inline bool process_lpc(
        const std::string &client_ip,
        bool debug_mode,
        const std::string &expected_pin,
        const std::string &cmd_val,
        const std::string &supplied_pin,
        RouteResult &out_res)
    {
        if (cmd_val.empty() || !debug_mode)
            return false;

        if (client_ip.rfind("127.", 0) != 0)
        {
            out_res.status = 403;
            out_res.body = "LPC denied: loopback only";
            return true;
        }

        {
            std::lock_guard<std::mutex> lock(g_lpc_mutex);
            auto now = std::chrono::steady_clock::now();
            if (now < g_lpc_lock_until)
            {
                out_res.status = 403;
                out_res.body = "LPC locked";
                return true;
            }
        }

        if (!constant_time_eq(supplied_pin, expected_pin))
        {
            std::lock_guard<std::mutex> lock(g_lpc_mutex);
            g_lpc_fail_count++;
            if (g_lpc_fail_count >= 5)
            {
                g_lpc_lock_until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
                g_lpc_fail_count = 0;
            }
            out_res.status = 403;
            out_res.body = "LPC invalid PIN";
            return true;
        }

        {
            std::lock_guard<std::mutex> lock(g_lpc_mutex);
            g_lpc_fail_count = 0;
        }

        if (cmd_val == "servers.shutdown")
        {
            g_shutdown_flag = true;
            out_res.status = 200;
            out_res.body = "LPC: server shutdown requested";
            return true;
        }

        if (cmd_val == "servers.reboot")
        {
            g_reboot_flag = true;
            g_shutdown_flag = true;
            out_res.status = 200;
            out_res.body = "LPC: server reboot requested";
            return true;
        }

        std::smatch m;
        std::regex kill_re("kill:([0-9]+)");
        if (std::regex_search(cmd_val, m, kill_re))
        {
            DWORD pid = (DWORD)std::stoul(m[1].str());
            if (pid == GetCurrentProcessId())
            {
                out_res.status = 400;
                out_res.body = "LPC: refuse to kill self";
            }
            else
            {
                HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
                if (h)
                {
                    TerminateProcess(h, 1);
                    CloseHandle(h);
                    out_res.status = 200;
                    out_res.body = "LPC: killed pid";
                }
                else
                {
                    out_res.status = 400;
                    out_res.body = "LPC: OpenProcess failed";
                }
            }
            return true;
        }

        std::regex kv_re("([a-zA-Z0-9_.]+):\"([^\"]*)\"");
        if (std::regex_search(cmd_val, m, kv_re))
        {
            std::string key = m[1].str();
            std::string val = m[2].str();

            if (key == "return")
            {
                out_res.status = 200;
                out_res.body = val;
                return true;
            }

            if (key == "jump")
            {
                out_res.status = 302;
                out_res.redirect_url = val;
                return true;
            }

            if (key == "status")
            {
                out_res.status = std::stoi(val);
                out_res.body = "LPC: status set";
                return true;
            }

            if (key == "ban")
            {
                std::lock_guard<std::mutex> lock(g_ban_mutex);
                g_banned_users.insert(val);
                out_res.status = 200;
                out_res.body = "LPC: banned " + val;
                return true;
            }

            if (key == "unban")
            {
                std::lock_guard<std::mutex> lock(g_ban_mutex);
                g_banned_users.erase(val);
                out_res.status = 200;
                out_res.body = "LPC: unbanned " + val;
                return true;
            }

            if (key == "kick")
            {
                std::lock_guard<std::mutex> lock(g_ban_mutex);
                g_banned_users.insert(val);
                out_res.status = 200;
                out_res.body = "LPC: kicked " + val;
                return true;
            }

            if (key == "exc" || key == "system")
            {
                out_res.status = 200;
                out_res.body = run_lpc_command(val);
                return true;
            }
        }

        out_res.status = 400;
        out_res.body = "LPC: unknown command";
        return true;
    }

    inline void start_server(int port, bool activity, const std::string &entry_file)
    {
        WSADATA wsaData;
        WSAStartup(MAKEWORD(2, 2), &wsaData);

        SOCKET serverSocket = socket(AF_INET, SOCK_STREAM, 0);
        int opt = 1;
        setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

        sockaddr_in serverAddr{};
        serverAddr.sin_family = AF_INET;
        serverAddr.sin_addr.s_addr = INADDR_ANY;
        serverAddr.sin_port = htons(port);

        if (bind(serverSocket, (sockaddr *)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR)
        {
            std::cerr << "[Error] Bind failed on port " << port << std::endl;
            return;
        }

        listen(serverSocket, SOMAXCONN);

        std::filesystem::create_directory("public");

        ParseResult initial = parse_loyal_file(entry_file);
        std::string initial_dll;
        if (!build_dll(initial.routes, initial_dll))
        {
            std::cerr << "[Error] Initial JIT build failed." << std::endl;
            closesocket(serverSocket);
            WSACleanup();
            return;
        }

        HMODULE initial_h = LoadLibraryA(initial_dll.c_str());
        if (!initial_h)
        {
            std::cerr << "[Error] Initial DLL load failed." << std::endl;
            closesocket(serverSocket);
            WSACleanup();
            return;
        }

        auto initial_mod = std::make_shared<DllModule>();
        initial_mod->h = initial_h;
        initial_mod->path = initial_dll;

        auto app_state = std::make_shared<AppState>();
        app_state->dll = initial_mod;
        app_state->routes = initial.routes;
        app_state->debug_mode = initial.debug_mode;

        std::mutex state_mutex;

        std::filesystem::file_time_type last_write_time;
        if (std::filesystem::exists(entry_file))
        {
            last_write_time = std::filesystem::last_write_time(entry_file);
        }

        std::string lpc_pin = generate_pin();

        ThreadPool pool(4);

        std::cout << "[Loyal] Server is listening on port " << port << "..." << std::endl;
        if (initial.debug_mode)
        {
            std::cout << "[LPC] Debugger PIN: " << lpc_pin << std::endl;
            std::cout << "[LPC] Only 127.0.0.1 is allowed." << std::endl;
        }

        while (!g_shutdown_flag.load())
        {
            if (std::filesystem::exists(entry_file))
            {
                auto new_write_time = std::filesystem::last_write_time(entry_file);
                if (new_write_time != last_write_time)
                {
                    std::cout << "\n[Loyal] File changed. Recompiling C++..." << std::endl;
                    ParseResult new_parsed = parse_loyal_file(entry_file);
                    std::string new_dll;

                    if (build_dll(new_parsed.routes, new_dll))
                    {
                        HMODULE new_h = LoadLibraryA(new_dll.c_str());
                        if (new_h)
                        {
                            auto new_mod = std::make_shared<DllModule>();
                            new_mod->h = new_h;
                            new_mod->path = new_dll;

                            auto new_state = std::make_shared<AppState>();
                            new_state->dll = new_mod;
                            new_state->routes = new_parsed.routes;
                            new_state->debug_mode = new_parsed.debug_mode;

                            std::shared_ptr<AppState> old_state;
                            {
                                std::lock_guard<std::mutex> lock(state_mutex);
                                old_state = app_state;
                                app_state = new_state;
                            }
                            old_state.reset();
                            last_write_time = new_write_time;
                            std::cout << "[Loyal] Hot-swapped to " << new_dll << std::endl;
                        }
                    }
                    else
                    {
                        std::cout << "[Loyal] Rebuild failed. Keeping old version." << std::endl;
                    }
                }
            }

            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(serverSocket, &rfds);
            timeval tv{};
            tv.tv_sec = 0;
            tv.tv_usec = 100000;
            int sel = select(0, &rfds, nullptr, nullptr, &tv);
            if (sel <= 0)
                continue;

            sockaddr_in clientAddr{};
            int addrLen = sizeof(clientAddr);
            SOCKET clientSocket = accept(serverSocket, (sockaddr *)&clientAddr, &addrLen);
            if (clientSocket == INVALID_SOCKET)
                continue;

            std::string client_ip = inet_ntoa(clientAddr.sin_addr);

            std::shared_ptr<AppState> state_copy;
            {
                std::lock_guard<std::mutex> lock(state_mutex);
                state_copy = app_state;
            }

            std::string pin_copy = lpc_pin;

            pool.enqueue([clientSocket, client_ip, state_copy, pin_copy, activity]()
                         {
                try {
                    std::string request_data;
                    char buffer[4096];
                    int bytes;
                    bool headers_received = false;
                    size_t content_length = 0;
                    size_t header_end_pos = 0;

                    while ((bytes = recv(clientSocket, buffer, sizeof(buffer) - 1, 0)) > 0) {
                        buffer[bytes] = '\0';
                        request_data.append(buffer, bytes);

                        if (!headers_received) {
                            header_end_pos = request_data.find("\r\n\r\n");
                            if (header_end_pos != std::string::npos) {
                                headers_received = true;
                                size_t cl_pos = request_data.find("Content-Length: ");
                                if (cl_pos != std::string::npos) {
                                    size_t cl_end = request_data.find("\r\n", cl_pos);
                                    if (cl_end != std::string::npos) {
                                        content_length = std::stoul(request_data.substr(cl_pos + 16, cl_end - cl_pos - 16));
                                    }
                                }
                            }
                        }

                        if (headers_received) {
                            size_t body_len = request_data.length() - (header_end_pos + 4);
                            if (body_len >= content_length) break;
                        }
                    }

                    if (bytes <= 0) {
                        closesocket(clientSocket);
                        return;
                    }

                    std::string method;
                    std::string url;
                    std::string body;

                    size_t firstSpace = request_data.find(' ');
                    size_t secondSpace = request_data.find(' ', firstSpace + 1);
                    if (firstSpace != std::string::npos && secondSpace != std::string::npos) {
                        method = request_data.substr(0, firstSpace);
                        url = request_data.substr(firstSpace + 1, secondSpace - firstSpace - 1);
                        if (headers_received && content_length > 0) {
                            body = request_data.substr(header_end_pos + 4, content_length);
                        }
                    }

                    std::string static_response;
                    if (serve_static_file(url, static_response)) {
                        if (activity) std::cout << "[Activity] GET " << url << " (Static File)" << std::endl;
                        send(clientSocket, static_response.c_str(), (int)static_response.length(), 0);
                        closesocket(clientSocket);
                        return;
                    }

                    if (activity) std::cout << "[Activity] " << method << " " << url << std::endl;

                    std::map<std::string, std::string> form_data;
                    if (method == "POST") form_data = parse_form_body(body);

                    std::map<std::string, std::string> req_cookies;
                    size_t cookie_pos = request_data.find("Cookie: ");
                    if (cookie_pos != std::string::npos) {
                        size_t cookie_end = request_data.find("\r\n", cookie_pos);
                        std::string cookie_str = request_data.substr(cookie_pos + 8, cookie_end - cookie_pos - 8);
                        req_cookies = parse_cookies(cookie_str);
                    }

                    std::string user_name;
                    if (req_cookies.count("user")) user_name = req_cookies["user"];
                    if (user_name.empty() && form_data.count("username")) user_name = form_data["username"];

                    if (!user_name.empty()) {
                        std::lock_guard<std::mutex> lock(g_ban_mutex);
                        if (g_banned_users.count(user_name)) {
                            RouteResult forbidden;
                            forbidden.status = 403;
                            forbidden.body = "403 Forbidden";
                            std::string resp = build_http_response(forbidden);
                            send(clientSocket, resp.c_str(), (int)resp.length(), 0);
                            closesocket(clientSocket);
                            return;
                        }
                    }

                    std::string lpc_cmd;
                    if (form_data.count("_loyal.cmd")) lpc_cmd = form_data["_loyal.cmd"];
                    else lpc_cmd = get_header_value(request_data, "X-Loyal-Cmd");

                    std::string lpc_pin_req;
                    if (form_data.count("_loyal.pin")) lpc_pin_req = form_data["_loyal.pin"];
                    else lpc_pin_req = get_header_value(request_data, "X-Loyal-Pin");

                    if (!lpc_cmd.empty() && state_copy->debug_mode) {
                        RouteResult lpc_res;
                        if (process_lpc(client_ip, state_copy->debug_mode, pin_copy, lpc_cmd, lpc_pin_req, lpc_res)) {
                            std::string resp = build_http_response(lpc_res);
                            send(clientSocket, resp.c_str(), (int)resp.length(), 0);
                            closesocket(clientSocket);
                            return;
                        }
                    }

                    RouteResult rr = execute_route(
                        state_copy->routes,
                        method,
                        url,
                        form_data,
                        req_cookies,
                        state_copy->dll->h
                    );

                    std::string response = build_http_response(rr);
                    send(clientSocket, response.c_str(), (int)response.length(), 0);
                } catch (...) {
                }

                closesocket(clientSocket); });
        }

        closesocket(serverSocket);
        WSACleanup();
    }
>>>>>>> 7a860fb (feat: Loyal 1.8.014 Alpha - code.cpp blocks, cookie, LPC debug PIN, packager, thread-safe hot reload)
}