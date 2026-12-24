/*
 * casdecode.h - streaming decoder for ABC80 cassette audio
 *
 * Feed it audio samples (any rate, mono float, in chunks of any size, e.g.
 * straight from a microphone callback) and it calls back with every
 * cassette block it recognises.  Pure C, no dependencies beyond libc/libm,
 * so it can be shared between command-line tools, the emulator and a
 * mobile front end.
 *
 * On-tape format (ABC80, see also cas.c):
 *   - FM/biphase: every bit cell starts with a level transition; a "1" has
 *     an extra transition mid-cell.  ~730 bit/s, LSB first.
 *   - block: 32 x 00 leadin, 16 16 16, 02 (STX), then the 259-byte body:
 *     blktype (ff = filename, 00 = data), blkno (16-bit LE), 253 data
 *     bytes, 03 (ETX), 16-bit LE sum of blktype..ETX.
 */
#ifndef CASDECODE_H
#define CASDECODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CASDEC_BODY_LEN 259 /* blktype + blkno[2] + data[253] + etx + csum[2] */

struct casdec_block
{
    uint8_t body[CASDEC_BODY_LEN];
    bool ok;          /* ETX and checksum verified */
    double t_start;   /* seconds into the stream where the body begins */
    double t_end;     /* seconds into the stream where the body ends */
    double baud;      /* measured bit rate */
    unsigned bits;    /* bits received; < 8 * CASDEC_BODY_LEN means the
                         block was cut short by a dropout */
};

/* Running counters, for diagnostics */
struct casdec_stats
{
    uint64_t samples;  /* samples fed */
    uint64_t edges;    /* signal edges detected */
    uint64_t bits;     /* FM bits decoded */
    unsigned gaps;     /* dropouts/silences that reset the bit decoder */
    unsigned syncs;    /* block syncs found */
    unsigned blocks_ok, blocks_bad;
    double cell;       /* tracked bit cell length, in samples */
    double cell0;      /* nominal bit cell length, in samples */
};

typedef void (*casdec_block_cb)(void* ctx, const struct casdec_block* blk);

struct casdec;

struct casdec* casdec_new(double sample_rate, casdec_block_cb cb, void* ctx);
void casdec_free(struct casdec* d);

/* Feed mono samples; values need not be normalised. */
void casdec_feed(struct casdec* d, const float* samples, size_t n);

/* Signal end of input (flushes nothing today, but call it for symmetry). */
void casdec_finish(struct casdec* d);

/* Copy the running counters. */
void casdec_get_stats(const struct casdec* d, struct casdec_stats* st);

/* Helpers for interpreting block bodies */
static inline unsigned casdec_blktype(const struct casdec_block* b) { return b->body[0]; }
static inline unsigned casdec_blkno(const struct casdec_block* b)
{
    return b->body[1] | (b->body[2] << 8);
}
static inline const uint8_t* casdec_data(const struct casdec_block* b) { return b->body + 3; }

/*
 * Convert the 11-byte ABC filename in a filename block ("NAME    EXT")
 * to a lower-case UTF-8 host name, matching the emulator's naming
 * (ABC's Swedish characters become å, ä, ö, ü, é).  dst needs >= 40 bytes.
 */
void casdec_filename(char* dst, const uint8_t* abcname);

#ifdef __cplusplus
}
#endif

#endif /* CASDECODE_H */
