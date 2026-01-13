#ifndef SOCKS5_CLIENT_H
#define SOCKS5_CLIENT_H

#include "socket_util.h"
#include <stdint.h>

// 连接远端 Socks5 服务器并请求目标地址（IPv4 无认证模式）
int socks5_connect(SOCKET_T socks5_sock, const char* target_ip, uint16_t target_port);

// 域名直接转发（核心，ATYP=0x03 模式）
int socks5_connect_domain(SOCKET_T socks5_sock, const char* target_domain, uint16_t target_port);

#endif // SOCKS5_CLIENT_H
