#pragma once
#include <stdbool.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "lwip/sockets.h"
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif

// The HTTP server is dual-stack when CONFIG_LWIP_IPV6 is enabled. An IPv4
// client can therefore have an IPv4-mapped IPv6 local socket address.
static inline bool setup_address_is_ap(const struct sockaddr_storage *address,
                                      socklen_t length)
{
    if (address->ss_family==AF_INET && length>=sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *v4=(const struct sockaddr_in *)address;
        return v4->sin_addr.s_addr==inet_addr("192.168.4.1");
    }
    if (address->ss_family==AF_INET6 && length>=sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *v6=(const struct sockaddr_in6 *)address;
        const unsigned char expected[16]={0,0,0,0,0,0,0,0,0,0,0xff,0xff,192,168,4,1};
        return !memcmp(&v6->sin6_addr,expected,sizeof expected);
    }
    return false;
}
