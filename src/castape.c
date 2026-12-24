/*
 * castape.c - assemble decoded cassette blocks into host files
 * (see castape.h for the behaviour)
 */
#include "castape.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_BLOCKS 4096
#define DATA_LEN 253
#define ABC_NAME_CHARS 8

struct tfile
{
    struct tfile* next;     /* list of finished files, newest first */
    uint8_t abcname[11];    /* as on tape, e.g. "GAOL    BAC" */
    char prevname[64];      /* leftover: name of the file it followed */
    char name[64];          /* output name; "" until first written */
    char written[1024];     /* path last written; "" if none */
    double t;
    int cap;
    uint8_t* data;
    bool* have;
    int maxblk, minblk, last;
    int* bad;               /* block numbers of unreadable blocks (-1: unknown) */
    unsigned nbad, badcap;
    bool leftover;          /* not part of a named file */
    bool noname;            /* leftover because no filename block was seen */
    bool readonly;          /* complete file found on disk: never rewritten */
    struct tfile* target;   /* finished copy this file is currently merged into */
};

struct castape
{
    char outdir[1024];
    bool overwrite;
    castape_report_fn fn;
    void* ctx;
    struct tfile* files; /* finished files, newest first */
    struct tfile* cur;   /* file being received */
};

/* --- per-file block storage ----------------------------------------- */

static struct tfile* tf_new(double t)
{
    struct tfile* f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    f->t = t;
    f->maxblk = f->last = -1;
    f->minblk = MAX_BLOCKS;
    return f;
}

static void tf_free(struct tfile* f)
{
    if (!f)
        return;
    free(f->data);
    free(f->have);
    free(f->bad);
    free(f);
}

static bool tf_has(const struct tfile* f, int n)
{
    return f && n >= 0 && n < f->cap && f->have[n];
}

static const uint8_t* tf_get(const struct tfile* f, int n)
{
    return f->data + (size_t)n * DATA_LEN;
}

static bool tf_put(struct tfile* f, int n, const uint8_t* data)
{
    if (n >= f->cap) {
        int cap = f->cap ? f->cap : 16;
        while (cap <= n)
            cap *= 2;
        uint8_t* d = realloc(f->data, (size_t)cap * DATA_LEN);
        if (!d)
            return false;
        f->data = d;
        bool* h = realloc(f->have, cap * sizeof *h);
        if (!h)
            return false;
        f->have = h;
        memset(h + f->cap, 0, (cap - f->cap) * sizeof *h);
        f->cap = cap;
    }
    if (!f->have[n]) {
        memcpy(f->data + (size_t)n * DATA_LEN, data, DATA_LEN);
        f->have[n] = true;
    }
    if (n > f->maxblk)
        f->maxblk = n;
    if (n < f->minblk)
        f->minblk = n;
    return true;
}

static void tf_add_bad(struct tfile* f, int n)
{
    if (f->nbad == f->badcap) {
        unsigned cap = f->badcap ? f->badcap * 2 : 8;
        int* b = realloc(f->bad, cap * sizeof *b);
        if (!b)
            return;
        f->bad = b;
        f->badcap = cap;
    }
    f->bad[f->nbad++] = n;
}

/* Two copies are compatible if every block they both have is identical */
static bool compatible(const struct tfile* a, const struct tfile* b)
{
    int top = a->maxblk < b->maxblk ? a->maxblk : b->maxblk;
    for (int n = 0; n <= top; n++)
        if (tf_has(a, n) && tf_has(b, n) && memcmp(tf_get(a, n), tf_get(b, n), DATA_LEN))
            return false;
    return true;
}

/* --- union of a file and (optionally) a second pass over it ----------- */

static bool u_has(const struct tfile* a, const struct tfile* b, int n)
{
    return tf_has(a, n) || tf_has(b, n);
}

static const uint8_t* u_get(const struct tfile* a, const struct tfile* b, int n)
{
    return tf_has(a, n) ? tf_get(a, n) : tf_has(b, n) ? tf_get(b, n) : NULL;
}

static bool is_text(const uint8_t* data)
{
    int p = -1;
    for (int i = 0; i < DATA_LEN; i++)
        if (data[i] == 0x03) {
            p = i;
            break;
        }
    if (p < 1)
        return false;
    for (int i = 0; i < p; i++) {
        uint8_t c = data[i];
        if (c != '\r' && c != '\n' && c != '\t' && (c < 0x20 || c > 0x7e))
            return false;
    }
    for (int i = p + 1; i < DATA_LEN; i++)
        if (data[i])
            return false;
    return true;
}

struct ustats
{
    int maxblk;
    unsigned missing;
    unsigned bad;
    bool text;
    bool partial;
    char holes[128]; /* " 1 2 7..." */
};

static unsigned count_bad(const struct tfile* f, const struct tfile* a, const struct tfile* b)
{
    unsigned n = 0;
    for (unsigned i = 0; f && i < f->nbad; i++)
        if (!u_has(a, b, f->bad[i]))
            n++;
    return n;
}

static void ustats(const struct tfile* a, const struct tfile* b, struct ustats* s)
{
    memset(s, 0, sizeof *s);
    s->maxblk = a->maxblk;
    if (b && b->maxblk > s->maxblk)
        s->maxblk = b->maxblk;

    size_t len = 0;
    for (int n = 0; n <= s->maxblk; n++) {
        if (u_has(a, b, n))
            continue;
        s->missing++;
        if (len < sizeof s->holes - 16)
            len += snprintf(s->holes + len, sizeof s->holes - len, " %d", n);
        else if (len < sizeof s->holes - 4)
            len += snprintf(s->holes + len, sizeof s->holes - len, " ...");
    }
    s->bad = count_bad(a, a, b) + count_bad(b, a, b);
    s->text = u_has(a, b, 0) && is_text(u_get(a, b, 0));
    s->partial = s->missing || s->bad || s->maxblk < 0;
}

/* --- output files ----------------------------------------------------- */

static void make_path(const struct castape* t, char* buf, size_t len, const char* name,
                      const char* suffix)
{
    if (t->outdir[0])
        snprintf(buf, len, "%s/%s%s", t->outdir, name, suffix);
    else
        snprintf(buf, len, "%s%s", name, suffix);
}

static bool exists(const char* path)
{
    struct stat st;
    return !stat(path, &st);
}

static bool name_free(const struct castape* t, const char* name)
{
    char p[1100];

    for (const struct tfile* f = t->files; f; f = f->next)
        if (!strcmp(f->name, name))
            return false;
    if (t->cur && !strcmp(t->cur->name, name))
        return false;
    if (t->overwrite)
        return true;
    make_path(t, p, sizeof p, name, "");
    if (exists(p))
        return false;
    make_path(t, p, sizeof p, name, ".partial");
    return !exists(p);
}

/* Byte length of the first n UTF-8 characters of s */
static size_t utf8_prefix(const char* s, size_t len, int n)
{
    size_t i = 0;
    while (i < len && n > 0) {
        i++;
        while (i < len && (s[i] & 0xc0) == 0x80)
            i++;
        n--;
    }
    return i;
}

/*
 * Name variant k of a tape file: k = 1 is its own name, then numbered
 * variants that still fit an 8-character ABC name (gaol2, disasse2).
 */
static void numbered_name(char* out, size_t len, const uint8_t* abcname, int k)
{
    char base[64];
    casdec_filename(base, abcname);
    if (k <= 1) {
        snprintf(out, len, "%s", base);
        return;
    }

    const char* dot = strchr(base, '.');
    size_t stemlen = dot ? (size_t)(dot - base) : strlen(base);
    char num[8];
    int digits = snprintf(num, sizeof num, "%d", k);
    size_t keep = utf8_prefix(base, stemlen, ABC_NAME_CHARS - digits);
    snprintf(out, len, "%.*s%s%s", (int)keep, base, num, dot ? dot : "");
}

#define MAX_VARIANTS 99

/* Pick the first free name variant for a new file */
static void assign_name(struct castape* t, struct tfile* f)
{
    char cand[64];

    for (int k = 1; k <= MAX_VARIANTS; k++) {
        numbered_name(cand, sizeof cand, f->abcname, k);
        if (name_free(t, cand)) {
            strcpy(f->name, cand);
            return;
        }
    }
    snprintf(f->name, sizeof f->name, "tape%ld", (long)f->t);
}

/*
 * Write the union of a (which owns the name) and b to disk.  Written to a
 * temporary file and renamed, so a concurrent LOAD never sees half a file.
 */
static void write_file(struct castape* t, struct tfile* a, const struct tfile* b)
{
    struct ustats s;
    char path[1100], tmp[1200];

    if (a->readonly)
        return; /* identical to what is already there */
    ustats(a, b, &s);
    if (s.maxblk < 0)
        return;

    make_path(t, path, sizeof path, a->name, s.partial ? ".partial" : "");
    snprintf(tmp, sizeof tmp, "%s.tmp", path);

    FILE* out = fopen(tmp, s.text ? "w" : "wb");
    if (!out)
        return;

    for (int n = 0; n <= s.maxblk; n++) {
        const uint8_t* d = u_get(a, b, n);
        if (!s.text) {
            static const uint8_t zero[DATA_LEN];
            fwrite(d ? d : zero, 1, DATA_LEN, out);
            continue;
        }
        if (!d)
            continue;
        int p = 0;
        while (p < DATA_LEN && d[p] != 0x03)
            p++;
        bool empty = true;
        for (int k = 0; k < p; k++)
            if (d[k])
                empty = false;
        if (empty)
            break; /* EOF block */
        for (int k = 0; k < p; k++)
            putc(d[k] == '\r' ? '\n' : d[k], out);
    }

    if (fclose(out) || rename(tmp, path)) {
        remove(tmp);
        return;
    }
    if (a->written[0] && strcmp(a->written, path))
        remove(a->written); /* e.g. name.partial once complete */
    snprintf(a->written, sizeof a->written, "%s", path);
}

/* Most recent finished file this one is a further pass over, if any */
/* Does f only contain blocks that g already has? */
static bool subset(const struct tfile* f, const struct tfile* g)
{
    for (int n = 0; n <= f->maxblk; n++)
        if (tf_has(f, n) && !tf_has(g, n))
            return false;
    return true;
}

static struct tfile* find_target(struct castape* t, struct tfile* f)
{
    for (struct tfile* g = t->files; g; g = g->next)
        if (!g->leftover && !memcmp(g->abcname, f->abcname, 11) && compatible(g, f) &&
            (!g->readonly || subset(f, g)))
            return g;
    return NULL;
}

static void update_output(struct castape* t, struct tfile* f)
{
    if (f->leftover || f->maxblk < 0)
        return;

    struct tfile* target = find_target(t, f);
    if (f->target && f->target != target)
        write_file(t, f->target, NULL); /* turned out to differ: restore it */
    f->target = target;

    if (target) {
        write_file(t, target, f);
    } else {
        if (!f->name[0])
            assign_name(t, f);
        write_file(t, f, NULL);
    }
}

/* --- reporting -------------------------------------------------------- */

static void fill_report(struct castape_report* r, enum castape_what what,
                        const struct tfile* owner, const struct tfile* pass)
{
    struct ustats s;

    memset(r, 0, sizeof *r);
    r->what = what;
    if (!owner)
        return;
    ustats(owner, pass, &s);
    r->file = owner->name[0] ? owner->name : NULL;
    r->path = owner->written[0] ? owner->written : NULL;
    r->t = owner->t;
    r->blocks = s.maxblk + 1;
    r->missing = s.missing;
    r->bad = s.bad;
    r->partial = s.partial;
    r->text = s.text;

    if (what == CT_FILE_DONE) {
        size_t n = snprintf(r->detail, sizeof r->detail, "%3d blocks %s", r->blocks,
                            s.text ? "text " : "basic");
        if (s.maxblk < 0)
            n = snprintf(r->detail, sizeof r->detail, "no data blocks received");
        else if (s.partial) {
            n += snprintf(r->detail + n, sizeof r->detail - n, ", PARTIAL:");
            if (s.missing)
                n += snprintf(r->detail + n, sizeof r->detail - n, " missing%s", s.holes);
            if (s.bad)
                n += snprintf(r->detail + n, sizeof r->detail - n, " (%u unreadable block%s)",
                              s.bad, s.bad > 1 ? "s" : "");
        }
        (void)n;
    }
}

static void report(struct castape* t, struct castape_report* r)
{
    if (t->fn)
        t->fn(t->ctx, r);
}

/* The file being received is finished */
static void close_cur(struct castape* t)
{
    struct tfile* f = t->cur;
    struct castape_report r;

    if (!f)
        return;
    t->cur = NULL;

    if (f->leftover) {
        fill_report(&r, CT_LEFTOVER, NULL, NULL);
        r.t = f->t;
        r.bad = f->nbad;
        int n = 0;
        if (f->maxblk >= 0)
            n = snprintf(r.detail, sizeof r.detail, "blocks %d-%d ", f->minblk, f->maxblk);
        else
            n = snprintf(r.detail, sizeof r.detail, "unreadable blocks ");
        if (f->noname)
            n += snprintf(r.detail + n, sizeof r.detail - n,
                          "without a filename block (started mid-file?)");
        else
            n += snprintf(r.detail + n, sizeof r.detail - n,
                          "of an older recording (after %s)", f->prevname);
        if (f->nbad && f->maxblk >= 0)
            n += snprintf(r.detail + n, sizeof r.detail - n, ", %u unreadable", f->nbad);
        snprintf(r.detail + n, sizeof r.detail - n, " - not written");
        report(t, &r);
        tf_free(f);
        return;
    }

    if (f->maxblk >= 0 && f->target && compatible(f->target, f)) {
        /* A further pass over an earlier copy: fold it in */
        struct tfile* g = f->target;
        for (int n = 0; n <= f->maxblk; n++)
            if (tf_has(f, n))
                tf_put(g, n, tf_get(f, n));
        for (unsigned i = 0; i < f->nbad; i++)
            tf_add_bad(g, f->bad[i]);
        write_file(t, g, NULL);
        fill_report(&r, CT_FILE_DONE, g, NULL);
        r.t = f->t;
        if (g->readonly)
            snprintf(r.detail + strlen(r.detail), sizeof r.detail - strlen(r.detail),
                     ", identical to the existing file");
        else
            r.merged = true;
        report(t, &r);
        tf_free(f);
        return;
    }

    if (f->maxblk < 0 && !f->name[0])
        casdec_filename(f->name, f->abcname);
    fill_report(&r, CT_FILE_DONE, f, NULL);
    report(t, &r);
    if (f->maxblk < 0) {
        tf_free(f);
        return;
    }
    f->target = NULL;
    f->next = t->files;
    t->files = f;
}

/*
 * Files left in the output directory by earlier runs, read as earlier
 * passes when a filename block for a name not seen in this session
 * arrives:
 *  - a binary "name.partial" is completed by playing the tape again (its
 *    all-zero blocks count as holes);
 *  - a binary "name" is read-only: a pass that matches it adds no new file,
 *    anything else gets a numbered name as usual.
 */
static void adopt_file(struct castape* t, const char* name, const char* suffix,
                       const uint8_t* abcname);

static void adopt_existing(struct castape* t, const uint8_t* abcname)
{
    char name[64];

    if (t->overwrite)
        return; /* files are being replaced anyway */
    for (const struct tfile* f = t->files; f; f = f->next)
        if (!memcmp(f->abcname, abcname, 11))
            return;

    for (int k = 1; k <= MAX_VARIANTS; k++) {
        numbered_name(name, sizeof name, abcname, k);
        adopt_file(t, name, "", abcname);
        adopt_file(t, name, ".partial", abcname);
    }
}

static void adopt_file(struct castape* t, const char* name, const char* suffix,
                       const uint8_t* abcname)
{
    char path[1100];

    make_path(t, path, sizeof path, name, suffix);

    FILE* in = fopen(path, "rb");
    if (!in)
        return;
    struct tfile* f = tf_new(0);
    uint8_t blk[DATA_LEN];
    static const uint8_t zero[DATA_LEN];
    int n = 0;
    size_t got;
    bool ok = f != NULL;
    while (ok && (got = fread(blk, 1, DATA_LEN, in)) > 0) {
        if (got != DATA_LEN || n >= MAX_BLOCKS)
            ok = false; /* not a block file (e.g. a text listing) */
        else if (memcmp(blk, zero, DATA_LEN))
            ok = tf_put(f, n, blk);
        n++;
    }
    fclose(in);
    if (!ok || n == 0) {
        tf_free(f);
        return;
    }
    if (n - 1 > f->maxblk)
        f->maxblk = n - 1; /* trailing hole(s) */
    memcpy(f->abcname, abcname, 11);
    snprintf(f->name, sizeof f->name, "%s", name);
    snprintf(f->written, sizeof f->written, "%s", path);
    f->readonly = !*suffix;
    f->next = t->files;
    t->files = f;
}

/* --- public API ------------------------------------------------------- */

struct castape* castape_new(const char* outdir, bool overwrite, castape_report_fn fn,
                            void* ctx)
{
    struct castape* t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    snprintf(t->outdir, sizeof t->outdir, "%s", outdir ? outdir : "");
    t->overwrite = overwrite;
    t->fn = fn;
    t->ctx = ctx;
    return t;
}

void castape_block(struct castape* t, const struct casdec_block* b)
{
    struct castape_report r;

    if (!b->ok) {
        if (t->cur) {
            int n = b->bits >= 24 ? (int)casdec_blkno(b) : -1;
            tf_add_bad(t->cur, n);
            update_output(t, t->cur); /* may now have to be .partial */
        }
    } else if (casdec_blktype(b) == 0xff) {
        close_cur(t);
        adopt_existing(t, casdec_data(b));
        t->cur = tf_new(b->t_start);
        if (t->cur)
            memcpy(t->cur->abcname, casdec_data(b), 11);
    } else {
        int n = casdec_blkno(b);
        if (n >= MAX_BLOCKS)
            return;

        if (!t->cur || n <= t->cur->last) {
            /* no filename block, or numbers went backwards */
            char prev[64] = "";
            bool noname = !t->cur;
            if (t->cur) {
                const struct tfile* c = t->cur;
                if (c->name[0])
                    snprintf(prev, sizeof prev, "%s", c->target ? c->target->name : c->name);
                else
                    casdec_filename(prev, c->abcname);
            }
            close_cur(t);
            t->cur = tf_new(b->t_start);
            if (!t->cur)
                return;
            t->cur->leftover = true;
            t->cur->noname = noname;
            snprintf(t->cur->prevname, sizeof t->cur->prevname, "%s", prev);
        }
        tf_put(t->cur, n, casdec_data(b));
        t->cur->last = n;
        update_output(t, t->cur);
    }

    struct tfile* owner = t->cur && !t->cur->leftover
                              ? (t->cur->target ? t->cur->target : t->cur)
                              : NULL;
    fill_report(&r, CT_BLOCK, owner, owner && owner != t->cur ? t->cur : NULL);
    if (!owner && t->cur)
        r.t = t->cur->t;
    if (owner && !r.file && t->cur) {
        /* only a filename block so far: show the name it will get */
        static char pending[64];
        casdec_filename(pending, t->cur->abcname);
        r.file = pending;
    }
    r.blk = b;
    report(t, &r);
}

void castape_end(struct castape* t)
{
    close_cur(t);
}

void castape_free(struct castape* t)
{
    if (!t)
        return;
    close_cur(t);
    while (t->files) {
        struct tfile* f = t->files;
        t->files = f->next;
        tf_free(f);
    }
    free(t);
}
