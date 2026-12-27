#include "note.h"
#include "font.h"
#include <string.h>

static void dot(uint8_t *buf, int x, int y, bool flip)
{
    if (x<0 || x>=250 || y<0 || y>=122) return;
    if (flip) { x=249-x; y=121-y; }
    // Landscape columns follow RAM rows; reversing only x mirrors the image.
    buf[16*x+y/8] |= 0x80 >> (y%8);
}

static int small_width(const char *text)
{
    int width=0;
    for (;*text;text++) {
        if (*text<32 || *text>126) return -1;
        width+=(font[*text-32].width*2+2)/3;
    }
    return width;
}

static void small_text(uint8_t *buf,const char *text,int width,int top,bool flip)
{
    int x=(250-width)/2;
    for (;*text;text++) {
        unsigned k=*text-32;
        for (int r=0;r<21;r++)
            for (int c=0;c<24;c++)
                if (font[k].rows[r] & (1u<<c))
                    dot(buf,x+(c*2)/3-1,top+(r*2)/3,flip);
        x+=(font[k].width*2+2)/3;
    }
}

bool render_quote(uint8_t *buf, const char *p, const char *author, const char *date, bool flip)
{
    struct line { const char *start, *end; int width; } lines[4];
    int n=0;
    memset(buf,0,FRAME_BYTES);
    while (*p) {
        while (*p==' ') ++p;
        if (!*p) break;
        if (n==4) return false;
        const char *start=p, *gap=NULL;
        int width=0, before_gap=0;
        while (*p && *p!='\n') {
            if (*p<32 || *p>126) return false;
            int w=font[*p-32].width;
            if (*p==' ') { gap=p; before_gap=width; }
            if (width+w>232) {
                if (gap) { p=gap; width=before_gap; }
                break;
            }
            width+=w;
            ++p;
        }
        lines[n++]=(struct line){start,p,width};
        if (*p=='\n') ++p;
    }
    if (!n) return false;
    int author_width=small_width(author),date_width=small_width(date);
    if (author_width<0 || author_width>232 || date_width<0 || date_width>232) return false;
    int metadata=(*author?14:0)+(*date?14:0);
    int top=(122-n*21-metadata-(metadata?6:0))/2;
    for (int i=0;i<n;i++) {
        int x=(250-lines[i].width)/2;
        for (const char *s=lines[i].start;s<lines[i].end;s++) {
            unsigned k=*s-32;
            for (int r=0;r<21;r++)
                for (int c=0;c<24;c++)
                    if (font[k].rows[r] & (1u<<c)) {
                        dot(buf,x+c-2,top+21*i+r,flip);
                        // Thicken the serif strokes by one pixel for clearer
                        // black text, keeping the existing wrapping metrics.
                        dot(buf,x+c-1,top+21*i+r,flip);
                    }
            x+=font[k].width;
        }
    }
    int footer=top+n*21+6;
    if (*author) { small_text(buf,author,author_width,footer,flip); footer+=14; }
    if (*date) small_text(buf,date,date_width,footer,flip);
    return true;
}

bool render(uint8_t *buf,const char *text,bool flip)
{
    return render_quote(buf,text,"","",flip);
}
