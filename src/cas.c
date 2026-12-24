/*
 * Cassette interface
 */
#include "abcfile.h"
#include "abcio.h"
#include "compiler.h"
#include "hostfile.h"
#include "trace.h"
#include "z80.h"
#include "z80irq.h"

struct file_list cas_files;
const char* cas_path;

/*
 * Cassette I/O
 */
struct cas_block
{
    uint8_t leadin[32]; /* 0x00 */
    uint8_t sync[3];    /* 0x16 */
    uint8_t stx;        /* 0x02 */
    uint8_t blktype;    /* 0x00 for data, 0xff for filename */
    uint8_t blkno[2];   /* Block number (littleendian) */
    uint8_t data[253];  /* Actual data */
    uint8_t etx;        /* 0x03 */
    uint8_t csum[2];    /* Checksum */
};

static struct host_file* hf;
static struct cas_block block;
static unsigned int bitctr;  /* Bit counter for ABC80 */
static unsigned int bytectr; /* Byte counter for ABC800 */
static int block_nr = -1;
static struct abcdata abc;

/* ABC80 SAVE capture (defined below) */
static void cas_write_reset(void);
static void cas_write_close(void);
static void cas_write_edge(void);

/* True if there is nothing on the "tape" right now */
static inline bool cas_idle(void)
{
    return !hf && block_nr == -1;
}

static void cas_format_block(void)
{
    const uint8_t* csumptr;
    uint16_t csum;
    int i;

    memset(block.leadin, 0, sizeof block.leadin);
    memset(block.sync, 0x16, sizeof block.sync);
    block.stx = 0x02;
    block.blktype = -(block_nr < 0);
    block.blkno[0] = block_nr;
    block.blkno[1] = block_nr >> 8;
    block.etx = 0x03;

    csumptr = (const uint8_t*)&block.blktype;
    csum = 0;
    for (i = 0; i < 257; i++)
        csum += *csumptr++;

    block.csum[0] = csum;
    block.csum[1] = csum >> 8;

    if (tracing(TRACE_CAS)) {
        fprintf(tracef, "CAS: block %3d ready\n", block_nr);
        trace_dump_data("CAS", &block.blktype,
                        sizeof block - offsetof(struct cas_block, blktype));
    }

    block_nr++;
    bitctr = bytectr = 0;
}

static void cas_enable(bool enable)
{
    if (tracing(TRACE_CAS))
        fprintf(tracef, "CAS: motor %s\n", enable ? "on" : "off");

    /* Finalize any SAVE in progress and reset write-capture state */
    cas_write_close();
    cas_write_reset();

    /* Reset the cassette file position */
    block_nr = -1;

    if (hf) {
        if (tracing(TRACE_CAS))
            fprintf(tracef, "CAS: closing file %s\n", hf->filename);
        close_file(&hf);
    }

    if (!enable)
        return;

    memset(block.data, 0, 253);

    /* Do we have a filename list? */
    while (!hf) {
        /* Empty filename or file not found */
        char* casfile = filelist_pop(&cas_files);
        if (!casfile)
            break; /* Nothing more in the filename list */
        mangle_filename((char*)block.data, casfile);
        hf = open_host_file(HF_BINARY, NULL, casfile, O_RDONLY);
        if (tracing(TRACE_CAS)) {
            fprintf(tracef, "CAS: listed file %s (%8.8s.%3.3s) %s\n", casfile,
                    block.data, block.data + 8, hf ? "opened" : "not found");
        }
        free(casfile);
    }

    if (!hf) {
        /*
         * HACK: if a specific filename has been given, try to snoop memory
         * to figure out what file the user wanted.
         */
        char casfile[64];
        uint16_t fnaddr;
        int i;

        switch (model) {
        case MODEL_ABC80:
            /* ABC80: a pointer to the filename can be found at (SP+4) */
            fnaddr = mem_fetch_word(REG_SP + 4);
            break;

        case MODEL_ABC802:
            /*
             * ABC800: a pointer to the filename can (apparently?)
             * be found at DE
             */
            fnaddr = REG_DE;
            break;

        default:
            fnaddr = -1;
            break;
        }

        for (i = 0; i < 11; i++) {
            uint8_t c = mem_fetch(fnaddr++);
            if (fnaddr == 0 ||
                (c != ' ' && (c < '0' || c > '9') && (c < 'A' || c > ']'))) {
                /*
                 * Invalid character for an ABC filename or memory wraparound
                 * - we must be off in the weeds
                 */
                block.data[0] = ' '; /* Make the test below fail */
                break;
            }
            block.data[i] = c;
        }
        block.data[11] = '\0';

        if (block.data[0] != ' ') {
            bool isbac;

            /* Successfully snooped a non-empty filename */
            unmangle_filename(casfile, (char*)block.data);
            isbac = !memcmp(block.data + 8, "BAC", 3);

            for (;;) {
                hf = open_host_file(HF_BINARY, cas_path, casfile, O_RDONLY);
                if (tracing(TRACE_CAS)) {
                    fprintf(tracef, "CAS: snooped file %s (%8.8s.%3.3s) %s\n",
                            casfile, block.data, block.data + 8,
                            hf ? "opened" : "not found");
                }

                if (hf)
                    break;

                if (!isbac)
                    break;

                block.data[10] = 'S'; /* BAC -> BAS */
                unmangle_filename(casfile, (char*)block.data);
                /*
                 * We have to tell ABC that the filename is .bac,
                 * or it won't be able to find it on cassette;
                 * unlike how it works on disk.
                 */
                block.data[10] = 'C'; /* BAS -> BAC */
                isbac = false;
            }
        }
    }

    if (!hf) {
        if (tracing(TRACE_CAS))
            fprintf(tracef, "CAS: no more files\n");
        return;
    }

    map_file(hf, 0);
    if (hf->map) {
        /*
         * ABC-klubben standard: block count encoded in the header
         */
        unsigned int blks = init_abcdata(&abc, hf->map, hf->flen);
        block.data[251] = blks;
        block.data[252] = blks >> 8;
        if (tracing(TRACE_CAS)) {
            fprintf(tracef, "CAS: file is a %s file, %u blocks\n",
                    abc.is_text ? "text" : "binary", blks);
        }
    } else {
        close_file(&hf);
        if (tracing(TRACE_CAS))
            fprintf(tracef, "CAS: file mapping failed\n");
        return;
    }

    cas_format_block();
}

static void cas_next_block(void)
{
    if (!hf) {
        block_nr = -1; /* Finished EOF block, cassette idle */
    } else {
        if (get_abc_block(block.data, &abc)) {
            /* If get_abc_block() returned true, this is the last block */
            close_file(&hf);
        }

        cas_format_block();
    }
}

static bool cas_edge(void)
{
    unsigned int bc;
    uint8_t b;
    bool bit;

    bc = bitctr++;

    if (cas_idle()) {
        if (tracing(TRACE_CAS))
            fprintf(tracef, "CAS: reading with nothing, bit %4u\n", bc);
        return false;
    }

    b = ((const uint8_t*)&block)[bc >> 4];
    bit = ((b >> ((bc >> 1) & 7)) | ~bc) & 1;

    if (tracing(TRACE_CAS)) {
        char bstr[4];
        if (b >= 32 && b <= 126) {
            bstr[0] = bstr[2] = '\'';
            bstr[1] = b;
            bstr[3] = '\0';
        } else {
            snprintf(bstr, sizeof bstr, "%3u", b);
        }

        fprintf(tracef, "CAS: block %3d byte %3d = %02x %s %s %u = %u\n",
                block_nr - 1, (bc >> 4) - (int)offsetof(struct cas_block, data),
                b, bstr, (bc & 1) ? "bit" : "clk", (bc >> 1) & 7, bit);
    }

    if (bitctr >= 16 * sizeof block) {
        /* End of data, read another block */
        cas_next_block();
    }

    return bit;
}

/*
 * Cassette WRITE capture (ABC80 SAVE -> host file)
 *
 * On the ABC80, SAVE bit-bangs the cassette signal on PIO port B bit 6
 * (0x40) using an FM/biphase encoding: every bit cell starts with a level
 * transition, and a "1" bit has an extra transition in the middle of the
 * cell.  So a "0" bit is one long half-period (~4000 T-states) and a "1" bit
 * is two short half-periods (~2000 T-states each).  Bits are sent LSB-first
 * and assembled into the very same on-tape struct cas_block used for reading.
 *
 * We watch the PB6 transitions, FM-decode them into bits, hunt for the
 * 16 16 16 02 (sync + STX) preamble, collect the block body, and only act
 * once ETX and the checksum verify (which makes false triggers during a
 * LOAD effectively impossible).  The filename block (blktype 0xff) names the
 * host file in cas_path; data blocks (blktype 0x00) are its 253-byte payloads,
 * stored verbatim so LOAD CAS: reads them straight back.
 */
#define CAS_HALF_THRESHOLD 3000 /* T-states: midpoint of ~2000/~4000 halves */
#define CAS_HALF_GAP 20000      /* T-states: a silence/motor-start gap */
#define CAS_SYNC 0x02161616u    /* 16,16,16,02 as received (LSB-first) bits */
#define WBLOCK_LEN 259          /* blktype + blkno[2] + data[253] + etx + csum[2] */

static struct host_file* out_hf;
volatile unsigned int cas_files_saved; /* Counts files finished */
static enum cas_save_mode {        /* how the current file's data is stored */
    CAS_MODE_UNKNOWN,
    CAS_MODE_BINARY, /* tokenized program (SAVE): blocks written verbatim */
    CAS_MODE_TEXT    /* ASCII listing (LIST): ETX-framed text, CR line ends */
} cas_save_mode;
static bool cas_text_eof;          /* text save: trailing EOF block seen */
static bool cas_text_tab;          /* text save: a space count comes next */
static uint64_t cas_last_edge;     /* TSTATE of the previous PB6 transition */
static bool cas_have_last_edge;    /* cas_last_edge is valid */
static bool cas_short_pending;     /* one short half seen, awaiting its pair */
static uint32_t cas_sync_sr;       /* sync-hunt shift register */
static bool cas_in_block;          /* collecting a block body */
static unsigned int cas_byte_bits; /* bits accumulated in cas_cur_byte */
static uint8_t cas_cur_byte;
static unsigned int cas_block_len; /* bytes collected into wblock */
static uint8_t wblock[WBLOCK_LEN]; /* block body, from blktype to csum */

/*
 * An ABC text (LIST) data block is ASCII text terminated by an ETX (0x03)
 * and zero-padded to 253 bytes; a tokenized (SAVE) block is 253 arbitrary
 * bytes.  LIST writes a run of spaces as a TAB followed by the number of
 * spaces, a byte that can have any value, including that of ETX or CR.
 *
 * Return the position of the ETX, or -1 if there is none.  "in_tab" tells
 * whether the block before ended between a TAB and its count.
 */
static int text_block_end(const uint8_t* data, bool in_tab)
{
    for (int i = 0; i < 253; i++) {
        if (in_tab)
            in_tab = false;
        else if (data[i] == '\t')
            in_tab = true;
        else if (data[i] == 0x03)
            return i;
    }
    return -1;
}

/* Decide from the first data block which kind of file we are capturing */
static bool block_is_text(const uint8_t* data)
{
    int i;
    const int p = text_block_end(data, false);

    if (p < 1)
        return false; /* No ETX, or empty content */

    for (i = 0; i < p; i++) {
        uint8_t c = data[i];
        if (c == '\t')
            i++; /* Skip the count */
        else if (c != '\r' && c != '\n' && (c < 0x20 || c > 0x7f))
            return false; /* Not plain text before the ETX */
    }
    for (i = p + 1; i < 253; i++) {
        if (data[i])
            return false; /* Must be zero padding after the ETX */
    }
    return true;
}

/* Write one text data block: text up to the ETX, with CR -> host newline */
static void cas_write_text_block(const uint8_t* data)
{
    int i, p;
    bool empty = true;

    if (cas_text_eof)
        return;

    p = text_block_end(data, cas_text_tab);
    if (p < 0)
        p = 253;

    for (i = 0; i < p; i++) {
        if (data[i]) {
            empty = false;
            break;
        }
    }
    if (empty) {
        cas_text_eof = true; /* 6-zero + ETX EOF block: stop here */
        return;
    }
    for (i = 0; i < p; i++) {
        uint8_t c = data[i];
        if (cas_text_tab) {
            while (c--)
                putc(' ', out_hf->f);
            cas_text_tab = false;
        } else if (c == '\t') {
            cas_text_tab = true;
        } else {
            putc(c == '\r' ? '\n' : c, out_hf->f);
        }
    }
}

static void cas_write_reset(void)
{
    cas_save_mode = CAS_MODE_UNKNOWN;
    cas_text_eof = false;
    cas_text_tab = false;
    cas_have_last_edge = false;
    cas_short_pending = false;
    cas_sync_sr = 0;
    cas_in_block = false;
    cas_byte_bits = 0;
    cas_cur_byte = 0;
    cas_block_len = 0;
}

/* Finalize and close any file currently being saved */
static void cas_write_close(void)
{
    if (out_hf) {
        if (tracing(TRACE_CAS))
            fprintf(tracef, "CAS: saved file %s closed\n", out_hf->filename);
        close_file(&out_hf);
        cas_files_saved++;
    }
}

/* A complete, framed block body has been collected in wblock[] */
static void cas_write_block(void)
{
    const uint8_t blktype = wblock[0];
    const uint8_t* data = wblock + 3;
    const uint8_t etx = wblock[256];
    const uint16_t csum = wblock[257] | (wblock[258] << 8);
    uint16_t chk = 0;
    int i;

    for (i = 0; i < 257; i++)
        chk += wblock[i];

    if (etx != 0x03 || chk != csum)
        return; /* Not a real block (false sync) - ignore */

    if (blktype == 0xff) {
        /* Filename block: (re)create the host file */
        char casfile[64];

        cas_write_close();
        cas_save_mode = CAS_MODE_UNKNOWN;
        cas_text_eof = false;
        cas_text_tab = false;
        unmangle_filename(casfile, (const char*)data);
        out_hf = open_host_file(HF_BINARY, cas_path, casfile,
                                O_WRONLY | O_CREAT | O_TRUNC);
        if (tracing(TRACE_CAS)) {
            fprintf(tracef, "CAS: SAVE to %s (%8.8s.%3.3s) %s\n", casfile, data,
                    data + 8, out_hf ? "opened" : "FAILED");
        }
    } else if (out_hf && out_hf->f) {
        /* Data block: the first one tells us text (LIST) vs binary (SAVE) */
        if (cas_save_mode == CAS_MODE_UNKNOWN)
            cas_save_mode = block_is_text(data) ? CAS_MODE_TEXT : CAS_MODE_BINARY;

        if (cas_save_mode == CAS_MODE_TEXT)
            cas_write_text_block(data); /* ASCII listing -> host text file */
        else
            fwrite(data, 1, 253, out_hf->f); /* tokenized -> verbatim */

        if (tracing(TRACE_CAS)) {
            fprintf(tracef, "CAS: SAVE %s block %u written\n",
                    cas_save_mode == CAS_MODE_TEXT ? "text" : "data",
                    wblock[1] | (wblock[2] << 8));
        }
    }
}

/* Feed one FM-decoded data bit into the block assembler */
static void cas_write_bit(uint8_t bit)
{
    if (!cas_in_block) {
        cas_sync_sr = (cas_sync_sr >> 1) | ((uint32_t)bit << 31);
        if (cas_sync_sr == CAS_SYNC) {
            cas_in_block = true;
            cas_byte_bits = 0;
            cas_cur_byte = 0;
            cas_block_len = 0;
        }
        return;
    }

    cas_cur_byte |= bit << cas_byte_bits;
    if (++cas_byte_bits == 8) {
        if (cas_block_len < WBLOCK_LEN)
            wblock[cas_block_len++] = cas_cur_byte;
        cas_cur_byte = 0;
        cas_byte_bits = 0;
        if (cas_block_len == WBLOCK_LEN) {
            cas_write_block();
            cas_in_block = false;
            cas_sync_sr = 0;
        }
    }
}

/* Called on every PB6 transition while the cassette motor is on */
static void cas_write_edge(void)
{
    uint64_t now = TSTATE;
    uint64_t dt;

    if (!cas_have_last_edge) {
        cas_have_last_edge = true;
        cas_last_edge = now;
        return;
    }

    dt = now - cas_last_edge;
    cas_last_edge = now;

    if (dt > CAS_HALF_GAP) {
        /* Silence (motor start / between operations): resync */
        cas_short_pending = false;
        cas_sync_sr = 0;
        cas_in_block = false;
        cas_byte_bits = 0;
    } else if (dt >= CAS_HALF_THRESHOLD) {
        cas_short_pending = false;
        cas_write_bit(0); /* long half-period => data bit 0 */
    } else if (cas_short_pending) {
        cas_short_pending = false;
        cas_write_bit(1); /* two short halves => data bit 1 */
    } else {
        cas_short_pending = true;
    }
}

/*
 * ABC80 PIO interfacing
 */
static inline int pio_eoi(struct z80_irq*);

enum pioctl_state
{
    pcs_init,
    pcs_mask,
    pcs_irqmask
};

struct pio
{
    uint8_t out, in, mask;
    uint8_t mode;
    uint8_t irqmask, irqctl, irqprev;
    enum pioctl_state ctlstate;
    struct z80_irq irq;
};
static struct pio portb = {
    .in = 0xff,
    .irq = IRQ(IRQ80_PIOB, NULL, pio_eoi, &portb),
};

static inline uint8_t pio_readval(const struct pio* pio)
{
    return (pio->out & pio->mask) | (pio->in & ~pio->mask);
}

static void pio_check_interrupt(struct pio* pio)
{
    uint8_t val = pio_readval(pio);
    uint8_t masked;
    bool trigger;

    pio->irqprev = val;

    masked = (pio->irqctl & 0x20) ? val : ~val;
    masked &= pio->irqmask;

    trigger = (pio->irqctl & 0x80) && (pio->mode == 3) && (pio->irqctl & 0x40)
                  ? (masked == pio->irqmask)
                  : (masked != 0);

    if (trigger)
        z80_interrupt(&pio->irq);
    else
        z80_clear_interrupt(&pio->irq);
}

static int pio_eoi(struct z80_irq* irq)
{
    pio_check_interrupt((struct pio*)(irq->pvt));
    return 0;
}

static void pio_control(struct pio* pio, uint8_t v)
{
    switch (pio->ctlstate) {
    case pcs_init:
        switch (v & 15) {
        case 0xf:
            pio->mode = v >> 6;
            switch (pio->mode) {
            case 0: /* All output */
                pio->mask = 0xff;
                break;
            case 1: /* All input */
            case 2: /* Bidir, treat as input */
                pio->mask = 0;
                break;
            case 3: /* Programmable */
                pio->ctlstate = pcs_mask;
                break;
            }
            break;
        case 0x07:
            pio->irqctl = v;
            if (pio->irqctl & 0x10)
                pio->ctlstate = pcs_irqmask;
            break;
        case 0x03:
            pio->irqctl = (pio->irqctl & 0x7f) | (v & 0x80);
            break;
        default:
            if ((v & 1) == 0)
                pio->irq.vector = v;
            break;
        }
        break;

    case pcs_mask:
        pio->mask = ~v; /* We use 1 = output, PIO is opposite */
        pio->ctlstate = pcs_init;
        break;

    case pcs_irqmask:
        pio->irqmask = ~v;
        pio->ctlstate = pcs_init;
        break;
    }
}

void abc80_piob_out(uint8_t port, uint8_t v)
{
    uint8_t old = pio_readval(&portb);

    switch (port & 1) {
    case 0: /* Data port */
        portb.out = v;

        /* SAVE capture: FM-decode every PB6 (0x40) transition */
        if ((v ^ old) & portb.mask & 0x40)
            cas_write_edge();

        /* Cassette relay */
        if ((v ^ old) & portb.mask & 0x20)
            cas_enable(v & portb.mask & 0x20);

        /* Clear edge (input inverted!) */
        if (~v & portb.mask & 0x40) {
            portb.in |= 0x80;
        } else if (~old & v & portb.mask & 0x40) {
            /* 0->1 transition */
            if (cas_edge())
                portb.in &= ~0x80;
        }
        break;

    case 1: /* Control port */
    {
        uint8_t oldirqctl = portb.irqctl;
        pio_control(&portb, v);
        /* Hack to resynchronize with bitstream */
        if (~oldirqctl & portb.irqctl & 0x80)
            bitctr &= ~1; /* Next bit will be a clock bit */
        break;
    }
    }

    pio_check_interrupt(&portb);
}

/* This is called for the data port only */
uint8_t abc80_piob_in(void)
{
    return pio_readval(&portb);
}

void abc80_cas_init(void)
{
    z80_register_irq(&portb.irq);
}

/*
 * ABC800 SIO/2 cassette interface
 *
 * From a software perspective this is extremely simple:
 * - The RTS output controls the motor relay
 * - The SIO finds the 16 02 synchronization sequence and sends an interrupt
 * - Receive starts with the 16 02 sequence
 * - At end of block either hardware or software go back to need sync
 */

static int sio_cas_eoi(struct z80_irq* irq);

static uint8_t sio_cas_ctl[8];
static bool cas_first_rx_armed = true;

static struct z80_irq sio_cas_irq = IRQ(IRQ800_SIOB, NULL, sio_cas_eoi, NULL);

static inline bool cas_have_sync(void)
{
    return !cas_idle() && (sio_cas_ctl[3] && 1);
}
static inline bool cas_have_data(void)
{
    return cas_have_sync() && !(sio_cas_ctl[3] & 0x10);
}
static inline bool cas_rx_interrupt(bool huntok)
{
    return cas_have_sync() && (huntok || !(sio_cas_ctl[3] & 0x10)) &&
           ((sio_cas_ctl[1] & 0x10) ||
            ((sio_cas_ctl[1] & 0x08) && cas_first_rx_armed));
}

static void cas_poll_interrupt(void);

static int sio_cas_eoi(struct z80_irq* irq)
{
    (void)irq;

    cas_poll_interrupt();
    return 0;
}

static void cas_poll_interrupt(void)
{
    if (!cas_rx_interrupt(true)) {
        z80_clear_interrupt(&sio_cas_irq);
        return;
    }

    /* Actually signal a receive data interrupt */
    sio_cas_ctl[3] &= ~0x10; /* Not hunting anymore */
    cas_first_rx_armed = false;
    sio_cas_irq.vector = (sio_cas_ctl[2] & ~0x0f) | 0x04;
    z80_interrupt(&sio_cas_irq);
}

void abc800_sio_cas_out(uint8_t port, uint8_t v)
{
    uint8_t r;

    switch (port & 1) {
    case 0:    /* Data port */
        break; /* Ignore for now */

    case 1:
        r = sio_cas_ctl[0] & 7;
        sio_cas_ctl[0] &= ~7;
        sio_cas_ctl[r] = v;

        switch (r) {
        case 0:
            switch ((v >> 3) & 7) {
            case 3:
                memset(sio_cas_ctl, 0, sizeof sio_cas_ctl);
                cas_first_rx_armed = true;
                break;
            case 4:
                cas_first_rx_armed = true;
                break;
            default:
                break;
            }
            break;
        case 3:
            if (v & 0x10) {
                /* Entering hunt mode; skip to next sync */
                if (bytectr)
                    cas_next_block();
                bytectr = 0;
            }
            break;
        case 5:
            if ((v & 0x80) && cas_idle())
                cas_enable(true);
            break;
        default:
            break;
        }
        if (tracing(TRACE_CAS)) {
            fprintf(tracef,
                    "CAS: SIO ctl %02x %02x %02x %02x - "
                    "%02x %02x %02x %02x\n",
                    sio_cas_ctl[0], sio_cas_ctl[1], sio_cas_ctl[2],
                    sio_cas_ctl[3], sio_cas_ctl[4], sio_cas_ctl[5],
                    sio_cas_ctl[6], sio_cas_ctl[7]);
        }
        break;
    }

    cas_poll_interrupt();
}

uint8_t abc800_sio_cas_in(uint8_t port)
{
    uint8_t r, v = 0xff;

    switch (port & 1) {
    case 0: /* Data port */
        if (cas_have_data()) {
            if (!bytectr) {
                /* Mark that this block has been read from */
                bytectr = offsetof(struct cas_block, blktype);
            }
            v = ((const uint8_t*)&block)[bytectr];
            if (tracing(TRACE_CAS)) {
                fprintf(tracef, "CAS: block %3d byte %3d = %02x ", block_nr - 1,
                        bytectr, v);
                if (v < ' ' || v > '~')
                    fprintf(tracef, "%3u\n", v);
                else
                    fprintf(tracef, "\'%c\'\n", v);
            }
            bytectr++;
            if (bytectr >= sizeof block) {
                cas_next_block();
                sio_cas_ctl[3] |= 0x10;
            }
        }
        break;
    case 1: /* Control port */
        r = sio_cas_ctl[0] & 7;
        sio_cas_ctl[0] &= ~7;

        switch (r) {
        case 0:
            v = sio_cas_ctl[3] & 0x10; /* Hunting */
            v |= 0x20;                 /* CTS = 1? */
            v |= 0x04;                 /* Transmit buffer empty */
            if (cas_have_sync()) {
                /* Rx enabled */
                if (cas_have_data()) {
                    v |= 1; /* Data available */
                } else {
                    /* In hunt mode, establish "sync" */
                    if (bytectr)
                        cas_next_block();
                    sio_cas_ctl[3] &= ~0x10; /* Not hunting anymore */
                }
            }
            break;

        case 1:
            v = 0x01; /* Transmit buffer empty */
            break;

        case 2:
            v = (sio_cas_ctl[2] & ~0x0e) |
                (cas_rx_interrupt(false) ? 0x04 : 0x06);
            break;

        default:
            v = 0xff;
            break;
        }
    }

    cas_poll_interrupt();
    return v;
}

void abc800_cas_init(void)
{
    z80_register_irq(&sio_cas_irq);
}
