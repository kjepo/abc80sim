/*
 * sn76477wav - render ABC80 port 6 sound sequences to a WAV file
 *
 *   sn76477wav out.wav value:seconds [value:seconds ...]
 *
 * e.g. "sn76477wav siren.wav 7:3 0:0.5" plays OUT 6,7 for three seconds
 * and then turns it off.  Values may be decimal or 0x hex.  Useful for
 * comparing the emulation with a recording of a real ABC80.
 */
#include "../src/sn76477.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100

static void put16(FILE* f, unsigned v)
{
    fputc(v & 0xff, f);
    fputc(v >> 8 & 0xff, f);
}

static void put32(FILE* f, uint32_t v)
{
    put16(f, v & 0xffff);
    put16(f, v >> 16);
}

int main(int argc, char** argv)
{
    struct sn76477 c;
    FILE* f;
    uint32_t frames = 0;
    float buf[1024];

    if (argc < 3) {
        fprintf(stderr, "usage: %s out.wav value:seconds [value:seconds ...]\n", argv[0]);
        return 1;
    }
    f = fopen(argv[1], "wb");
    if (!f) {
        perror(argv[1]);
        return 1;
    }
    fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, f);
    put32(f, 16);
    put16(f, 1);        /* PCM */
    put16(f, 1);        /* mono */
    put32(f, RATE);
    put32(f, RATE * 2);
    put16(f, 2);
    put16(f, 16);
    fwrite("data\0\0\0\0", 1, 8, f);

    sn76477_init(&c, RATE);
    for (int i = 2; i < argc; i++) {
        char* end;
        long v = strtol(argv[i], &end, 0);
        double s = *end == ':' ? atof(end + 1) : 1.0;
        if (v < 0 || v > 255 || (*end && *end != ':') || s < 0) {
            fprintf(stderr, "bad step: %s\n", argv[i]);
            return 1;
        }
        sn76477_write(&c, (uint8_t)v);
        for (uint32_t left = (uint32_t)(s * RATE); left;) {
            uint32_t n = left < 1024 ? left : 1024;
            sn76477_render(&c, buf, n);
            for (uint32_t k = 0; k < n; k++) {
                float x = buf[k] * 32767.0f;
                int16_t q = x > 32767 ? 32767 : x < -32768 ? -32768 : (int16_t)x;
                put16(f, (uint16_t)q);
            }
            left -= n;
            frames += n;
        }
    }
    fseek(f, 4, SEEK_SET);
    put32(f, 36 + frames * 2);
    fseek(f, 40, SEEK_SET);
    put32(f, frames * 2);
    fclose(f);
    return 0;
}
