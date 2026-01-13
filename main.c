#include "socket_util.h"
#include "socks5_client.h"
#include "https_proxy.h"

// ===================== 全局配置 =====================
#define SOCKS5_SERVER_IP "127.0.0.1"
#define SOCKS5_SERVER_PORT 1080
#define LISTEN_PORT 8888
#define MAX_CONNS 1024
#define BUF_SIZE 4096

// ===================== 全局连接管理 =====================
typedef enum {
    CONN_STATE_NEW,
    CONN_STATE_SOCKS5_OK,
    CONN_STATE_CLOSED
} ConnState;

typedef struct {
    SOCKET_T client_sock;
    SOCKET_T socks5_sock;
    ConnState state;
    char req_buf[1024];
    int req_buf_len;
} ProxyConn;

ProxyConn g_conn_list[MAX_CONNS];
int g_max_conn_fd = 0;

// ===================== 连接列表辅助函数 =====================
// 初始化连接列表
void init_conn_list() {
    for (int i = 0; i < MAX_CONNS; i++) {
        g_conn_list[i].client_sock = INVALID_SOCKET;
        g_conn_list[i].socks5_sock = INVALID_SOCKET;
        g_conn_list[i].state = CONN_STATE_CLOSED;
        g_conn_list[i].req_buf_len = 0;
        memset(g_conn_list[i].req_buf, 0, sizeof(g_conn_list[i].req_buf));
    }
    g_max_conn_fd = 0;
}

// 查找空闲连接槽位
int find_free_conn_slot() {
    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conn_list[i].state == CONN_STATE_CLOSED) {
            return i;
        }
    }
    return -1;
}

// 添加新客户端连接到列表
int add_new_client_conn(SOCKET_T client_sock) {
    int slot = find_free_conn_slot();
    if (slot == -1) return -1;

    g_conn_list[slot].client_sock = client_sock;
    g_conn_list[slot].socks5_sock = INVALID_SOCKET;
    g_conn_list[slot].state = CONN_STATE_NEW;
    g_conn_list[slot].req_buf_len = 0;
    memset(g_conn_list[slot].req_buf, 0, sizeof(g_conn_list[slot].req_buf));

    // 更新最大套接字句柄
    #ifdef _WIN32
    // Windows 套接字句柄可能超过 int，需强制转换
    g_max_conn_fd = (int)max((SOCKET_T)g_max_conn_fd, client_sock);
    #else
    g_max_conn_fd = max(g_max_conn_fd, (int)client_sock);
    #endif

    return slot;
}

// 从套接字查找对应的连接槽位
int find_conn_slot_by_sock(SOCKET_T sock) {
    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conn_list[i].client_sock == sock || g_conn_list[i].socks5_sock == sock) {
            return i;
        }
    }
    return -1;
}

// 关闭并清理连接
void close_conn_slot(int slot) {
    if (slot < 0 || slot >= MAX_CONNS) return;

    if (g_conn_list[slot].client_sock != INVALID_SOCKET) {
        CLOSE_SOCKET(g_conn_list[slot].client_sock);
    }
    if (g_conn_list[slot].socks5_sock != INVALID_SOCKET) {
        CLOSE_SOCKET(g_conn_list[slot].socks5_sock);
    }

    g_conn_list[slot].client_sock = INVALID_SOCKET;
    g_conn_list[slot].socks5_sock = INVALID_SOCKET;
    g_conn_list[slot].state = CONN_STATE_CLOSED;
    g_conn_list[slot].req_buf_len = 0;
    memset(g_conn_list[slot].req_buf, 0, sizeof(g_conn_list[slot].req_buf));

    // 重新计算最大套接字句柄（可选，优化性能）
    if (g_max_conn_fd == (int)g_conn_list[slot].client_sock || g_max_conn_fd == (int)g_conn_list[slot].socks5_sock) {
        g_max_conn_fd = 0;
        for (int i = 0; i < MAX_CONNS; i++) {
            if (g_conn_list[i].state != CONN_STATE_CLOSED) {
                #ifdef _WIN32
                g_max_conn_fd = (int)max((SOCKET_T)g_max_conn_fd, g_conn_list[i].client_sock);
                g_max_conn_fd = (int)max((SOCKET_T)g_max_conn_fd, g_conn_list[i].socks5_sock);
                #else
                g_max_conn_fd = max(g_max_conn_fd, (int)g_conn_list[i].client_sock);
                g_max_conn_fd = max(g_max_conn_fd, (int)g_conn_list[i].socks5_sock);
                #endif
            }
        }
    }
}

// ===================== 核心：处理客户端请求（解析 + 建立 Socks5 连接） =====================
int handle_client_request(int slot) {
    ProxyConn* conn = &g_conn_list[slot];
    if (conn->req_buf_len == 0) return -1;

    // 解析请求（区分 HTTP/HTTPS）
    char target_addr[256];
    uint16_t target_port;
    int is_https = 0;

    if (https_parse_connect(conn->req_buf, conn->req_buf_len, target_addr, sizeof(target_addr), &target_port) == 0) {
        is_https = 1;
        printf("[并发连接] 解析到 HTTPS 请求：%s:%d\n", target_addr, target_port);
    } else if (http_parse_request(conn->req_buf, conn->req_buf_len, target_addr, sizeof(target_addr), &target_port) == 0) {
        is_https = 0;
        printf("[并发连接] 解析到 HTTP 请求：%s:%d\n", target_addr, target_port);
    } else {
        fprintf(stderr, u8"[并发连接] 无效请求，关闭连接\n");
        return -1;
    }

    // 连接 Socks5 服务器
    SOCKET_T socks5_sock = tcp_socket_create();
    if (socks5_sock == INVALID_SOCKET) {
        fprintf(stderr, u8"[并发连接] 创建 Socks5 套接字失败\n");
        return -1;
    }

    struct sockaddr_in socks5_addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = inet_addr(SOCKS5_SERVER_IP),
        .sin_port = htons(SOCKS5_SERVER_PORT)
    };

    if (connect(socks5_sock, (struct sockaddr*)&socks5_addr, sizeof(socks5_addr)) != 0) {
        perror(u8"[并发连接] 连接 Socks5 服务器失败\n");
        CLOSE_SOCKET(socks5_sock);
        return -1;
    }

    // Socks5 域名直接转发（建立与目标服务器的连接）
    if (socks5_connect_domain(socks5_sock, target_addr, target_port) != 0) {
        fprintf(stderr, u8"[并发连接] Socks5 域名转发失败\n");
        CLOSE_SOCKET(socks5_sock);
        return -1;
    }

    // HTTPS 需返回 200 响应，建立隧道
    if (is_https) {
        https_send_200(conn->client_sock);
        printf(u8"[并发连接] HTTPS 隧道建立完成\n");
    } else {
        // HTTP 直接转发原始请求到目标服务器
        send(socks5_sock, (const char*)conn->req_buf, conn->req_buf_len, 0);
        printf(u8"[并发连接] HTTP 明文请求转发完成\n");
    }

    // 更新连接状态和 Socks5 套接字
    conn->socks5_sock = socks5_sock;
    conn->state = CONN_STATE_SOCKS5_OK;

    // 更新最大套接字句柄
    #ifdef _WIN32
    g_max_conn_fd = (int)max((SOCKET_T)g_max_conn_fd, socks5_sock);
    #else
    g_max_conn_fd = max(g_max_conn_fd, (int)socks5_sock);
    #endif

    return 0;
}

// ===================== 核心：数据转发（基于事件触发） =====================
int forward_data(SOCKET_T src_sock, SOCKET_T dst_sock) {
    char buf[BUF_SIZE];
    int recv_len = recv(src_sock, buf, BUF_SIZE, 0);

    if (recv_len <= 0) {
        // 连接关闭或出错
        return -1;
    }

    // 转发数据到目标套接字
    int send_len = send(dst_sock, (const char*)buf, recv_len, 0);
    if (send_len <= 0) {
        return -1;
    }

    // printf(u8"[并发转发] 数据转发：%d 字节（%d → %d）\n", send_len, (int)src_sock, (int)dst_sock);
    return 0;
}

// ===================== 主函数：IO 多路复用（select）核心循环 =====================
int main() {
    // ===================== 初始化 =====================
    #ifdef _WIN32
    // Windows 初始化 Winsock
    if (winsock_init() != 0) {
        fprintf(stderr, "winsock init failed\n");
        return 1;
    }

    // 自动配置控制台 UTF-8
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    // 设置控制台字体
    HANDLE hConsoleOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hConsoleOutput == INVALID_HANDLE_VALUE) return 1;

    CONSOLE_FONT_INFOEX font_info = {0};
    font_info.cbSize = sizeof(CONSOLE_FONT_INFOEX);
    if (!GetCurrentConsoleFontEx(hConsoleOutput, FALSE, &font_info)) return 1;

    wcscpy_s(font_info.FaceName, LF_FACESIZE, L"Consolas");
    font_info.dwFontSize.X = 12;
    font_info.dwFontSize.Y = 24;
    font_info.FontWeight = FW_NORMAL;
    SetCurrentConsoleFontEx(hConsoleOutput, FALSE, &font_info);
    #endif

    // 初始化连接列表
    init_conn_list();

    // 创建监听套接字
    SOCKET_T listen_sock = tcp_socket_create();
    if (listen_sock == INVALID_SOCKET) {
        #ifdef _WIN32
        WSACleanup();
        #endif
        return 1;
    }

    // 设置套接字可重用
    socket_set_reuseaddr(listen_sock);

    // 绑定端口
    struct sockaddr_in listen_addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = INADDR_ANY,
        .sin_port = htons(LISTEN_PORT)
    };

    if (bind(listen_sock, (struct sockaddr*)&listen_addr, sizeof(listen_addr)) != 0) {
        perror("bind failed");
        CLOSE_SOCKET(listen_sock);
        #ifdef _WIN32
        WSACleanup();
        #endif
        return 1;
    }

    // 开始监听
    if (listen(listen_sock, SOMAXCONN) != 0) {
        perror("listen failed");
        CLOSE_SOCKET(listen_sock);
        #ifdef _WIN32
        WSACleanup();
        #endif
        return 1;
    }

    printf(u8"[IO 多路复用] Socks5 to HTTP/HTTPS proxy listening on :%d（最大并发 %d 连接）\n", LISTEN_PORT, MAX_CONNS);
    g_max_conn_fd = (int)listen_sock;

    // ===================== IO 多路复用核心循环 =====================
    fd_set read_fds;
    struct timeval tv = {5, 0}; // 超时时间 5 秒（可选，避免永久阻塞）

    while (1) {
        // 1. 初始化读事件集合
        FD_ZERO(&read_fds);
        FD_SET(listen_sock, &read_fds); // 添加监听套接字

        // 2. 添加所有有效连接的套接字到读事件集合
        for (int i = 0; i < MAX_CONNS; i++) {
            if (g_conn_list[i].state != CONN_STATE_CLOSED) {
                if (g_conn_list[i].client_sock != INVALID_SOCKET) {
                    FD_SET(g_conn_list[i].client_sock, &read_fds);
                }
                if (g_conn_list[i].socks5_sock != INVALID_SOCKET) {
                    FD_SET(g_conn_list[i].socks5_sock, &read_fds);
                }
            }
        }

        // 3. 调用 select 监听可读事件（阻塞等待）
        int ret = select(g_max_conn_fd + 1, &read_fds, NULL, NULL, &tv);
        if (ret < 0) {
            perror("select failed");
            break;
        } else if (ret == 0) {
            // 超时，继续循环（无需处理）
            continue;
        }

        // 4. 处理触发可读事件的套接字
        // 先处理监听套接字（新客户端连接）
        if (FD_ISSET(listen_sock, &read_fds)) {
            struct sockaddr_in client_addr;
            socklen_t client_addr_len = sizeof(client_addr);
            SOCKET_T client_sock = accept(listen_sock, (struct sockaddr*)&client_addr, &client_addr_len);

            if (client_sock != INVALID_SOCKET) {
                printf(u8"\n[并发连接] 新客户端接入：%s:%d（套接字 %d）\n", inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port), (int)client_sock);

                // 添加新连接到列表
                int slot = add_new_client_conn(client_sock);
                if (slot == -1) {
                    fprintf(stderr, u8"[并发连接] 连接列表已满，拒绝新连接\n");
                    CLOSE_SOCKET(client_sock);
                }
            }

            // 从事件集合中清除监听套接字（避免重复处理）
            FD_CLR(listen_sock, &read_fds);
        }

        // 处理已连接套接字（数据转发/请求解析）
        for (int i = 0; i < MAX_CONNS; i++) {
            ProxyConn* conn = &g_conn_list[i];
            if (conn->state == CONN_STATE_CLOSED) continue;

            // 处理客户端套接字的可读事件
            if (conn->client_sock != INVALID_SOCKET && FD_ISSET(conn->client_sock, &read_fds)) {
                if (conn->state == CONN_STATE_NEW) {
                    // 新连接：读取客户端请求（未解析）
                    int recv_len = recv(conn->client_sock, conn->req_buf + conn->req_buf_len, sizeof(conn->req_buf) - conn->req_buf_len - 1, 0);

                    if (recv_len <= 0) {
                        // 连接关闭或出错
                        printf(u8"[并发连接] 客户端套接字 %d 关闭\n", (int)conn->client_sock);
                        close_conn_slot(i);
                        continue;
                    }

                    // 更新请求缓冲区长度
                    conn->req_buf_len += recv_len;
                    conn->req_buf[conn->req_buf_len] = '\0';

                    // 尝试解析请求（完整请求已接收）
                    if (strstr(conn->req_buf, "\r\n\r\n") != NULL) {
                        if (handle_client_request(i) != 0) {
                            close_conn_slot(i);
                        }
                    }
                } else if (conn->state == CONN_STATE_SOCKS5_OK) {
                    // 已建立 Socks5 连接：转发客户端数据到 Socks5 服务器
                    if (forward_data(conn->client_sock, conn->socks5_sock) != 0) {
                        printf(u8"[并发连接] 客户端 → Socks5 转发失败，关闭连接\n");
                        close_conn_slot(i);
                    }
                }

                FD_CLR(conn->client_sock, &read_fds);
            }

            // 处理 Socks5 套接字的可读事件
            if (conn->socks5_sock != INVALID_SOCKET && FD_ISSET(conn->socks5_sock, &read_fds)) {
                if (conn->state == CONN_STATE_SOCKS5_OK) {
                    // 转发 Socks5 服务器数据到客户端
                    if (forward_data(conn->socks5_sock, conn->client_sock) != 0) {
                        printf(u8"[并发连接] Socks5 → 客户端 转发失败，关闭连接\n");
                        close_conn_slot(i);
                    }
                }

                FD_CLR(conn->socks5_sock, &read_fds);
            }
        }
    }

    // ===================== 清理资源 =====================
    CLOSE_SOCKET(listen_sock);
    for (int i = 0; i < MAX_CONNS; i++) {
        close_conn_slot(i);
    }

    #ifdef _WIN32
    WSACleanup();
    #endif

    return 0;
}
