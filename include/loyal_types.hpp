#pragma once
#include <string>
#include <map>
#include <vector>
#include <atomic>

namespace loyal
{
    struct RouteData
    {
        std::string cpp_code = "";
        bool is_easter_egg = false;
        std::string method = ""; // "GET" / "POST"，用于插件路由表展示
    };

    /* ---------------------------------------------------------------------
     * Blueprint (.loyalbp) AST
     *
     * A blueprint is parsed and validated before code generation.  Templates
     * are kept as a small list of text / interpolation / component nodes; they
     * are never interpreted at runtime and are emitted as C++17 functions.
     * ------------------------------------------------------------------- */
    enum class BlueprintNodeKind
    {
        Text,
        Var,       /* {{ name }}        escaped */
        Raw,       /* {{{ name }}}      raw */
        Slot,      /* {{ slot:name }}   layout only */
        Component  /* {{> name k="v" }} */
    };

    struct BlueprintNode
    {
        BlueprintNodeKind kind = BlueprintNodeKind::Text;
        std::string text;       /* literal text, variable name, slot name or component name */
        std::vector<std::pair<std::string, std::string>> args; /* component arguments */
        int line = 1;
        int column = 1;
    };

    struct BlueprintTemplate
    {
        std::vector<BlueprintNode> nodes;
        int line = 1;
        int column = 1;
    };

    struct BlueprintLayout
    {
        std::string name;
        BlueprintTemplate body;
        std::string file;
        int line = 1;
        int column = 1;
    };

    struct BlueprintView
    {
        std::string name;
        std::string layout; /* empty = no layout */
        BlueprintTemplate body;
        std::string file;
        int line = 1;
        int column = 1;
    };

    struct BlueprintComponent
    {
        std::string name;
        BlueprintTemplate body;
        std::string file;
        int line = 1;
        int column = 1;
    };

    struct BlueprintField
    {
        std::string name;
        std::string type;     /* ib / lib / fb / db / sb / lsb */
        std::string cpp_type; /* int16_t / int64_t / float / double / std::string / std::wstring */
    };

    struct BlueprintRoute
    {
        std::string method;    /* GET / POST (upper case) */
        std::string local_path;/* path before the blueprint mount prefix */
        std::string view;
        std::string class_name;
        std::string file;
        int line = 1;
        int column = 1;
    };

    struct BlueprintClass
    {
        std::string name;
        std::vector<BlueprintField> fields;
        std::vector<BlueprintRoute> routes;
        std::string file;
        int line = 1;
        int column = 1;
    };

    struct BlueprintDef
    {
        std::string name;
        std::string mount; /* normalized, "" or "/prefix" */
        std::string file;
        std::vector<BlueprintLayout> layouts;
        std::vector<BlueprintView> views;
        std::vector<BlueprintComponent> components;
        std::vector<BlueprintClass> classes;
        std::vector<BlueprintRoute> routes;
    };

    struct BlueprintProgram
    {
        std::vector<BlueprintLayout> layouts;
        std::vector<BlueprintView> views;
        std::vector<BlueprintComponent> components;
        std::vector<BlueprintClass> classes;
        std::vector<BlueprintRoute> routes;
    };

    struct BlueprintInclude
    {
        std::string path;
        int line = 1;
        int column = 1;
    };

    struct ParseResult
    {
        std::map<std::string, RouteData> routes;
        int server_port = -1;
        bool file_found = false;
        bool debug_mode = false;
        bool lpc_remote = false; /* loyal.debug.onlyport:off -> 允许非回环来源发 LPC（仍需 PIN） */
        std::string bind_addr = "127.0.0.1";
        // include path form plugin="路径"：按声明顺序、已去重的插件 DLL 路径（可为相对 .loyal 的路径）
        std::vector<std::string> plugins;
        // 顶层 _plu"命令"：启动后按出现顺序执行的插件快捷命令（原样保留，宿主不解释语义）
        std::vector<std::string> plugin_commands;
        // 顶层 include blueprint="..."：按声明顺序、已去重的蓝图文件（相对 .loyal）
        std::vector<BlueprintInclude> blueprint_includes;
        // 已解析并合并的蓝图程序（布局/视图/组件/类/控制器路由）
        BlueprintProgram blueprints;
        // 语法错误：非空时宿主拒绝构建/启动
        std::vector<std::string> errors;
    };

    struct RouteResult
    {
        std::string body;
        int status = 200;
        std::string redirect_url;
        std::string cookie_header;
        bool matched = false; /* 是否命中 .loyal 路由（供插件统计/面板区分静态与 404） */
    };

    inline std::atomic<bool> g_shutdown_flag{false};
    inline std::atomic<bool> g_reboot_flag{false};
    /* LPC 是否允许非回环来源（loyal.debug.onlyport:off），PIN 校验始终保留 */
    inline std::atomic<bool> g_lpc_remote{false};
    /* 发布/打包模式：禁用 LPC、/__loyal/plu 与调试面板采集，调试开关被强制关闭 */
    inline std::atomic<bool> g_release_mode{false};
}