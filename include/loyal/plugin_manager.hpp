#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
#include <atomic>
#include <chrono>
#include <thread>
#include <future>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iostream>
#include "loyal_types.hpp"
#include "loyal/plugin_api.hpp"

namespace loyal
{
    struct PluginSlot
    {
        std::string path;
        std::string name;
        std::string version;
        int type = LOYAL_PLUGIN_TYPE_MIDDLEWARE;
        HMODULE handle = nullptr;
        loyal_plugin_info_fn info_fn = nullptr;
        loyal_plugin_init_fn init_fn = nullptr;
        loyal_plugin_shutdown_fn shutdown_fn = nullptr;
        loyal_on_request_fn on_request = nullptr;
        loyal_on_response_fn on_response = nullptr;
        loyal_on_debug_event_fn on_debug_event = nullptr;
        loyal_plugin_on_command_fn on_command = nullptr;
        loyal_host_api_t host_api{};
        std::atomic<bool> disabled{false};
        /* 命令入口独占：防止同一插件的命令并发执行；超时后冻结该插件的命令入口 */
        std::atomic<bool> cmd_busy{false};
        std::atomic<bool> cmd_hung{false};
        bool initialized = false;
        class PluginManager *owner = nullptr;

        std::string type_name() const
        {
            switch (type)
            {
            case LOYAL_PLUGIN_TYPE_MIDDLEWARE:
                return "middleware";
            case LOYAL_PLUGIN_TYPE_DEBUGGER:
                return "debugger";
            case LOYAL_PLUGIN_TYPE_BACKEND:
                return "backend";
            default:
                return "unknown";
            }
        }
    };

    /* 当前线程正在执行的插件，用于把宿主回调（log / emit_debug_event）归属到插件 */
    inline thread_local PluginSlot *g_tls_plugin_slot = nullptr;
    /* 防止插件在 on_debug_event 里回灌事件造成递归 */
    inline thread_local int g_tls_debug_depth = 0;

    class PluginManager
    {
    public:
        PluginManager() : start_time_(std::chrono::steady_clock::now()) {}

        ~PluginManager() { shutdown_all(); }

        void set_disabled(bool v) { disabled_ = v; }
        bool is_disabled() const { return disabled_; }

        void set_scan_dir(const std::string &dir) { scan_dir_ = dir; }
        const std::string &configured_scan_dir() const { return scan_dir_; }

        void add_explicit_dll(const std::string &dll) { explicit_dlls_.push_back(dll); }

        /* .loyal 顶层 include path form plugin="..." 清单：非空即进入显式清单模式 */
        void set_manifest(const std::vector<std::string> &paths) { manifest_ = paths; }
        /* 相对路径的基准目录（.loyal 所在目录） */
        void set_manifest_base(const std::string &dir) { manifest_base_ = dir; }
        bool manifest_mode() const { return !manifest_.empty(); }

        /* --plugin-optional：显式声明失败降级为 Warning */
        void set_optional(bool v) { optional_ = v; }

        bool started() const { return started_; }
        size_t plugin_count() const { return plugins_.size(); }

        /*
         * 插件目录的候选列表（按优先级）：
         *   1. --plugin-dir 指定的目录
         *   2. <exe 目录>\Plugin
         *   3. <exe 目录>\..\Plugin       （exe 在 include\、插件在仓库根 Plugin\ 的布局）
         *   4. 工作目录 Plugin\
         * 只要插件只认 *.dll，是否信任某个 DLL 由使用者自行负责。
         */
        std::vector<std::string> scan_candidates() const
        {
            std::vector<std::string> out;
            if (!scan_dir_.empty())
            {
                out.push_back(std::filesystem::path(scan_dir_).lexically_normal().string());
                return out;
            }

            std::error_code ec;
            auto push = [&out](const std::filesystem::path &p)
            {
                const std::string s = p.lexically_normal().string();
                if (std::find(out.begin(), out.end(), s) == out.end())
                    out.push_back(s);
            };

            char exe_path[MAX_PATH] = {0};
            if (GetModuleFileNameA(nullptr, exe_path, MAX_PATH))
            {
                std::filesystem::path exe_dir = std::filesystem::path(exe_path).parent_path();
                push(exe_dir / "Plugin");
                push(exe_dir.parent_path() / "Plugin");
            }

            std::filesystem::path cwd = std::filesystem::current_path(ec);
            if (!ec)
                push(cwd / "Plugin");

            if (out.empty())
                out.push_back("Plugin");
            return out;
        }

        /* 解析默认扫描目录：候选中第一个真实存在的目录，都不存在时用第一个候选 */
        std::string resolved_scan_dir() const
        {
            const std::vector<std::string> cands = scan_candidates();
            std::error_code ec;
            for (const auto &c : cands)
            {
                if (std::filesystem::is_directory(c, ec))
                    return c;
            }
            return cands.front();
        }

        /*
         * 加载插件。返回 false 只发生在显式清单模式且未加 --plugin-optional：
         * 声明插件缺失/ABI 不匹配/init 失败/info.name 不匹配 -> Error，宿主必须拒绝启动。
         */
        bool start()
        {
            if (started_)
                return true;
            started_ = true;

            if (disabled_)
            {
                for (const auto &spec : manifest_)
                    log(1, "include path form plugin=\"" + spec + "\" skipped (--no-plugin)");
                return true;
            }

            if (!manifest_.empty())
                return start_manifest();

            start_auto_scan();
            return true;
        }

        /* 热重载时只校验不加载：运行期不再改写插件表 */
        void warn_unloaded_declarations(const std::vector<std::string> &decls)
        {
            if (disabled_ || decls.empty())
                return;
            for (const auto &spec : decls)
            {
                std::filesystem::path p;
                std::string why;
                if (!resolve_declared_path(spec, p, why))
                    continue; /* 文件的缺失/损坏在启动阶段已报过，热重载不重复 */
                const std::string key = path_key(p.string());
                bool loaded = false;
                for (const auto &slot : plugins_)
                {
                    if (path_key(slot->path) == key)
                    {
                        loaded = true;
                        break;
                    }
                }
                if (!loaded)
                    log(1, "include path form plugin=\"" + spec +
                               "\" is not loaded (declared during hot reload; restart Loyal to apply)");
            }
        }

        /* 逆序调用 shutdown 并释放 DLL 句柄；可重复调用 */
        void shutdown_all()
        {
            if (plugins_.empty())
            {
                started_ = false;
                return;
            }

            for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it)
            {
                PluginSlot &slot = **it;
                if (slot.initialized && slot.shutdown_fn)
                {
                    TlsScope scope(&slot);
                    try
                    {
                        slot.shutdown_fn();
                    }
                    catch (...)
                    {
                        log(1, "exception in shutdown of \"" + slot.name + "\"");
                    }
                    slot.initialized = false;
                }
                if (slot.handle)
                {
                    FreeLibrary(slot.handle);
                    slot.handle = nullptr;
                }
            }
            plugins_.clear();
            started_ = false;
        }

        /* ---- 请求/响应钩子：线程池并发调用，插件自行保证线程安全 ---- */

        void on_request(const std::string &method,
                        const std::string &target,
                        const std::string &client_ip = std::string(),
                        const std::string &http_version = std::string(),
                        const std::string &headers = std::string(),
                        const std::string &body = std::string(),
                        unsigned long long body_size = 0,
                        int body_truncated = 0)
        {
            if (plugins_.empty())
                return;

            /* 原样传给插件（含查询串），是否展示/记录由插件自己决定 */
            int has_query = (target.find('?') != std::string::npos) ? 1 : 0;
            std::string query;
            if (has_query)
                query = target.substr(target.find('?') + 1);

            loyal_request_info_t req{};
            req.method = method.c_str();
            req.path = target.c_str();
            req.has_query = has_query;
            req.query = query.c_str();
            req.client_ip = client_ip.c_str();
            req.http_version = http_version.c_str();
            req.headers = headers.c_str();
            req.header_bytes = (unsigned long long)headers.size();
            req.body = body.c_str();
            req.body_bytes = body_size ? body_size : (unsigned long long)body.size();
            req.body_truncated = body_truncated;

            for (auto &slot : plugins_)
            {
                if (slot->disabled.load() || !slot->on_request)
                    continue;
                TlsScope scope(slot.get());
                try
                {
                    slot->on_request(&req);
                }
                catch (...)
                {
                    disable_slot(*slot, "on_request");
                }
            }
        }

        void on_response(const std::string &method,
                         const std::string &target,
                         int status,
                         long long duration_us,
                         unsigned long long body_bytes,
                         const std::string &client_ip = std::string(),
                         const std::string &http_version = std::string(),
                         const std::string &req_headers = std::string(),
                         const std::string &req_body = std::string(),
                         unsigned long long req_body_size = 0,
                         int req_body_truncated = 0,
                         const std::string &res_headers = std::string(),
                         const std::string &res_body = std::string(),
                         int res_body_truncated = 0,
                         int matched = 0)
        {
            if (plugins_.empty())
                return;

            /* 原样传给插件（含查询串） */
            int has_query = (target.find('?') != std::string::npos) ? 1 : 0;
            std::string query;
            if (has_query)
                query = target.substr(target.find('?') + 1);

            loyal_request_info_t req{};
            req.method = method.c_str();
            req.path = target.c_str();
            req.has_query = has_query;
            req.query = query.c_str();
            req.client_ip = client_ip.c_str();
            req.http_version = http_version.c_str();
            req.headers = req_headers.c_str();
            req.header_bytes = (unsigned long long)req_headers.size();
            req.body = req_body.c_str();
            req.body_bytes = req_body_size ? req_body_size : (unsigned long long)req_body.size();
            req.body_truncated = req_body_truncated;

            loyal_response_info_t res{};
            res.status = status;
            res.body_bytes = body_bytes;
            res.duration_us = duration_us;
            res.headers = res_headers.c_str();
            res.body = res_body.c_str();
            res.body_truncated = res_body_truncated;
            res.matched = matched;

            for (auto &slot : plugins_)
            {
                if (slot->disabled.load() || !slot->on_response)
                    continue;
                TlsScope scope(slot.get());
                try
                {
                    slot->on_response(&req, &res);
                }
                catch (...)
                {
                    disable_slot(*slot, "on_response");
                }
            }
        }

        /* ---- 调试事件/宿主日志：统一加锁，串行化 ---- */

        void debug_event(int kind, const std::string &message)
        {
            if (plugins_.empty())
                return;
            if (g_tls_debug_depth > 0)
                return;

            std::lock_guard<std::recursive_mutex> lock(dispatch_mutex_);
            g_tls_debug_depth++;

            loyal_debug_event_t ev{};
            ev.kind = kind;
            ev.message = message.c_str();
            ev.uptime_ms = uptime_ms();

            for (auto &slot : plugins_)
            {
                if (slot->disabled.load() || !slot->on_debug_event)
                    continue;
                TlsScope scope(slot.get());
                try
                {
                    slot->on_debug_event(&ev);
                }
                catch (...)
                {
                    disable_slot(*slot, "on_debug_event");
                }
            }

            g_tls_debug_depth--;
        }

        void publish_routes(const std::map<std::string, RouteData> &routes)
        {
            if (plugins_.empty())
                return;

            std::string table;
            for (const auto &pair : routes)
            {
                std::string method = pair.second.method.empty() ? "GET" : pair.second.method;
                table += method + " " + pair.first + "\n";
            }
            if (!table.empty() && table.back() == '\n')
                table.pop_back();
            debug_event(LOYAL_DEBUG_ROUTES, table);
        }

        /* ---- 插件快捷命令（_plu）：按声明顺序分发，单插件超时/异常/越界只影响本次命令 ---- */

        struct PluginCommandResult
        {
            bool handled = false;
            std::string plugin;
            std::string text;
            std::string status; /* ok / error / timeout / overflow / busy / notfound */
            long long ms = 0;
        };

        bool has_command_plugins() const
        {
            for (const auto &slot : plugins_)
            {
                if (!slot->disabled.load() && slot->on_command)
                    return true;
            }
            return false;
        }

        PluginCommandResult dispatch_command(const std::string &cmd, int timeout_ms = 2000)
        {
            PluginCommandResult res;
            res.status = "notfound";
            const auto t0 = std::chrono::steady_clock::now();

            if (cmd.empty())
                return res;

            std::lock_guard<std::mutex> lock(cmd_mutex_);

            const size_t kBuf = 4096; /* 传给插件的可用缓冲区 */
            const char kGuard = (char)0xA5;

            for (auto &slot : plugins_)
            {
                if (slot->disabled.load() || !slot->on_command)
                    continue;
                if (slot->cmd_hung.load())
                {
                    res.status = "timeout";
                    res.plugin = slot->name;
                    res.text = "plugin command entry is suspended after a previous timeout";
                    continue;
                }
                if (slot->cmd_busy.exchange(true))
                    continue; /* 同一插件上一条命令还没结束，跳过 */

                struct CmdCtx
                {
                    std::string cmd;
                    std::vector<char> buf;
                    std::promise<int> promise;
                };
                auto ctx = std::make_shared<CmdCtx>();
                ctx->cmd = cmd;
                ctx->buf.assign(kBuf + 64, 0);
                for (size_t i = kBuf; i < ctx->buf.size(); ++i)
                    ctx->buf[i] = kGuard;

                std::future<int> fut = ctx->promise.get_future();
                PluginSlot *raw = slot.get();
                std::thread([raw, ctx, kBuf]()
                            {
                    int rc = -2;
                    TlsScope scope(raw); /* so g_api->log works on this worker thread */
                    try
                    {
                        rc = raw->on_command(ctx->cmd.c_str(), ctx->buf.data(), (unsigned int)kBuf);
                    }
                    catch (...)
                    {
                        rc = -2;
                    }
                    try { ctx->promise.set_value(rc); } catch (...) {}
                    raw->cmd_busy.store(false); })
                    .detach();

                if (fut.wait_for(std::chrono::milliseconds(timeout_ms <= 0 ? 2000 : timeout_ms)) !=
                    std::future_status::ready)
                {
                    slot->cmd_hung.store(true);
                    res.handled = true;
                    res.plugin = slot->name;
                    res.status = "timeout";
                    res.text = "plugin command timed out after " + std::to_string(timeout_ms) +
                               " ms; its command entry is now suspended";
                    res.ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count();
                    log(1, "plugin \"" + slot->name + "\" command timeout (" +
                               std::to_string(timeout_ms) + " ms); command entry suspended");
                    return res;
                }

                int rc = -2;
                try
                {
                    rc = fut.get();
                }
                catch (...)
                {
                    rc = -2;
                }

                bool guard_ok = true;
                for (size_t i = kBuf; i < ctx->buf.size(); ++i)
                {
                    if (ctx->buf[i] != kGuard)
                    {
                        guard_ok = false;
                        break;
                    }
                }

                ctx->buf[kBuf - 1] = '\0';
                std::string text(ctx->buf.data());

                if (!guard_ok)
                {
                    res.handled = true;
                    res.plugin = slot->name;
                    res.status = "overflow";
                    res.text = "plugin wrote past out_buf; result discarded";
                    res.ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count();
                    log(1, "plugin \"" + slot->name +
                               "\" wrote past out_buf in loyal_plugin_on_command; result dropped");
                    return res;
                }

                if (rc == 0)
                    continue; /* 不认识这条命令，继续问下一个插件 */

                res.handled = true;
                res.plugin = slot->name;
                res.text = text;
                res.status = (rc > 0) ? "ok" : "error";
                res.ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
                return res;
            }

            res.ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - t0)
                         .count();
            return res;
        }

        void log(int level, const std::string &message)
        {
            std::lock_guard<std::recursive_mutex> lock(dispatch_mutex_);
            const char *tag = (level >= 2) ? "error: " : (level == 1 ? "warning: " : "");
            std::cout << "[Plugin] " << tag << message << std::endl;
        }

    private:
        struct TlsScope
        {
            PluginSlot *prev;
            explicit TlsScope(PluginSlot *slot) : prev(g_tls_plugin_slot)
            {
                g_tls_plugin_slot = slot;
            }
            ~TlsScope() { g_tls_plugin_slot = prev; }
        };

        PluginSlot *find_by_name(const std::string &name) const
        {
            for (const auto &slot : plugins_)
            {
                if (slot->name == name)
                    return slot.get();
            }
            return nullptr;
        }

        static void host_log_thunk(int level, const char *message)
        {
            PluginSlot *slot = g_tls_plugin_slot;
            if (!slot || !slot->owner)
                return;
            slot->owner->log(level, "[" + slot->name + "] " + (message ? message : ""));
        }

        static void host_debug_thunk(int kind, const char *message)
        {
            PluginSlot *slot = g_tls_plugin_slot;
            if (!slot || !slot->owner)
                return;
            slot->owner->debug_event(kind, message ? message : "");
        }

        void log_info(const std::string &msg) { log(0, msg); }
        void log_warn(const std::string &msg) { log(1, msg); }
        void log_error(const std::string &msg) { log(2, msg); }

        void disable_slot(PluginSlot &slot, const char *where)
        {
            if (slot.disabled.exchange(true))
                return;
            log(1, "plugin \"" + slot.name + "\" disabled after throwing in " + where +
                       " (server keeps running)");
        }

        long long uptime_ms() const
        {
            using namespace std::chrono;
            return duration_cast<milliseconds>(steady_clock::now() - start_time_).count();
        }

        /* 显式清单模式下的失败处理：默认 Error 并阻止启动，--plugin-optional 降级为 Warning */
        bool manifest_failure(const std::string &spec, const std::string &reason)
        {
            if (optional_)
            {
                log_warn("include path form plugin=\"" + spec + "\" failed: " + reason +
                         " (--plugin-optional: continuing)");
                return true;
            }
            log_error("include path form plugin=\"" + spec + "\" failed: " + reason);
            return false;
        }

        /* 声明路径解析：绝对路径直接用；相对路径先按 .loyal 目录，再按工作目录 */
        bool resolve_declared_path(const std::string &spec, std::filesystem::path &out,
                                   std::string &why) const
        {
            std::error_code ec;
            std::filesystem::path given(spec);
            std::vector<std::filesystem::path> tries;

            if (given.is_absolute())
            {
                tries.push_back(given);
            }
            else
            {
                if (!manifest_base_.empty())
                    tries.push_back(std::filesystem::path(manifest_base_) / given);
                tries.push_back(std::filesystem::absolute(given, ec));
            }

            for (const auto &candidate : tries)
            {
                if (candidate.empty())
                    continue;
                if (std::filesystem::is_regular_file(candidate, ec))
                {
                    out = candidate;
                    return true;
                }
            }

            std::string where;
            for (const auto &candidate : tries)
            {
                if (candidate.empty() || !std::filesystem::is_regular_file(candidate, ec))
                {
                    const std::string text = candidate.lexically_normal().string();
                    if (text.empty() || where.find(text) != std::string::npos)
                        continue;
                    if (!where.empty())
                        where += "; ";
                    where += text;
                }
            }
            why = "plugin file not found (resolved: " + (where.empty() ? spec : where) + ")";
            return false;
        }

        static std::string path_key(const std::string &path)
        {
            std::string key = std::filesystem::path(path).lexically_normal().string();
            for (auto &c : key)
            {
                if (c == '/')
                    c = '\\';
                else
                    c = (char)std::tolower((unsigned char)c);
            }
            return key;
        }

        bool start_manifest()
        {
            const std::vector<std::string> cands = scan_candidates();
            std::vector<std::string> seen_paths;

            for (const auto &spec : manifest_)
            {
                std::filesystem::path p;
                std::string why_not;
                if (!resolve_declared_path(spec, p, why_not))
                {
                    if (!manifest_failure(spec, why_not))
                        return false;
                    continue;
                }

                /* 同一 DLL 被两种写法声明时只加载一次 */
                const std::string key = path_key(p.string());
                if (std::find(seen_paths.begin(), seen_paths.end(), key) != seen_paths.end())
                {
                    log(1, "include path form plugin=\"" + spec +
                               "\" points to an already declared DLL; skipped");
                    continue;
                }
                seen_paths.push_back(key);

                std::string err;
                if (!load_one(p, err))
                {
                    if (!manifest_failure(spec, err))
                        return false;
                }
            }

            /* --plugin 显式指定的 DLL 作为额外项加载（失败只警告） */
            for (const auto &spec : explicit_dlls_)
            {
                std::filesystem::path p(spec);
                std::error_code ec;
                if (!std::filesystem::exists(p, ec))
                {
                    for (const auto &d : cands)
                    {
                        std::filesystem::path alt = std::filesystem::path(d) / spec;
                        if (std::filesystem::exists(alt, ec))
                        {
                            p = alt;
                            break;
                        }
                    }
                }
                if (!std::filesystem::exists(p, ec))
                {
                    log_warn("plugin file not found: " + spec + " (skipped)");
                    continue;
                }
                std::string err;
                if (!load_one(p, err))
                    log_warn(err + "; skipped");
            }

            log_summary();
            return true;
        }

        void start_auto_scan()
        {
            const std::vector<std::string> cands = scan_candidates();

            if (!explicit_dlls_.empty())
            {
                /* --plugin <dll>：只加载显式指定的插件（先按原样，再依次在各候选目录下查找） */
                for (const auto &spec : explicit_dlls_)
                {
                    std::filesystem::path p(spec);
                    std::error_code ec;
                    if (!std::filesystem::exists(p, ec))
                    {
                        for (const auto &d : cands)
                        {
                            std::filesystem::path alt = std::filesystem::path(d) / spec;
                            if (std::filesystem::exists(alt, ec))
                            {
                                p = alt;
                                break;
                            }
                        }
                    }
                    if (!std::filesystem::exists(p, ec))
                    {
                        log_warn("plugin file not found: " + spec + " (skipped)");
                        continue;
                    }
                    std::string err;
                    if (!load_one(p, err))
                        log_warn(err + "; skipped");
                }
            }
            else
            {
                /* 默认：只扫描 *.dll，按候选目录顺序取第一个"确实有 dll"的目录 */
                std::error_code ec;
                std::vector<std::filesystem::path> found;
                for (const auto &d : cands)
                {
                    if (!std::filesystem::is_directory(d, ec))
                        continue;
                    for (const auto &entry : std::filesystem::directory_iterator(d, ec))
                    {
                        if (!entry.is_regular_file(ec))
                            continue;
                        std::string ext = entry.path().extension().string();
                        std::transform(ext.begin(), ext.end(), ext.begin(),
                                       [](unsigned char c)
                                       { return (char)std::tolower(c); });
                        if (ext == ".dll")
                            found.push_back(entry.path());
                    }
                    if (!found.empty())
                        break;
                }
                std::sort(found.begin(), found.end());

                /* x64 / x86 两份同名插件同时存在时，只加载与宿主位数匹配的那一份 */
                std::vector<std::string> host_bases;
                for (const auto &p : found)
                {
                    if (!machine_matches_host(pe_machine_of(p)))
                        continue;
                    std::string base = strip_arch_suffix(p.stem().string());
                    for (auto &c : base)
                        c = (char)std::tolower((unsigned char)c);
                    host_bases.push_back(base);
                }

                for (const auto &p : found)
                {
                    if (!machine_matches_host(pe_machine_of(p)))
                    {
                        std::string base = strip_arch_suffix(p.stem().string());
                        for (auto &c : base)
                            c = (char)std::tolower((unsigned char)c);
                        if (std::find(host_bases.begin(), host_bases.end(), base) != host_bases.end())
                            continue; /* 同名的适配版本会被加载，这一份直接忽略 */
                    }
                    std::string err;
                    if (!load_one(p, err))
                        log_warn(err + "; skipped");
                }
            }

            log_summary();
        }

        void log_summary()
        {
            if (plugins_.empty())
                return;
            std::string summary;
            for (const auto &slot : plugins_)
            {
                if (!summary.empty())
                    summary += ", ";
                summary += slot->name;
            }
            log_info("loaded " + std::to_string(plugins_.size()) + " plugin(s): " + summary);
        }

        /* 读 PE 头判断 DLL 的机器类型；返回 0 表示不是有效 PE */
        static unsigned short pe_machine_of(const std::filesystem::path &file)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                return 0;
            unsigned char buf[64] = {0};
            in.read((char *)buf, sizeof(buf));
            if (in.gcount() < 64)
                return 0;
            if (buf[0] != 'M' || buf[1] != 'Z')
                return 0;
            long pe_off = (long)((unsigned int)buf[0x3C] | ((unsigned int)buf[0x3D] << 8) |
                                 ((unsigned int)buf[0x3E] << 16) | ((unsigned int)buf[0x3F] << 24));
            if (pe_off <= 0)
                return 0;
            in.seekg(pe_off, std::ios::beg);
            unsigned char sig[6] = {0};
            in.read((char *)sig, sizeof(sig));
            if (in.gcount() < 6)
                return 0;
            if (sig[0] != 'P' || sig[1] != 'E' || sig[2] != 0 || sig[3] != 0)
                return 0;
            return (unsigned short)((unsigned int)sig[4] | ((unsigned int)sig[5] << 8));
        }

        static const char *machine_name(unsigned short machine)
        {
            switch (machine)
            {
            case 0x014c:
                return "32-bit (x86)";
            case 0x8664:
                return "64-bit (x64)";
            case 0xaa64:
                return "64-bit (ARM64)";
            default:
                return "unknown architecture";
            }
        }

        /* 宿主进程自身的位数 */
        static bool host_is_64bit() { return sizeof(void *) == 8; }

        /*
         * 加载前先看 PE 头：位数不一致时直接给出可读错误，而不是等 LoadLibraryA
         * 返回 Win32 error 193（ERROR_BAD_EXE_FORMAT）让人猜。
         */
        bool arch_preflight(const std::filesystem::path &file, std::string &err) const
        {
            const std::string file_name = file.filename().string();
            const unsigned short machine = pe_machine_of(file);
            if (machine == 0)
            {
                err = "\"" + file_name + "\" is not a valid PE image (no MZ/PE header)";
                return false;
            }
            if (machine != 0x014c && machine != 0x8664 && machine != 0xaa64)
            {
                err = "\"" + file_name + "\" targets an unsupported architecture (" +
                      machine_name(machine) + ")";
                return false;
            }
            const bool dll64 = (machine != 0x014c);
            const bool host64 = host_is_64bit();
            if (dll64 != host64)
            {
                err = "\"" + file_name + "\" is a " + std::string(machine_name(machine)) +
                      " DLL but this Loyal.exe is " +
                      (host64 ? "64-bit (x64)" : "32-bit (x86)") +
                      " - rebuild the plugin with the same target as the host "
                      "(vcvars64 for x64, vcvars32 for x86)";
                return false;
            }
            return true;
        }

        /* 去掉文件名里的架构后缀：name_x86 / name_x64 / name.x86 / name.x64 */
        static std::string strip_arch_suffix(const std::string &stem)
        {
            std::string lower = stem;
            for (auto &c : lower)
                c = (char)std::tolower((unsigned char)c);
            static const char *tags[] = {"_x86", "_x64", ".x86", ".x64", "-x86", "-x64"};
            for (const char *tag : tags)
            {
                const size_t n = std::strlen(tag);
                if (lower.size() > n && lower.compare(lower.size() - n, n, tag) == 0)
                    return stem.substr(0, stem.size() - n);
            }
            return stem;
        }

        static bool machine_matches_host(unsigned short machine)
        {
            if (machine == 0)
                return false;
            return (machine != 0x014c) == host_is_64bit();
        }

        /*
         * 同一插件允许同时放 x64 / x86 两份：找不到位数匹配的那一份时，
         * 自动在同目录找 <base>_x64.dll / <base>_x86.dll（或 .x64 / .x86 写法）。
         */
        static bool find_arch_variant(const std::filesystem::path &declared,
                                      std::filesystem::path &out)
        {
            std::error_code ec;
            const std::filesystem::path dir = declared.parent_path();
            const std::string stem = declared.stem().string();
            const std::string base = strip_arch_suffix(stem);
            if (base.empty())
                return false;

            const char *tags[] = {"_x64", ".x64", "_x86", ".x86"};
            for (const char *tag : tags)
            {
                const bool tag64 = (std::strcmp(tag, "_x64") == 0 || std::strcmp(tag, ".x64") == 0);
                if (tag64 != host_is_64bit())
                    continue;
                std::filesystem::path candidate = dir / (base + tag + ".dll");
                if (!std::filesystem::is_regular_file(candidate, ec))
                    continue;
                if (!machine_matches_host(pe_machine_of(candidate)))
                    continue;
                out = candidate;
                return true;
            }

            /* 声明名本身带架构后缀、而同目录只有不带后缀的那一份时也接受 */
            if (base != stem)
            {
                std::filesystem::path candidate = dir / (base + ".dll");
                if (std::filesystem::is_regular_file(candidate, ec) &&
                    machine_matches_host(pe_machine_of(candidate)))
                {
                    out = candidate;
                    return true;
                }
            }
            return false;
        }

        bool load_one(const std::filesystem::path &file, std::string &err)
        {
            std::error_code ec;
            std::filesystem::path abs_path = std::filesystem::absolute(file, ec);
            if (ec)
                abs_path = file;
            std::string file_name = file.filename().string();

            /* 插件只支持 .dll；其它扩展名一律拒绝（DLL 的来源与信任由使用者负责） */
            {
                std::string ext = file.extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(),
                               [](unsigned char c)
                               { return (char)std::tolower(c); });
                if (ext != ".dll")
                {
                    err = "\"" + file_name + "\" is not a .dll file (only .dll plugins are supported)";
                    return false;
                }
            }

            /*
             * 架构预检：先看 PE 头，位数不符时优先换用同目录的匹配版本
             * （devpanel.dll 是 x64 而宿主是 x86 时自动用 devpanel_x86.dll），
             * 都没有匹配版本才报错——不会再落到 Win32 error 193。
             */
            std::string arch_err;
            if (!arch_preflight(abs_path, arch_err))
            {
                std::filesystem::path variant;
                if (find_arch_variant(abs_path, variant))
                {
                    log(1, "architecture fallback: \"" + file_name + "\" is " +
                               machine_name(pe_machine_of(abs_path)) + ", host is " +
                               (host_is_64bit() ? "64-bit (x64)" : "32-bit (x86)") +
                               "; using \"" + variant.filename().string() + "\"");
                    abs_path = variant;
                    file_name = variant.filename().string();
                }
                else
                {
                    err = arch_err + " - and no matching-architecture build was found "
                                     "(use Plugin\\build_plugins.bat, it produces both)";
                    return false;
                }
            }

            const std::string full_path = abs_path.string();

            HMODULE h = LoadLibraryA(full_path.c_str());
            if (!h)
            {
                const DWORD load_err = GetLastError();
                err = "failed to load \"" + file_name + "\" (Win32 error " +
                      std::to_string((int)load_err) + ")";
                if (load_err == 193 /* ERROR_BAD_EXE_FORMAT */)
                    err += " - the DLL is not a valid Win32 module for this process";
                else if (load_err == 126 /* ERROR_MOD_NOT_FOUND */)
                    err += " - a dependency DLL is missing";
                return false;
            }

            auto slot = std::make_unique<PluginSlot>();
            slot->owner = this;
            slot->path = full_path;
            slot->handle = h;
            slot->info_fn = (loyal_plugin_info_fn)GetProcAddress(h, "loyal_plugin_info");
            slot->init_fn = (loyal_plugin_init_fn)GetProcAddress(h, "loyal_plugin_init");
            slot->shutdown_fn = (loyal_plugin_shutdown_fn)GetProcAddress(h, "loyal_plugin_shutdown");

            if (!slot->info_fn || !slot->init_fn || !slot->shutdown_fn)
            {
                err = "\"" + file_name +
                      "\" is missing required exports "
                      "(loyal_plugin_info/loyal_plugin_init/loyal_plugin_shutdown)";
                FreeLibrary(h);
                return false;
            }

            const loyal_plugin_info_t *info = nullptr;
            try
            {
                info = slot->info_fn();
            }
            catch (...)
            {
                info = nullptr;
            }

            if (!info)
            {
                err = "\"" + file_name + "\" returned a null loyal_plugin_info";
                FreeLibrary(h);
                return false;
            }

            if (info->abi_version != LOYAL_PLUGIN_ABI_VERSION)
            {
                err = "\"" + file_name + "\" ABI mismatch (plugin " +
                      std::to_string(info->abi_version) + ", host " +
                      std::to_string(LOYAL_PLUGIN_ABI_VERSION) + ")";
                FreeLibrary(h);
                return false;
            }

            if (!info->name || !*info->name)
            {
                err = "\"" + file_name + "\" declares an empty plugin name";
                FreeLibrary(h);
                return false;
            }

            if (info->type < LOYAL_PLUGIN_TYPE_MIDDLEWARE || info->type > LOYAL_PLUGIN_TYPE_BACKEND)
            {
                err = "\"" + file_name + "\" declares unknown plugin type " +
                      std::to_string(info->type);
                FreeLibrary(h);
                return false;
            }

            if (find_by_name(info->name))
            {
                err = "duplicate plugin name \"" + std::string(info->name) + "\" from \"" +
                      file_name + "\"";
                FreeLibrary(h);
                return false;
            }

            slot->name = info->name;
            slot->version = info->version ? info->version : "0.0.0";
            slot->type = info->type;
            slot->on_request = (loyal_on_request_fn)GetProcAddress(h, "on_request");
            slot->on_response = (loyal_on_response_fn)GetProcAddress(h, "on_response");
            slot->on_debug_event = (loyal_on_debug_event_fn)GetProcAddress(h, "on_debug_event");
            slot->on_command =
                (loyal_plugin_on_command_fn)GetProcAddress(h, "loyal_plugin_on_command");

            slot->host_api.abi_version = LOYAL_PLUGIN_ABI_VERSION;
            slot->host_api.log = &PluginManager::host_log_thunk;
            slot->host_api.emit_debug_event = &PluginManager::host_debug_thunk;
            slot->host_api.reserved[0] = slot.get();

            int rc = 0;
            {
                TlsScope scope(slot.get());
                try
                {
                    rc = slot->init_fn(&slot->host_api);
                }
                catch (...)
                {
                    rc = -1;
                    log_warn("\"" + std::string(slot->name) + "\" threw inside loyal_plugin_init");
                }
            }

            if (rc != 0)
            {
                err = "\"" + std::string(slot->name) + "\" init returned " + std::to_string(rc);
                FreeLibrary(h);
                return false;
            }
            slot->initialized = true;

            log_info("loaded " + slot->type_name() + " \"" + slot->name + "\" v" + slot->version +
                     " (" + file_name + ")");

            if (slot->type == LOYAL_PLUGIN_TYPE_BACKEND)
            {
                log_warn("backend \"" + slot->name +
                         "\" runs its own endpoint; ABI 2 has no backend takeover yet, default HTTP "
                         "backend is unchanged");
            }

            plugins_.push_back(std::move(slot));
            return true;
        }

        std::vector<std::unique_ptr<PluginSlot>> plugins_;
        std::vector<std::string> manifest_;
        std::string manifest_base_;
        std::vector<std::string> explicit_dlls_;
        std::string scan_dir_;
        bool disabled_ = false;
        bool optional_ = false;
        bool started_ = false;
        std::recursive_mutex dispatch_mutex_;
        std::mutex cmd_mutex_; /* 插件命令串行分发：一次只处理一条 _plu 命令 */
        std::chrono::steady_clock::time_point start_time_;
    };
}
