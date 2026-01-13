#ifndef HTTPS_PROXY_H
#define HTTPS_PROXY_H

#include "socket_util.h"
#include <stdint.h>

// 解析 CONNECT 请求，提取目标主机和端口
int https_parse_connect(const char* req_buf, int req_len, char* target_host, int host_len, uint16_t* target_port);

// 向客户端返回 200 Connection Established 响应
int https_send_200(SOCKET_T client_sock);

// 解析普通 HTTP 请求（GET/POST 等），提取目标 host 和 port
int http_parse_request(const char* req_buf, int req_len, char* target_host, int host_len, uint16_t* target_port);

#endif // HTTPS_PROXY_H
