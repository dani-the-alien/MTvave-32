/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* midi2wav: render MIDI through the MTvave-32 synth to a WAV file, on the host.
 *
 *   midi2wav [-r rate] [-t tail_s] [-l 1-8] in.mid|in.log out.wav
 *
 * Input is a Standard MIDI File (format 0 or 1, SysEx included) or a text log as written by
 * the DOS test program's /DUMP option: one message per line, "<ms> <hex bytes...>", lines
 * starting with '#' ignored. Events are applied at block (32-sample) resolution, as on the
 * device. Prints the display line whenever it changes, and the synth's counters at the end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "mtv_synth.h"

typedef struct { double t; uint32_t off, len; uint32_t order; } ev_t;

static ev_t *evs;
static uint32_t nev, cap;
static uint8_t *bytes;
static uint32_t nbytes, bcap;

static void add_event(double t, const uint8_t *b, uint32_t n, int prefix_f0)
{
    if (nev == cap) {
        cap = cap ? cap * 2 : 1024;
        evs = realloc(evs, cap * sizeof *evs);
    }
    while (nbytes + n + 1 > bcap) {
        bcap = bcap ? bcap * 2 : 65536;
        bytes = realloc(bytes, bcap);
    }
    if (!evs || !bytes) { fprintf(stderr, "out of memory\n"); exit(1); }
    evs[nev].t = t;
    evs[nev].off = nbytes;
    evs[nev].order = nev;
    if (prefix_f0)
        bytes[nbytes++] = 0xF0;
    memcpy(bytes + nbytes, b, n);
    nbytes += n;
    evs[nev].len = nbytes - evs[nev].off;
    nev++;
}

static int cmp_ev(const void *a, const void *b)
{
    const ev_t *x = a, *y = b;
    if (x->t != y->t) return x->t < y->t ? -1 : 1;
    return x->order < y->order ? -1 : 1;
}

static uint8_t *read_file(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *d;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = malloc((size_t)*len + 1);
    if (!d || fread(d, 1, (size_t)*len, f) != (size_t)*len) { fclose(f); free(d); return 0; }
    d[*len] = 0;
    fclose(f);
    return d;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t vlq(const uint8_t *p, uint32_t *i, uint32_t end)
{
    uint32_t v = 0;
    while (*i < end) {
        uint8_t b = p[(*i)++];
        v = v << 7 | (b & 127u);
        if (!(b & 128u)) break;
    }
    return v;
}

/* tempo map: (tick, microseconds per quarter) */
typedef struct { uint64_t tick; uint32_t uspq; } tempo_t;
static tempo_t tempos[4096];
static uint32_t ntempo;

typedef struct { uint64_t tick; uint32_t off, len; int f0; uint32_t order; } raw_t;

static int cmp_tempo(const void *a, const void *b)
{
    const tempo_t *x = a, *y = b;
    return x->tick < y->tick ? -1 : x->tick > y->tick;
}

static double tick_to_s(uint64_t tick, uint32_t division)
{
    double s = 0;
    uint64_t last = 0;
    uint32_t uspq = 500000, i;
    for (i = 0; i < ntempo && tempos[i].tick <= tick; i++) {
        s += (double)(tempos[i].tick - last) * uspq / 1e6 / division;
        last = tempos[i].tick;
        uspq = tempos[i].uspq;
    }
    return s + (double)(tick - last) * uspq / 1e6 / division;
}

static int load_smf(const uint8_t *d, long len)
{
    uint32_t ntrk, division, pos, t;
    raw_t *raw = 0;
    uint32_t nraw = 0, rcap = 0, i;
    if (len < 14 || memcmp(d, "MThd", 4)) return 0;
    ntrk = (uint32_t)d[10] << 8 | d[11];
    division = (uint32_t)d[12] << 8 | d[13];
    if (division & 0x8000u) { fprintf(stderr, "SMPTE time division not supported\n"); return 0; }
    pos = 8 + be32(d + 4);
    for (t = 0; t < ntrk && pos + 8 <= (uint32_t)len; t++) {
        uint32_t tlen = be32(d + pos + 4), i2 = pos + 8, end = pos + 8 + tlen;
        uint64_t tick = 0;
        uint8_t rs = 0;
        if (memcmp(d + pos, "MTrk", 4)) break;
        if (end > (uint32_t)len) end = (uint32_t)len;
        while (i2 < end) {
            uint8_t st;
            uint32_t n, start;
            int f0 = 0;
            tick += vlq(d, &i2, end);
            if (i2 >= end) break;
            st = d[i2];
            if (st == 0xFF) {
                uint8_t type = d[i2 + 1];
                i2 += 2;
                n = vlq(d, &i2, end);
                if (type == 0x51 && n == 3 && ntempo < 4096) {
                    tempos[ntempo].tick = tick;
                    tempos[ntempo].uspq = (uint32_t)d[i2] << 16 | d[i2 + 1] << 8 | d[i2 + 2];
                    ntempo++;
                }
                i2 += n;
                if (type == 0x2F) break;
                continue;
            }
            if (st == 0xF0 || st == 0xF7) {
                i2++;
                n = vlq(d, &i2, end);
                start = i2;
                f0 = st == 0xF0;
                i2 += n;
                rs = 0;
            } else {
                uint32_t need;
                if (st & 0x80) { rs = st; i2++; }
                if (!rs) { i2++; continue; }
                need = ((rs & 0xF0) == 0xC0 || (rs & 0xF0) == 0xD0) ? 1 : 2;
                {
                    uint8_t m[3];
                    m[0] = rs; m[1] = d[i2]; m[2] = need > 1 ? d[i2 + 1] : 0;
                    i2 += need;
                    if (nraw == rcap) { rcap = rcap ? rcap * 2 : 4096; raw = realloc(raw, rcap * sizeof *raw); }
                    raw[nraw].tick = tick; raw[nraw].f0 = 0; raw[nraw].order = nraw;
                    add_event(0, m, need + 1, 0);
                    raw[nraw].off = nev - 1;
                    nraw++;
                }
                continue;
            }
            if (nraw == rcap) { rcap = rcap ? rcap * 2 : 4096; raw = realloc(raw, rcap * sizeof *raw); }
            raw[nraw].tick = tick; raw[nraw].f0 = f0; raw[nraw].order = nraw;
            add_event(0, d + start, n, f0);
            raw[nraw].off = nev - 1;
            nraw++;
        }
        pos = pos + 8 + tlen;
    }
    qsort(tempos, ntempo, sizeof *tempos, cmp_tempo);
    for (i = 0; i < nraw; i++)
        evs[raw[i].off].t = tick_to_s(raw[i].tick, division);
    free(raw);
    return 1;
}

static int load_log(char *text)
{
    char *line = strtok(text, "\n");
    while (line) {
        char *p = line;
        double ms;
        uint8_t m[8192];
        uint32_t n = 0;
        while (isspace((unsigned char)*p)) p++;
        if (*p && *p != '#') {
            ms = strtod(p, &p);
            for (;;) {
                unsigned v;
                int used;
                while (isspace((unsigned char)*p)) p++;
                if (!*p || sscanf(p, "%2x%n", &v, &used) != 1) break;
                if (n < sizeof m) m[n++] = (uint8_t)v;
                p += used;
            }
            if (n)
                add_event(ms / 1000.0, m, n, 0);
        }
        line = strtok(0, "\n");
    }
    return 1;
}

static void put16(FILE *f, uint32_t v) { fputc(v & 255, f); fputc(v >> 8 & 255, f); }
static void put32(FILE *f, uint32_t v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

int main(int argc, char **argv)
{
    uint32_t rate = 44100, i, ev = 0, frames_total;
    double tail = 2.0;
    const char *in = 0, *outp = 0;
    int layout = MTV_CHAN_2_10, a;
    long len;
    uint8_t *d;
    FILE *f;
    char last_line[MTV_DISPLAY_CHARS + 1] = "";
    int16_t buf[2 * MTV_FM_BLOCK];
    uint64_t frame = 0;
    int32_t peak = 0;

    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "-r") && a + 1 < argc) rate = (uint32_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "-t") && a + 1 < argc) tail = atof(argv[++a]);
        else if (!strcmp(argv[a], "-l") && a + 1 < argc) layout = !strcmp(argv[++a], "1-8");
        else if (!in) in = argv[a];
        else outp = argv[a];
    }
    if (!in || !outp) {
        fprintf(stderr, "usage: midi2wav [-r rate] [-t tail_s] [-l 1-8] in.mid|in.log out.wav\n");
        return 2;
    }
    d = read_file(in, &len);
    if (!d) { perror(in); return 1; }
    if (!(len >= 4 && !memcmp(d, "MThd", 4) ? load_smf(d, len) : load_log((char *)d))) {
        fprintf(stderr, "%s: can't parse\n", in);
        return 1;
    }
    qsort(evs, nev, sizeof *evs, cmp_ev);
    mtv_synth_init(rate);
    mtv_synth_set_channel_layout(layout);
    f = fopen(outp, "wb");
    if (!f) { perror(outp); return 1; }
    frames_total = (uint32_t)(((nev ? evs[nev - 1].t : 0) + tail) * rate);
    frames_total = (frames_total + MTV_FM_BLOCK - 1) / MTV_FM_BLOCK * MTV_FM_BLOCK;
    fwrite("RIFF", 1, 4, f); put32(f, 36 + frames_total * 4); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, rate); put32(f, rate * 4); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, frames_total * 4);
    while (frame < frames_total) {
        while (ev < nev && evs[ev].t * rate <= (double)frame) {
            mtv_synth_midi_in(bytes + evs[ev].off, evs[ev].len);
            ev++;
        }
        mtv_synth_render(buf, MTV_FM_BLOCK);
        for (i = 0; i < 2 * MTV_FM_BLOCK; i++) {
            int32_t s = buf[i] < 0 ? -buf[i] : buf[i];
            if (s > peak) peak = s;
            put16(f, (uint16_t)buf[i]);
        }
        if (strcmp(last_line, mtv_synth_ui()->line) && memcmp(mtv_synth_ui()->line + 10, "|vol:", 5)) {
            printf("%8.3f s  [%s]\n", (double)frame / rate, mtv_synth_ui()->line);
        }
        strcpy(last_line, mtv_synth_ui()->line);
        frame += MTV_FM_BLOCK;
    }
    fclose(f);
    {
        const mtv_ui_t *u = mtv_synth_ui();
        printf("%u events, %.1f s, peak %d (%.1f dBFS), stolen %u, dropped notes %u, "
               "checksum errors %u, sysex dropped %u, midi dropped %u\n",
               nev, (double)frames_total / rate, peak, peak ? 20.0 * log10((double)peak / 32767.0) : -99.0,
               u->voices_stolen, u->notes_dropped, u->checksum_errors, u->sysex_dropped, u->midi_dropped);
    }
    return 0;
}
