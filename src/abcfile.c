/*
 * Filename and file data conversion functions
 */

#include "abcfile.h"
#include "hostfile.h" /* For host_strip_path() */

#include <wchar.h>

/*
 * Host filenames are always UTF-8, whatever the C locale says.  (The
 * locale-dependent wctomb()/mbtowc() produced Latin-1 in the default "C"
 * locale, which e.g. macOS rejects as a filename, so names with
 * Swedish letters could neither be saved nor loaded.)
 */
static int utf8_put(char* dst, wchar_t wc)
{
    uint32_t c = (uint32_t)wc;

    if (c < 0x80) {
        dst[0] = c;
        return 1;
    } else if (c < 0x800) {
        dst[0] = 0xc0 | (c >> 6);
        dst[1] = 0x80 | (c & 0x3f);
        return 2;
    } else {
        dst[0] = 0xe0 | (c >> 12);
        dst[1] = 0x80 | ((c >> 6) & 0x3f);
        dst[2] = 0x80 | (c & 0x3f);
        return 3;
    }
}

/* Decode one character; returns bytes used, 0 at end of string.  A byte
   that is not valid UTF-8 is taken as a Latin-1 character by itself. */
static int utf8_get(wchar_t* wc, const char* s)
{
    const uint8_t* p = (const uint8_t*)s;

    if (!p[0])
        return 0;
    if (p[0] >= 0xc2 && p[0] <= 0xdf && (p[1] & 0xc0) == 0x80) {
        *wc = ((p[0] & 0x1f) << 6) | (p[1] & 0x3f);
        return 2;
    }
    if (p[0] >= 0xe0 && p[0] <= 0xef && (p[1] & 0xc0) == 0x80 &&
        (p[2] & 0xc0) == 0x80) {
        *wc = ((p[0] & 0x0f) << 12) | ((p[1] & 0x3f) << 6) | (p[2] & 0x3f);
        return 3;
    }
    *wc = p[0];
    return 1;
}

void unmangle_filename(char* dst, const char* src)
{
    static const wchar_t my_tolower[257] =
        L"\000\001\002\003\004\005\006\007\010\011\012\013\014\015\016\017"
        L"\020\021\022\023\024\025\026\027\030\031\032\033\034\035\036\037"
        L" !\"#¤%&'()*+,-./0123456789:;<=>?"
        L"éabcdefghijklmnopqrstuvwxyzäöåü_"
        L"éabcdefghijklmnopqrstuvwxyzäöåü\377"
        L"\200\201\202\203\204\205\206\207\210\211\212\213\214\215\216\217"
        L"\220\221\222\223\224\225\226\227\230\231\232\233\234\235\236\237"
        L"\240\241\242\243\244\245\246\247\250\251\252\253\254\255\256\257"
        L"\260\261\262\263\264\265\266\267\270\271\272\273\274\275\276\277"
        L"\300\301\302\303\304\305\306\307\310\311\312\313\314\315\316\317"
        L"\320\321\322\323\324\325\326\327\330\331\332\333\334\335\336\337"
        L"\340\341\342\343\344\345\346\347\350\351\352\353\354\355\356\357"
        L"\360\361\362\363\364\365\366\367\370\371\372\373\374\375\376\377";
    int i;

    for (i = 0; i < 8; i++) {
        if (*src != ' ')
            dst += utf8_put(dst, my_tolower[(unsigned char)*src]);
        src++;
    }

    if (memcmp(src, "   ", 3) && memcmp(src, "Ufd", 3)) {
        dst += utf8_put(dst, L'.');
        for (i = 0; i < 3; i++) {
            if (*src != ' ')
                dst += utf8_put(dst, my_tolower[(unsigned char)*src]);
            src++;
        }
    }

    *dst = '\0';
}

void mangle_filename(char* dst, const char* src)
{
    static const wchar_t srcset[] = L"0123456789_."
                                    L"ÉABCDEFGHIJKLMNOPQRSTUVWXYZÄÖÅÜÆØ"
                                    L"éabcdefghijklmnopqrstuvwxyzäöåüæø";
    static const char dstset[] = "0123456789_."
                                 "@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^[\\"
                                 "@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^[\\";
    char* d;
    const char* s;
    wchar_t sc;
    const wchar_t* scp;
    char dc;
    int n;

    /* Skip any path prefix */
    s = host_strip_path(src);

    memset(dst, ' ', 11);
    dst[11] = '\0';

    d = dst;
    while (d < dst + 11 && (n = utf8_get(&sc, s)) > 0) {
        s += n;

        if ((scp = wcschr(srcset, sc))) {
            dc = dstset[scp - srcset];
        } else {
            dc = '_';
        }

        if (dc == '.')
            d = dst + 8;
        else
            *d++ = dc;
    }
}

/*
 * Returns length for OK, 0 for failure
 */
int mangle_for_readdir(char* dst, const char* src)
{
    int n;
    const char* s;
    char* d;
    char mangle_buf[12], unmangle_buf[64];

    s = src;

    mangle_filename(mangle_buf, src);
    unmangle_filename(unmangle_buf, mangle_buf);

    if (strcmp(unmangle_buf, src))
        return 0; /* Not round-trippable */

    /* Compact to 8.3 notation */
    d = dst;
    s = mangle_buf;
    for (n = 0; n < 8; n++) {
        if (*s != ' ')
            *d++ = *s;
        s++;
    }
    if (memcmp(s, "   ", 3)) {
        *d++ = '.';
        for (n = 0; n < 3; n++) {
            if (*s != ' ')
                *d++ = *s;
            s++;
        }
    }
    *d = '\0';

    return d - dst;
}

/*
 * Check a memory-mapped file or memory buffer to see if it appears to
 * be a conventional text file, as opposed to a binary file or a text
 * file in ABC-binary format.  The heuristic used is that a file
 * that contains a NUL or ETX byte, or any byte with the high bit set
 * is assumed to be binary.
 *
 * Initialize a struct abcdata with the resulting information.
 * Returns the number of ABC blocks that this buffer will produce.
 */
unsigned int init_abcdata(struct abcdata* abc, const void* data, size_t len)
{
    const uint8_t* p = data;
    size_t left = len;
    size_t cc = 0;

    abc->data = data;
    abc->len = len;
    abc->is_text = false;
    abc->add_newline = false;

    cc = 0;
    while (left--) {
        uint8_t c = *p++;

        if (c >= 0x80 || c == 0 || c == 3) {
            /* Binary file */
            return (len + 252) / 253; /* Just the data */
        }
        cc += (c != '\r');
    }

    abc->is_text = true;
    /* BASIC ignores a last line without a newline */
    abc->add_newline = len && p[-1] != '\n';
    cc += abc->add_newline;
    return (cc + 251) / 252 + 1; /* Each block will need ETX + EOF block */
}

/*
 * Build an ABC data block from a memory buffer containing either
 * a binary file or a conventional text file in memory.
 * Return true if this is the final (EOF) block.
 */
bool get_abc_block(void* block, struct abcdata* abc)
{
    size_t l = abc->len;
    const uint8_t* p = abc->data;
    uint8_t* q = block;
    size_t ob;
    bool done;

    if (!abc->is_text) {
        /* It is a binary file */

        ob = l < 253 ? l : 253;

        memcpy(q, p, ob);
        p += ob;
        l -= ob;
        done = !l; /* If no more data this is the last block */
    } else {
        /* It is a text file */

        ob = 0;
        done = false;

        while (l && ob < 252) {
            uint8_t c = *p++;
            l--;

            /* Convert CR LF or LF -> CR */
            switch (c) {
            case '\r':
                break;
            case '\n':
                c = '\r';
            /* fall through */
            default:
                q[ob++] = c;
                break;
            }
        }

        if (!l && ob < 252 && abc->add_newline) {
            q[ob++] = '\r';
            abc->add_newline = false;
        }

        if (!ob) {
            /* This is apparently the EOF block */
            memset(q, 0, ob = 6);
            done = true;
        }

        q[ob++] = 0x03; /* ETX = end of block */
    }

    if (ob < 253)
        memset(q + ob, 0, 253 - ob);

    abc->data = p;
    abc->len = l;
    return done;
}
