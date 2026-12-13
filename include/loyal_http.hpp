#pragma once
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
#include "loyal_types.hpp"
#include "loyal_parser.hpp"
#include "loyal_cpp_engine.hpp"
#include "loyal_threadpool.hpp"

#pragma comment(lib, "ws2_32.lib")

namespace loyal
{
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
                dst += src[i];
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
                data[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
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
                std::string key = pair.substr(0, eq);
                key.erase(0, key.find_first_not_of(" \t\r\n"));
                cookies[key] = pair.substr(eq + 1);
            }
        }
        return cookies;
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

        std::ifstream file("public/" + clean_url.substr(1), std::ios::binary);
        if (!file.is_open())
            return false;

        size_t dot_pos = clean_url.find_last_of('.');
        std::string ext = (dot_pos != std::string::npos) ? clean_url.substr(dot_pos + 1) : "";
        std::string mime = get_mime_type(ext);

        std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        out_response = "HTTP/1.1 200 OK\r\nContent-Type: " + mime + "\r\nContent-Length: " + std::to_string(content.length()) + "\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n" + content;
        return true;
    }

    inline void start_server(int port, bool activity, const std::string &entry_file)
    {
        WSADATA wsaData;
        WSAStartup(MAKEWORD(2, 2), &wsaData);
        SOCKET serverSocket = socket(AF_INET, SOCK_STREAM, 0);
        int opt = 1;
        setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

        sockaddr_in serverAddr;
        serverAddr.sin_family = AF_INET;
        serverAddr.sin_addr.s_addr = INADDR_ANY;
        serverAddr.sin_port = htons(port);

        if (bind(serverSocket, (sockaddr *)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR)
            return;
        listen(serverSocket, SOMAXCONN);

        std::filesystem::create_directory("public");

        auto current_routes = parse_loyal_file(entry_file).routes;
        std::string current_dll_name = "";
        build_dll(current_routes, current_dll_name);

        HMODULE hCurrentDll = LoadLibraryA(current_dll_name.c_str());

        std::filesystem::file_time_type last_write_time;
        if (std::filesystem::exists(entry_file))
            last_write_time = std::filesystem::last_write_time(entry_file);

        ThreadPool pool(4);
        std::cout << "[Loyal] Server is listening on port " << port << "...\n"
                  << std::endl;

        while (true)
        {
            if (std::filesystem::exists(entry_file))
            {
                auto new_write_time = std::filesystem::last_write_time(entry_file);
                if (new_write_time != last_write_time)
                {
                    std::cout << "\n[Loyal] File changed! Recompiling C++..." << std::endl;
                    auto new_routes = parse_loyal_file(entry_file).routes;
                    std::string new_dll = "";
                    if (build_dll(new_routes, new_dll))
                    {
                        HMODULE hNewDll = LoadLibraryA(new_dll.c_str());
                        if (hNewDll)
                        {
                            FreeLibrary(hCurrentDll);
                            std::filesystem::remove(current_dll_name); // 清理旧 DLL
                            current_routes = new_routes;
                            current_dll_name = new_dll;
                            hCurrentDll = hNewDll;
                            last_write_time = new_write_time;
                            std::cout << "[Loyal] Hot-swapped to " << new_dll << "\n"
                                      << std::endl;
                        }
                    }
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));

            SOCKET clientSocket = accept(serverSocket, nullptr, nullptr);
            if (clientSocket == INVALID_SOCKET)
                continue;

            pool.enqueue([clientSocket, current_routes, hCurrentDll, activity]()
                         {
                try {
                    std::string request_data;
                    char buffer[4096];
                    int bytes;
                    bool headers_received = false;
                    size_t content_length = 0, header_end_pos = 0;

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
                                    content_length = std::stoul(request_data.substr(cl_pos + 16, cl_end - cl_pos - 16));
                                }
                            }
                        }
                        if (headers_received && (request_data.length() - (header_end_pos + 4)) >= content_length) break; 
                    }

                    if (bytes <= 0) { closesocket(clientSocket); return; }

                    std::string method, url, body;
                    size_t firstSpace = request_data.find(' ');
                    size_t secondSpace = request_data.find(' ', firstSpace + 1);
                    if (firstSpace != std::string::npos && secondSpace != std::string::npos) {
                        method = request_data.substr(0, firstSpace);
                        url = request_data.substr(firstSpace + 1, secondSpace - firstSpace - 1);
                        if (headers_received && content_length > 0) body = request_data.substr(header_end_pos + 4, content_length);
                    }

                    // 静态文件优先拦截
                    std::string static_response;
                    if (serve_static_file(url, static_response)) {
                        if (activity) std::cout << "[Activity] GET " << url << " (Static File)" << std::endl;
                        send(clientSocket, static_response.c_str(), static_response.length(), 0);
                        closesocket(clientSocket);
                        return;
                    }

                    if (activity) std::cout << "[Activity] " << method << " " << url << std::endl;

                    // 解析表单和 Cookie
                    std::map<std::string, std::string> form_data;
                    if (method == "POST") form_data = parse_form_body(body);

                    std::map<std::string, std::string> req_cookies;
                    size_t cookie_pos = request_data.find("Cookie: ");
                    if (cookie_pos != std::string::npos) {
                        size_t cookie_end = request_data.find("\r\n", cookie_pos);
                        std::string cookie_str = request_data.substr(cookie_pos + 8, cookie_end - cookie_pos - 8);
                        req_cookies = parse_cookies(cookie_str);
                    }

                    std::string response_body;
                    try {
                        response_body = execute_route(current_routes, method, url, form_data, req_cookies, hCurrentDll);
                    } catch (...) {
                        response_body = "500 Internal Server Error (Caught)";
                    }

                    std::string httpResponse = 
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: text/html; charset=utf-8\r\n"
                        "Content-Length: " + std::to_string(response_body.length()) + "\r\n"
                        "Connection: close\r\n\r\n" + response_body;

                    send(clientSocket, httpResponse.c_str(), httpResponse.length(), 0);
                } catch (...) {}
                closesocket(clientSocket); });
        }
    }
}