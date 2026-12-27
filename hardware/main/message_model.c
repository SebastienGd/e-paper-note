#include "message_model.h"
#include "note.h"
#include <string.h>

// A bounded parser for the two small versioned wire formats. Unknown fields,
// duplicate fields, excessive nesting and trailing bytes are rejected.
typedef struct { const char *p,*end; } reader_t;
static void ws(reader_t *r) { while (r->p<r->end && (*r->p==' ' || *r->p=='\n' || *r->p=='\r' || *r->p=='\t')) ++r->p; }
static bool take(reader_t *r,char c) { ws(r); if (r->p==r->end || *r->p!=c) return false; ++r->p; return true; }
static int hex(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}
static bool string(reader_t *r,char *out,size_t cap)
{
    if (!take(r,'"')) return false;
    size_t n=0;
    while (r->p<r->end) {
        unsigned c=(unsigned char)*r->p++;
        if (c=='"') { out[n]=0; return true; }
        if (c=='\\') {
            if (r->p==r->end) return false;
            c=(unsigned char)*r->p++;
            if (c=='u') {
                if (r->end-r->p<4) return false;
                c=0;
                for (int i=0;i<4;i++) { int h=hex(*r->p++); if (h<0) return false; c=c*16+h; }
            } else if (c!='"' && c!='\\' && c!='/') return false;
        }
        if (c<32 || c>126 || n+1>=cap) return false;
        out[n++]=(char)c;
    }
    return false;
}
static bool version(reader_t *r) { ws(r); if (r->p==r->end || *r->p++!='1') return false; return true; }
static bool finish(reader_t *r) { ws(r); return r->p==r->end; }
static bool optional_string(reader_t *r,char *out,size_t cap)
{
    ws(r);
    if (r->end-r->p>=4 && !memcmp(r->p,"null",4)) { r->p+=4; out[0]=0; return true; }
    return string(r,out,cap);
}
static bool date_valid(const char *date)
{
    if (!date[0]) return true;
    if (strnlen(date,11)!=10 || date[4]!='-' || date[7]!='-') return false;
    for (unsigned i=0;i<10;i++)
        if (i!=4 && i!=7 && (date[i]<'0' || date[i]>'9')) return false;
    unsigned year=(date[0]-'0')*1000+(date[1]-'0')*100+(date[2]-'0')*10+date[3]-'0';
    unsigned month=(date[5]-'0')*10+date[6]-'0',day=(date[8]-'0')*10+date[9]-'0';
    const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if (!year || month<1 || month>12) return false;
    unsigned max=days[month-1]+(month==2 && year%4==0 && (year%100!=0 || year%400==0));
    return day>=1 && day<=max;
}
static bool attribution_valid(const char *text,const char *author,const char *date)
{
    if (strnlen(author,MESSAGE_AUTHOR_LENGTH+1)>MESSAGE_AUTHOR_LENGTH || !date_valid(date)) return false;
    uint8_t frame[FRAME_BYTES];
    return render_quote(frame,text,author,date,false);
}
static bool text_valid(const char *text)
{
    size_t length=strnlen(text,MESSAGE_LENGTH+1);
    if (!length || length>MESSAGE_LENGTH) return false;
    bool ink=false;
    for (size_t i=0;i<length;i++) { if (text[i]<32 || text[i]>126) return false; if(text[i]!=' ') ink=true; }
    if (!ink) return false;
    uint8_t frame[FRAME_BYTES];
    return render(frame,text,false);
}

bool message_batch_valid(const message_batch_t *batch)
{
    if (batch->count>MESSAGE_MAX) return false;
    for (unsigned i=0;i<batch->count;i++) {
        if (!text_valid(batch->text[i]) || !attribution_valid(batch->text[i],batch->author[i],batch->date[i])) return false;
        for (unsigned j=0;j<i;j++) if (!strcmp(batch->text[i],batch->text[j])) return false;
    }
    return true;
}

bool message_parse_batch(const char *json,size_t size,message_batch_t *out)
{
    if (size>MESSAGE_JSON_MAX) return false;
    reader_t r={json,json+size};
    memset(out,0,sizeof *out);
    if (!take(&r,'{')) return false;
    unsigned seen=0;
    do {
        char key[16];
        if (!string(&r,key,sizeof key) || !take(&r,':')) return false;
        if (!strcmp(key,"version")) { if ((seen&1) || !version(&r)) return false; seen|=1; }
        else if (!strcmp(key,"messages")) {
            if ((seen&2) || !take(&r,'[')) return false;
            seen|=2;
            unsigned records=0;
            if (!take(&r,']')) {
                do {
                    if (++records>MESSAGE_MAX || !take(&r,'{')) return false;
                    char text[MESSAGE_LENGTH+1]={0},id[37],author[MESSAGE_AUTHOR_LENGTH+1]={0},date[11]={0};
                    unsigned fields=0;
                    do {
                        if (!string(&r,key,sizeof key) || !take(&r,':')) return false;
                        if (!strcmp(key,"content")) { if ((fields&1) || !string(&r,text,sizeof text)) return false; fields|=1; }
                        else if (!strcmp(key,"id")) { if ((fields&2) || !string(&r,id,sizeof id)) return false; fields|=2; }
                        else if (!strcmp(key,"author")) { if ((fields&4) || !optional_string(&r,author,sizeof author)) return false; fields|=4; }
                        else if (!strcmp(key,"quote_date")) { if ((fields&8) || !optional_string(&r,date,sizeof date)) return false; fields|=8; }
                        else return false;
                    } while (take(&r,','));
                    if ((fields&3)!=3 || !take(&r,'}') || !date_valid(date)) return false;
                    size_t start=0,end=strlen(text);
                    while (start<end && text[start]==' ') start++;
                    while (end>start && text[end-1]==' ') end--;
                    memmove(text,text+start,end-start);
                    text[end-start]=0;
                    bool duplicate=false;
                    for (unsigned i=0;i<out->count;i++) if (!strcmp(text,out->text[i])) duplicate=true;
                    // Invalid layout is excluded; an empty valid response clears old notes.
                    if (!duplicate && text_valid(text) && attribution_valid(text,author,date)) {
                        strcpy(out->text[out->count],text);
                        strcpy(out->author[out->count],author);
                        strcpy(out->date[out->count],date);
                        out->count++;
                    }
                } while (take(&r,','));
                if (!take(&r,']')) return false;
            }
        } else return false;
    } while (take(&r,','));
    return seen==3 && take(&r,'}') && finish(&r);
}

bool message_pairing_valid(const message_pairing_t *p)
{
    size_t n=strnlen(p->url,sizeof p->url);
    const char *suffix=".supabase.co";
    size_t suffix_len=strlen(suffix);
    if (n>=sizeof p->url || n<=8+suffix_len || strncmp(p->url,"https://",8) || strcmp(p->url+n-suffix_len,suffix)) return false;
    for (size_t i=8;i<n-suffix_len;i++) if (!((p->url[i]>='a' && p->url[i]<='z') || (p->url[i]>='0' && p->url[i]<='9'))) return false;
    n=strnlen(p->publishable_key,sizeof p->publishable_key);
    if (!n || n>=sizeof p->publishable_key) return false;
    // Only publishable keys belong in the device, never service-role or secret keys.
    if (strncmp(p->publishable_key,"sb_publishable_",15)) return false;
    for (size_t i=0;i<n;i++) {
        char c=p->publishable_key[i];
        if (!((c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') || c=='_' || c=='-')) return false;
    }
    if (strnlen(p->device_token,sizeof p->device_token)!=64) return false;
    for (unsigned i=0;i<64;i++) if (!((p->device_token[i]>='0' && p->device_token[i]<='9') || (p->device_token[i]>='a' && p->device_token[i]<='f'))) return false;
    return true;
}

bool message_parse_pairing(const char *json,size_t size,message_pairing_t *out)
{
    if (size>2048) return false;
    reader_t r={json,json+size};
    memset(out,0,sizeof *out);
    if (!take(&r,'{')) return false;
    unsigned seen=0;
    do {
        char key[24];
        if (!string(&r,key,sizeof key) || !take(&r,':')) return false;
        unsigned bit;
        if (!strcmp(key,"version")) { bit=1; if (!version(&r)) return false; }
        else if (!strcmp(key,"url")) { bit=2; if (!string(&r,out->url,sizeof out->url)) return false; }
        else if (!strcmp(key,"publishable_key")) { bit=4; if (!string(&r,out->publishable_key,sizeof out->publishable_key)) return false; }
        else if (!strcmp(key,"device_token")) { bit=8; if (!string(&r,out->device_token,sizeof out->device_token)) return false; }
        else return false;
        if (seen&bit) return false;
        seen|=bit;
    } while (take(&r,','));
    return seen==15 && take(&r,'}') && finish(&r) && message_pairing_valid(out);
}

void message_cycle_reset(const message_batch_t *batch,const char *current,uint64_t *seen)
{
    *seen=0;
    for (unsigned i=0;i<batch->count;i++)
        if (!strcmp(batch->text[i],current)) *seen|=UINT64_C(1)<<i;
}

unsigned message_choose(const message_batch_t *batch,const char *previous,uint64_t *seen,uint32_t random)
{
    if (!batch->count) { *seen=0; return 0; }
    uint64_t all=UINT64_MAX>>(64-batch->count);
    uint64_t available=all & ~*seen;
    if (!available) {
        *seen=0;
        available=all;
        if (batch->count>1) {
            for (unsigned i=0;i<batch->count;i++)
                if (!strcmp(batch->text[i],previous)) available&=~(UINT64_C(1)<<i);
        }
    }
    unsigned choices=0;
    for (unsigned i=0;i<batch->count;i++) if (available & (UINT64_C(1)<<i)) choices++;
    unsigned choice=random%choices;
    for (unsigned i=0;i<batch->count;i++) if ((available & (UINT64_C(1)<<i)) && choice--==0) {
        *seen|=UINT64_C(1)<<i;
        return i;
    }
    return 0;
}
