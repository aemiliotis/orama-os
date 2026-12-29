/* Small polled IPv4 stack: ARP, ICMP, UDP, DHCP, DNS and one TCP client connection.
   Addresses are kept in network byte order (first octet in the lowest byte). */
#ifndef NET_H
#define NET_H
#include <stdint.h>
#define IP4(a,b,c,d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)

int  nic_init(uint8_t mac[6]);                  /* provided by the driver */
void nic_send(const void *frame, int len);
int  nic_recv(void *frame, int cap);            /* 0 = nothing waiting */
int  nic_link(void);                            /* cable connected */

typedef struct {
    int present, configured;
    uint8_t mac[6];
    uint32_t ip, mask, gateway, dns;
    uint32_t rx, tx;
} NetInfo;
extern NetInfo net;

void net_start(void);
void net_poll(void);                            /* call often; never blocks */
void net_dhcp(void);
void net_ping(uint32_t ip);
int  net_ping_result(void);                     /* -1 waiting, -2 timeout, else ms */
void net_resolve(const char *name);
int  net_resolve_result(uint32_t *ip);          /* 0 waiting, 1 ok, -1 failed */
int  net_parse_ip(const char *s, uint32_t *ip);
void net_ip_str(uint32_t ip, char *out);        /* out: 16 bytes */

/* HTTP/1.0 GET, over TLS for https:// */
enum { H_IDLE, H_DNS, H_CONNECT, H_TLS, H_RECV, H_DONE, H_ERROR };
#define HTTP_MAX 393216
extern int http_state, http_len, http_status;
extern char http_buf[HTTP_MAX + 1];
extern const char *http_error, *http_body;
void http_get(const char *url);                 /* "http(s)://host[:port]/path" */
extern int http_secure;
/* POST over plain http; body must stay valid until the reply arrives */
void http_post(const char *url, const char *headers, const uint8_t *body, int len);
void http_cancel(void);
const char *http_header(const char *name);      /* value or 0 */
#endif
