/*
 * castape.h - assemble decoded cassette blocks into host files
 *
 * Takes the blocks produced by casdecode and writes files into a directory
 * the way the emulator's CAS: SAVE capture does: tokenized programs (SAVE)
 * as raw 253-byte data blocks, ASCII listings (LIST) as host text.
 *
 *  - Files are (re)written after every good block, so a program can be
 *    loaded as soon as the tape has played past it.  A file with holes or
 *    unreadable blocks is written as "name.partial", with zero-filled
 *    holes; it is renamed once it is complete.
 *  - Playing the same file again fills holes left by an earlier pass: a
 *    file with the same name whose shared blocks are all identical is
 *    merged.  If any shared block differs it is a different version, and
 *    gets a numbered name that BASIC can still load: gaol.bac, gaol2.bac,
 *    disasse2.bac ...
 *    A binary "name.partial" already in the directory counts as such an
 *    earlier pass, so replaying a tape later still completes it; a pass
 *    identical to an existing complete file adds nothing.
 *  - Existing files that were not written by this session are never
 *    overwritten (unless overwrite is set); a numbered name is used instead.
 *  - Data blocks without a filename block (playback started mid-file), or
 *    whose numbers go backwards (the tail of an older recording that a
 *    newer one did not overwrite), are reported but not written.
 */
#ifndef CASTAPE_H
#define CASTAPE_H

#include "casdecode.h"

#ifdef __cplusplus
extern "C" {
#endif

enum castape_what
{
    CT_BLOCK,     /* a block was received (good or bad) */
    CT_FILE_DONE, /* a file is finished (next file started or end of pass) */
    CT_LEFTOVER   /* blocks that are not part of a named file are finished */
};

struct castape_report
{
    enum castape_what what;
    const struct casdec_block* blk; /* CT_BLOCK only */
    const char* file;    /* output name, e.g. "gaol.bac"; NULL if none */
    const char* path;    /* path last written; NULL if nothing written */
    double t;            /* seconds into the stream where the file began */
    int blocks;          /* highest block number seen + 1 */
    unsigned missing;    /* holes */
    unsigned bad;        /* unreadable blocks not (yet) recovered */
    bool partial;
    bool merged;         /* this pass completed an earlier copy */
    bool text;
    char detail[256];    /* CT_FILE_DONE / CT_LEFTOVER: human-readable summary */
};

typedef void (*castape_report_fn)(void* ctx, const struct castape_report* r);

struct castape;

struct castape* castape_new(const char* outdir, bool overwrite, castape_report_fn fn,
                            void* ctx);

/* Feed every block from the decoder (good and bad). */
void castape_block(struct castape* t, const struct casdec_block* blk);

/* End of a pass (end of a WAV file, or listening stopped). */
void castape_end(struct castape* t);

void castape_free(struct castape* t);

#ifdef __cplusplus
}
#endif

#endif /* CASTAPE_H */
