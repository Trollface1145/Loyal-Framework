#pragma once
/*
 * Loyal Plugin ABI - version 2
 * ============================
 *
 * 宿主（loyal.exe）通过 LoadLibraryA/GetProcAddress 加载 Plugin\*.dll，
 * 所有跨边界的数据都是纯 C 结构体 + const char*，不传递 STL 或 C++ 对象，
 * 因此插件只依赖 Windows API 和本头文件，零第三方依赖。
 *
 * 必需导出（缺少任意一个 -> 插件被跳过并警告）：
 *   const loyal_plugin_info_t* loyal_plugin_info(void);
 *   int  loyal_plugin_init(const loyal_host_api_t* host);   // 0 = 成功
 *   void loyal_plugin_shutdown(void);
 *
 * 可选钩子（存在才会被调用）：
 *   void on_request(const loyal_request_info_t* req);
 *   void on_response(const loyal_request_info_t* req, const loyal_response_info_t* res);
 *   void on_debug_event(const loyal_debug_event_t* ev);
 *   int  loyal_plugin_on_command(const char* cmd, char* out_buf, unsigned int out_size);
 *
 * 插件快捷命令（_plu）约定：
 *   - 命令由宿主解析 _plu"..."（或 POST /__loyal/plu 的原文）后，按插件声明顺序
 *     依次调用 loyal_plugin_on_command，宿主不解释命令语义。
 *   - 返回值：0 = 不认识、继续问下一个插件；>0 = 已处理（out_buf 里是结果）；
 *     <0 = 已识别但执行失败（out_buf 里是错误说明）。
 *   - out_buf 由宿主提供，插件必须用 '\0' 结尾且绝不越过 out_size（含结尾）；
 *     越界会被宿主检测并丢弃该次结果。
 *   - 宿主给每次调用设置超时（默认 2 秒）；超时只会让本次命令失败并冻结该插件的
 *     命令入口，不会阻塞主服务，也不会影响其它插件。
 *   - 宿主只传命令文本，绝不传 Debugger PIN、Cookie、请求头或请求体；命令结果
 *     会写入宿主审计日志（来源 IP、插件名、命令、结果）。
 *   - 命令可能来自 .loyal 顶层 `_plu"..."`、LPC 调试命令或调试面板；任何副作用
 *     （改配置、重绑端口、执行 shell 等）由插件开发者负责，Loyal 不承担安全风险。
 *
 * 线程约定：
 *   - on_request/on_response 会被宿主线程池并发调用，插件必须线程安全。
 *   - on_debug_event 与宿主日志由宿主加锁串行化调用。
 *   - 插件导出函数内部必须自行 try/catch，不允许异常穿透到宿主；
 *     宿主侧同样有 try/catch，抛异常的插件只会被禁用，不会拖垮服务。
 *
 * 数据约定（ABI 2 起为原始数据，不做脱敏）：
 *   - req->path 是原始请求目标（路径 + 查询串），req->query 是 '?' 之后的原文。
 *   - req->headers 是原始请求头（CRLF 分隔，不含请求行），req->body 是请求体。
 *   - res->headers / res->body 是宿主实际发出的响应头与响应体。
 *   - 大体积内容可能被截断：*_truncated = 1 且 *_bytes 为真实长度。
 *   - 所有指针只在本次回调期间有效，需要长期保存的插件必须自行拷贝。
 *   - 宿主不会把 Debugger PIN 当作事件字段传给插件（LPC 事件只有状态码），
 *     但如果客户端自己在请求头/表单里带了 PIN，原始抓包会如实包含它；
 *     插件必须自行决定是否展示，默认只建议在回环地址下查看。
 */

#ifdef __cplusplus
extern "C"
{
#endif

/* 宿主与插件握手用的 ABI 版本，任何不匹配的插件都会被跳过 */
#define LOYAL_PLUGIN_ABI_VERSION 2

    typedef enum loyal_plugin_type_t
    {
        LOYAL_PLUGIN_TYPE_MIDDLEWARE = 0, /* 请求/响应观察或加工 */
        LOYAL_PLUGIN_TYPE_DEBUGGER = 1,   /* 路由表、请求、热重载事件面板 */
        LOYAL_PLUGIN_TYPE_BACKEND = 2     /* 预留：接替内置 HTTP 后端 */
    } loyal_plugin_type_t;

    typedef enum loyal_debug_kind_t
    {
        LOYAL_DEBUG_SERVER_START = 1,/* message = "listening on host:port (debug on|off)" */
        LOYAL_DEBUG_SERVER_STOP = 2,
        LOYAL_DEBUG_ROUTES = 3,      /* message = 每行 "METHOD /path" 的路由表 */
        LOYAL_DEBUG_ROUTE_RELOAD = 4,/* 热重载成功/失败 */
        LOYAL_DEBUG_REQUEST = 5,     /* 预留：宿主当前不主动推送逐请求事件 */
        LOYAL_DEBUG_LPC = 6,         /* 只有状态码，没有 PIN/命令原文 */
        LOYAL_DEBUG_PLUGIN = 7       /* 插件生命周期 */
    } loyal_debug_kind_t;

    typedef struct loyal_plugin_info_t
    {
        unsigned int abi_version; /* 必须等于 LOYAL_PLUGIN_ABI_VERSION */
        const char *name;         /* 唯一名称，日志/去重与面板展示用它 */
        const char *version;      /* 插件自身版本，例如 "1.0.0" */
        int type;                 /* loyal_plugin_type_t */
    } loyal_plugin_info_t;

    typedef struct loyal_request_info_t
    {
        const char *method;          /* "GET" / "POST" */
        const char *path;            /* 原始请求目标：路径 + 查询串（如 /search?q=dog） */
        int has_query;               /* 带 "?..." 时为 1 */
        const char *query;           /* '?' 之后的原文；无查询串时为空串 */
        const char *client_ip;       /* 对端 IPv4 文本 */
        const char *http_version;    /* 例如 "HTTP/1.1" */
        const char *headers;         /* 原始请求头文本（CRLF 分隔，不含请求行） */
        unsigned long long header_bytes;
        const char *body;            /* 请求体（可能被截断） */
        unsigned long long body_bytes;   /* 真实请求体长度 */
        int body_truncated;              /* 1 = body 只是前缀 */
    } loyal_request_info_t;

    typedef struct loyal_response_info_t
    {
        int status;                      /* 最终状态码（重定向为 302） */
        unsigned long long body_bytes;   /* 响应体真实字节数 */
        long long duration_us;           /* 宿主测得的请求耗时（微秒） */
        const char *headers;             /* 宿主实际写出的响应头文本（CRLF 分隔） */
        const char *body;                /* 响应体（可能被截断） */
        int body_truncated;              /* 1 = body 只是前缀 */
        int matched;                     /* 1 = 命中了 .loyal 路由，0 = 静态文件/404/LPC */
    } loyal_response_info_t;

    typedef struct loyal_debug_event_t
    {
        int kind;           /* loyal_debug_kind_t */
        const char *message;/* 事件文本，宿主所有，回调期间有效 */
        long long uptime_ms;/* 宿主启动至今的毫秒数 */
    } loyal_debug_event_t;

    typedef void (*loyal_on_request_fn)(const loyal_request_info_t *req);
    typedef void (*loyal_on_response_fn)(const loyal_request_info_t *req,
                                         const loyal_response_info_t *res);
    typedef void (*loyal_on_debug_event_fn)(const loyal_debug_event_t *ev);

    /*
     * 插件快捷命令入口（ABI 2 的可选导出，缺少时该插件不参与命令分发）：
     *   cmd      : 宿主已去掉 _plu"..." 包装的命令文本，只读，回调期间有效
     *   out_buf  : 宿主提供的输出缓冲区，插件可写；必须 '\0' 结尾
     *   out_size : out_buf 的总字节数（含结尾 '\0'），插件不得越界
     * 返回 0 = 未处理（继续下一个插件），>0 = 已处理，<0 = 处理失败。
     */
    typedef int (*loyal_plugin_on_command_fn)(const char *cmd, char *out_buf,
                                              unsigned int out_size);

    /* 宿主提供的服务，插件可在 init 时保存指针（生命周期 = 插件生命周期） */
    typedef void (*loyal_host_log_fn)(int level, const char *message); /* 0=info 1=warn 2=error */
    typedef void (*loyal_host_debug_fn)(int kind, const char *message);

    typedef struct loyal_host_api_t
    {
        unsigned int abi_version;
        loyal_host_log_fn log;                 /* 宿主串行化输出，带插件名前缀 */
        loyal_host_debug_fn emit_debug_event;  /* 插件可以往调试总线推事件 */
        void *reserved[4];                     /* 宿主私有，插件不得读写 */
    } loyal_host_api_t;

    typedef const loyal_plugin_info_t *(*loyal_plugin_info_fn)(void);
    typedef int (*loyal_plugin_init_fn)(const loyal_host_api_t *host);
    typedef void (*loyal_plugin_shutdown_fn)(void);

    /*
     * 预留（ABI 2 不调用）：
     *   backend 类型插件将来通过 loyal_plugin_backend_attach 接管 HTTP 后端，
     *   当前只完成加载/记录，默认 HTTP 行为保持不变。
     */

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
/* 导出宏：extern "C" + dllexport，示例插件直接使用 */
#define LOYAL_PLUGIN_EXPORT extern "C" __declspec(dllexport)

/* 导出函数体异常护栏：插件内部异常不得穿透到宿主 */
#define LOYAL_PLUGIN_BEGIN try {
#define LOYAL_PLUGIN_END \
    }                    \
    catch (...)          \
    {                    \
    }
#define LOYAL_PLUGIN_END_RETURN(value) \
    }                                  \
    catch (...)                        \
    {                                  \
        return value;                  \
    }
#endif
