/*
 * wav2cas - recover ABC80 cassette files from WAV recordings
 *
 * usage: wav2cas [-o outdir] [-c channel] [-f] [-v] file.wav...
 *
 * Several recordings of the same tape can be given: later passes fill
 * holes in files from earlier ones (see castape.h for the rules).
 */
#include "casdecode.h"
#include "castape.h"
#include "wavfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool verbose;
static FILE* dumpf; /* -D: raw block bodies, for debugging the decoder */
static unsigned nfiles, nleftover, total_ok, total_bad;

static void fmt_time(char* buf, double t)
{
    sprintf(buf, "%2d:%05.2f", (int)(t / 60), t - 60 * (int)(t / 60));
}

static void on_report(void* ctx, const struct castape_report* r)
{
    char ts[16];
    (void)ctx;

    fmt_time(ts, r->t);
    switch (r->what) {
    case CT_BLOCK:
        break;
    case CT_FILE_DONE:
        printf("%s  %-20s %s%s\n", ts, r->file ? r->file : "?", r->detail,
               r->merged ? "  [merged with earlier pass]" : "");
        nfiles++;
        break;
    case CT_LEFTOVER:
        printf("%s  (leftover)           %s\n", ts, r->detail);
        nleftover++;
        break;
    }
}

static void on_block(void* ctx, const struct casdec_block* b)
{
    struct castape* tape = ctx;
    char ts[16];

    if (dumpf) {
        fwrite(&b->t_start, sizeof b->t_start, 1, dumpf);
        fputc(b->ok, dumpf);
        fwrite(b->body, 1, CASDEC_BODY_LEN, dumpf);
    }
    if (verbose) {
        fmt_time(ts, b->t_start);
        printf("    %s  %s type %02x blk %3u  %.1f baud", ts, b->ok ? "ok " : "BAD",
               casdec_blktype(b), casdec_blkno(b), b->baud);
        if (b->bits < 8 * CASDEC_BODY_LEN)
            printf("  (dropout after %u of %u bits)", b->bits, 8 * CASDEC_BODY_LEN);
        else if (!b->ok)
            printf("  (checksum)");
        printf("\n");
    }
    if (b->ok)
        total_ok++;
    else
        total_bad++;
    castape_block(tape, b);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: wav2cas [-o outdir] [-c channel] [-f] [-v] file.wav...\n"
            "  -o dir   write recovered files to dir (default .)\n"
            "  -c n     use only channel n (0-based; default: mix all)\n"
            "  -f       overwrite existing files (default: pick a new name)\n"
            "  -v       list every block\n");
    exit(2);
}

int main(int argc, char** argv)
{
    const char* outdir = ".";
    bool overwrite = false;
    int opt, channel = -1;

    while ((opt = getopt(argc, argv, "o:c:fvD:")) != -1) {
        switch (opt) {
        case 'o': outdir = optarg; break;
        case 'c': channel = atoi(optarg); break;
        case 'f': overwrite = true; break;
        case 'v': verbose = true; break;
        case 'D': dumpf = fopen(optarg, "wb"); break;
        default: usage();
        }
    }
    if (optind >= argc)
        usage();

    mkdir(outdir, 0777);
    struct castape* tape = castape_new(outdir, overwrite, on_report, NULL);

    for (int i = optind; i < argc; i++) {
        char err[256];
        struct wavfile* w = wav_open(argv[i], err, sizeof err);
        if (!w) {
            fprintf(stderr, "wav2cas: %s\n", err);
            continue;
        }
        if (channel >= (int)w->channels) {
            fprintf(stderr, "wav2cas: %s has only %u channel(s)\n", argv[i], w->channels);
            wav_close(w);
            continue;
        }
        printf("%s: %u Hz, %u ch, %u-bit %s, %d:%02d\n", argv[i], w->rate, w->channels,
               w->bits, w->format == 3 ? "float" : "PCM", (int)w->seconds / 60,
               (int)w->seconds % 60);

        struct casdec* dec = casdec_new(w->rate, on_block, tape);
        float buf[4096];
        size_t n;
        while ((n = wav_read(w, buf, 4096, channel)) > 0)
            casdec_feed(dec, buf, n);
        casdec_finish(dec);
        casdec_free(dec);
        castape_end(tape);
        wav_close(w);
    }
    castape_free(tape);

    printf("%u file%s", nfiles, nfiles == 1 ? "" : "s");
    if (nleftover)
        printf(" (+%u leftover%s)", nleftover, nleftover == 1 ? "" : "s");
    printf(", %u good blocks, %u unreadable\n", total_ok, total_bad);
    return 0;
}
