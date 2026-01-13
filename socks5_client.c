#include "socks5_client.h"
#include "socket_util.h"

// ====================== 原有 IPv4 连接逻辑（保留，无需修改）======================
typedef struct {
    uint8_t ver;      // 协议版本 0x05
    uint8_t nmethods; // 支持的认证方法数量
    uint8_t methods;  // 认证方法（0x00 = 无认证）
} Socks5HandshakeReq;

typedef struct {
    uint8_t ver;     // 0x05
    uint8_t cmd;     // 0x01 = TCP 连接
    uint8_t rsv;     // 保留 0x00
    uint8_t atyp;    // 0x01 = IPv4
    uint32_t dst_ip; // 目标 IP 网络字节序
    uint16_t dst_port;// 目标端口网络字节序
} Socks5ConnectReq;

int socks5_connect(SOCKET_T socks5_sock, const char* target_ip, uint16_t target_port) {
    Socks5HandshakeReq handshake = {0x05, 0x01, 0x00};
    if (send(socks5_sock, (const char*)&handshake, sizeof(handshake), 0) <= 0) {
        perror("socks5 handshake send failed");
        return -1;
    }

    uint8_t handshake_resp[2];
    if (recv(socks5_sock, handshake_resp, sizeof(handshake_resp), 0) <= 0) {
        perror("socks5 handshake recv failed");
        return -1;
    }
    if (handshake_resp[0] != 0x05 || handshake_resp[1] != 0x00) {
        fprintf(stderr, "socks5 auth failed\n");
        return -1;
    }

    Socks5ConnectReq connect_req = {
        .ver = 0x05,
        .cmd = 0x01,
        .rsv = 0x00,
        .atyp = 0x01,
        .dst_ip = inet_addr(target_ip),
        .dst_port = htons(target_port)
    };
    if (send(socks5_sock, (const char*)&connect_req, sizeof(connect_req), 0) <= 0) {
        perror("socks5 connect send failed");
        return -1;
    }

    uint8_t connect_resp[10];
    if (recv(socks5_sock, connect_resp, sizeof(connect_resp), 0) <= 0) {
        perror("socks5 connect recv failed");
        return -1;
    }
    if (connect_resp[1] != 0x00) {
        fprintf(stderr, "socks5 connect target failed, code: %d\n", connect_resp[1]);
        return -1;
    }

    return 0;
}

// ====================== 新增：域名直接转发逻辑（ATYP=0x03）======================
int socks5_connect_domain(SOCKET_T socks5_sock, const char* target_domain, uint16_t target_port) {
    // 1. 第一步：Socks5 无认证握手（与 IPv4 模式完全一致）
    uint8_t handshake_req[] = {0x05, 0x01, 0x00}; // 简化：直接用数组代替结构体
    if (send(socks5_sock, (const char*)handshake_req, sizeof(handshake_req), 0) <= 0) {
        perror("socks5 domain handshake send failed");
        return -1;
    }

    // 接收握手响应
    uint8_t handshake_resp[2];
    if (recv(socks5_sock, handshake_resp, sizeof(handshake_resp), 0) <= 0) {
        perror("socks5 domain handshake recv failed");
        return -1;
    }
    if (handshake_resp[0] != 0x05 || handshake_resp[1] != 0x00) {
        fprintf(stderr, "socks5 domain auth failed (only no-auth supported)\n");
        return -1;
    }

    // 2. 第二步：构造域名模式连接请求（可变长度，需动态分配内存）
    int domain_len = strlen(target_domain);
    // 报文总长度：固定头部(5字节) + 域名长度(domain_len) + 端口(2字节)
    int req_total_len = 5 + domain_len + 2;
    uint8_t* connect_req = (uint8_t*)malloc(req_total_len);
    if (connect_req == NULL) {
        perror("socks5 domain req malloc failed");
        return -1;
    }

    // 填充固定头部字段
    connect_req[0] = 0x05; // ver：Socks5 协议版本
    connect_req[1] = 0x01; // cmd：TCP 连接请求
    connect_req[2] = 0x00; // rsv：保留字段，必须为 0
    connect_req[3] = 0x03; // atyp：域名类型（0x03）
    connect_req[4] = (uint8_t)domain_len; // 域名长度（1 字节，最大值 255）

    // 填充可变长度：域名内容
    memcpy(connect_req + 5, target_domain, domain_len);

    // 填充端口（网络字节序，放在域名后）
    uint16_t target_port_nbo = htons(target_port);
    memcpy(connect_req + 5 + domain_len, &target_port_nbo, 2);

    // 3. 第三步：发送域名连接请求
    if (send(socks5_sock, (const char*)connect_req, req_total_len, 0) <= 0) {
        perror("socks5 domain connect send failed");
        free(connect_req); // 内存释放：避免内存泄漏
        return -1;
    }
    free(connect_req); // 发送完成后释放内存

    // 4. 第四步：接收 Socks5 服务器连接响应
    uint8_t connect_resp[10]; // 响应固定 10 字节（无论哪种 ATYP）
    if (recv(socks5_sock, connect_resp, sizeof(connect_resp), 0) <= 0) {
        perror("socks5 domain connect recv failed");
        return -1;
    }

    // 验证响应结果：0x00 表示连接成功
    if (connect_resp[1] != 0x00) {
        fprintf(stderr, "socks5 domain connect target failed, code: %d\n", connect_resp[1]);
        return -1;
    }

    // 连接成功
    return 0;
}
