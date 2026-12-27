#include "setup_protocol.h"
#include <string.h>

static int hex(char c)
{
    if (c >= '0' && c <= '9') return c-'0';
    if (c >= 'a' && c <= 'f') return c-'a'+10;
    if (c >= 'A' && c <= 'F') return c-'A'+10;
    return -1;
}

static bool decode(const char *src, size_t n, char *dst, size_t cap)
{
    size_t out = 0;
    for (size_t i=0; i<n; ++i) {
        unsigned char c = src[i];
        if (c == '+') c = ' ';
        else if (c == '%') {
            if (i+2 >= n || hex(src[i+1]) < 0 || hex(src[i+2]) < 0) return false;
            c = hex(src[i+1])*16 + hex(src[i+2]);
            i += 2;
        }
        if (!c || c < 32 || c == 127 || out+1 >= cap) return false;
        dst[out++] = c;
    }
    dst[out] = 0;
    return true;
}

bool setup_parse_form(const char *body, size_t len, const char *token,
                      wifi_credentials_t *credentials)
{
    wifi_credentials_t result = {0};
    char supplied[33] = {0};
    unsigned seen = 0;
    for (size_t pos=0; pos<len;) {
        size_t end=pos, eq=pos;
        while (end<len && body[end]!='&') ++end;
        while (eq<end && body[eq]!='=') ++eq;
        if (eq==end) return false;
        char key[16];
        if (!decode(body+pos, eq-pos, key, sizeof key)) return false;
        unsigned bit;
        char *dst;
        size_t cap;
        if (!strcmp(key,"ssid")) { bit=1; dst=result.ssid; cap=sizeof result.ssid; }
        else if (!strcmp(key,"password")) { bit=2; dst=result.password; cap=sizeof result.password; }
        else if (!strcmp(key,"token")) { bit=4; dst=supplied; cap=sizeof supplied; }
        else return false;
        if ((seen & bit) || !decode(body+eq+1,end-eq-1,dst,cap)) return false;
        seen |= bit;
        pos=end+1;
    }
    size_t passlen=strlen(result.password);
    if (seen!=7 || !result.ssid[0] || strcmp(token,supplied)) return false;
    if (passlen && passlen<8) return false;
    if (passlen==64) {
        for (size_t i=0;i<64;++i) if (hex(result.password[i])<0) return false;
    }
    *credentials=result;
    return true;
}

size_t setup_dns_reply(uint8_t *p, size_t n, size_t cap)
{
    // One uncompressed IN question. Never follow attacker-controlled pointers.
    if (n<17 || n>cap || (p[2]&0xf8) || p[4]!=0 || p[5]!=1) return 0;
    size_t off=12, name_bytes=0;
    while (off<n && p[off]) {
        unsigned label=p[off++];
        if (label>63 || off+label>=n || (name_bytes+=label+1)>253) return 0;
        off+=label;
    }
    if (off+5>n) return 0;
    ++off;
    unsigned type=(p[off]<<8)|p[off+1];
    if (p[off+2]!=0 || p[off+3]!=1) return 0;
    off+=4;
    bool answer=type==1;
    if (answer && off+16>cap) return 0;
    p[2]=0x80|(p[2]&1); p[3]=0x80;
    p[6]=0; p[7]=answer; memset(p+8,0,4);
    if (answer) {
        const uint8_t a[]={0xc0,0x0c,0,1,0,1,0,0,0,0,0,4,192,168,4,1};
        memcpy(p+off,a,sizeof a);
        off+=sizeof a;
    }
    return off;
}
