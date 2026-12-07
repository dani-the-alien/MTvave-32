/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 front panel screen: see screen.h. */
#include "screen.h"
#include "font5x7.h"

/* ------------------------------------------------------------- colours --- */
#define C_BG       SCR_RGB(4, 8, 4)          /* the screen around the panel */
#define C_PANEL    SCR_RGB(10, 26, 9)        /* the LCD glass: very dark green */
#define C_BEZEL    SCR_RGB(36, 60, 32)
#define C_DOT_OFF  SCR_RGB(20, 44, 17)       /* unlit dots, faintly visible as on a real panel */
#define C_DOT_ON   SCR_RGB(184, 236, 52)     /* yellow-green */
#define C_SEG_OFF  SCR_RGB(22, 34, 22)
#define C_SEG_LO   SCR_RGB(64, 200, 64)
#define C_SEG_MID  SCR_RGB(230, 200, 40)
#define C_SEG_HI   SCR_RGB(236, 64, 40)
#define C_LABEL    SCR_RGB(140, 176, 120)
#define C_DIM      SCR_RGB(80, 100, 72)

/* ------------------------------------------------------------- layout --- */
#define PANEL_X 2u
#define PANEL_Y 4u
#define PANEL_W 236u
#define PANEL_H 80u

#define MET_X0 7u            /* first meter's left edge */
#define MET_PITCH 26u        /* 9 meters: 7 + 8 * 26 + 18 = 233 */
#define MET_W 18u
#define MET_SEGS 16u
#define MET_SEG_H 4u
#define MET_SEG_GAP 1u
#define MET_TOP 92u          /* top of the highest segment */
#define MET_BOT (MET_TOP + MET_SEGS * (MET_SEG_H + MET_SEG_GAP))   /* 172 */
#define LBL_Y (MET_BOT + 3u) /* 175: labels 1..8 R, 14 px tall */
#define ST_Y0 198u           /* status line 1 */
#define ST_Y1 218u           /* status line 2 */

typedef struct {
    uint8_t pitch, dot, gap, cols, rows;
    uint16_t x0, y0, row_step;
} dm_geom_t;

/* two rows of ten: 5 x 4 + 3 = 23 px a character, 10 x 23 - 3 = 227 px; rows 28 px, 8 apart */
static const dm_geom_t G_2X10 = {4, 3, 3, 10, 2, 6, 13, 36};
/* one row of twenty: 5 x 2 + 1 = 11 px a character, 20 x 11 - 1 = 219 px (12 px would not fit the glass) */
static const dm_geom_t G_1X20 = {2, 2, 1, 20, 1, 10, 37, 0};
/* the boot screen's name: like 2x10 */
static const dm_geom_t G_BOOT = {4, 3, 3, 9, 1, 18, 72, 0};

static const dm_geom_t *geom = &G_2X10;   /* the layout on the panel now */
static int sel_mode = SCR_LINE_AUTO;

/* -------------------------------------------------------------- cache --- */
static struct {
    uint8_t valid;
    char line[SCR_CHARS];
    uint8_t segs[SCR_PARTS];
    char st[2][SCR_CHARS];
    uint16_t st_col[2][SCR_CHARS];
} shown;

void scr_set_line_mode(int mode)
{
    sel_mode = mode >= 0 && mode < SCR_LINE_MODES ? mode : SCR_LINE_AUTO;
    shown.valid = 0;
}

int scr_line_mode(void) { return sel_mode; }

/* centre s[0..n) in a row of w characters */
static void put_centred(char *row, uint32_t w, const char *s, uint32_t n)
{
    uint32_t i, pad = (w - n) / 2u;
    for (i = 0; i < w; i++)
        row[i] = i >= pad && i < pad + n ? s[i - pad] : ' ';
}

int scr_arrange_line(int mode, const char *in, char out[SCR_CHARS])
{
    char s[SCR_CHARS];
    uint32_t i, a = 0, b = SCR_CHARS, n, best = SCR_CHARS;
    for (i = 0; i < SCR_CHARS; i++)
        s[i] = in[i] && (uint8_t)in[i] >= 32u ? in[i] : ' ';
    if (mode != SCR_LINE_AUTO) {
        for (i = 0; i < SCR_CHARS; i++)
            out[i] = s[i];
        return mode == SCR_LINE_1X20 ? SCR_LINE_1X20 : SCR_LINE_2X10;
    }
    while (a < SCR_CHARS && s[a] == ' ')
        a++;
    while (b > a && s[b - 1u] == ' ')
        b--;
    n = b - a;
    if (n <= 10u) {                                /* fits one short row: centred on the first */
        put_centred(out, 10u, s + a, n);
        put_centred(out + 10u, 10u, s, 0);
        return SCR_LINE_2X10;
    }
    /* the space that splits the text into two rows of at most 10, as evenly as can be */
    {
        uint32_t best_diff = SCR_CHARS;
        for (i = a + 1u; i + 1u < b; i++) {
            uint32_t j = i, l1 = i - a, l2, d;
            if (s[i] != ' ' || s[i - 1u] == ' ')
                continue;                          /* the first space of a run only */
            while (j < b && s[j] == ' ')
                j++;
            l2 = b - j;
            d = l1 > l2 ? l1 - l2 : l2 - l1;
            if (l1 <= 10u && l2 <= 10u && d < best_diff) {
                best = i;
                best_diff = d;
            }
        }
    }
    if (best == SCR_CHARS) {                       /* no such space: the single row, as sent */
        for (i = 0; i < SCR_CHARS; i++)
            out[i] = s[i];
        return SCR_LINE_1X20;
    }
    {
        uint32_t j = best;
        while (j < b && s[j] == ' ')
            j++;
        put_centred(out, 10u, s + a, best - a);
        put_centred(out + 10u, 10u, s + j, b - j);
    }
    return SCR_LINE_2X10;
}

void scr_invalidate(void) { shown.valid = 0; }

/* ------------------------------------------------------------ helpers --- */
static uint16_t mix565(uint16_t a, uint16_t b, uint32_t wa)   /* wa/256 of a */
{
    uint32_t ra = a >> 11, ga = (a >> 5) & 63u, ba = a & 31u;
    uint32_t rb = b >> 11, gb = (b >> 5) & 63u, bb = b & 31u;
    uint32_t wb = 256u - wa;
    return (uint16_t)((((ra * wa + rb * wb) >> 8) << 11) | (((ga * wa + gb * wb) >> 8) << 5) |
                      ((ba * wa + bb * wb) >> 8));
}

static const uint8_t *glyph(char c)
{
    uint8_t u = (uint8_t)c;
    if (u < FONT5X7_FIRST || u > FONT5X7_LAST)
        u = '?';
    return font5x7[u - FONT5X7_FIRST];
}

/* one dot-matrix character cell (5 x pitch + gap wide, 7 x pitch tall) into px */
#define DM_MAX_W (5u * 4u + 3u)
#define DM_MAX_H (7u * 4u)
static uint16_t cellbuf[DM_MAX_W * DM_MAX_H];

static void dm_cell(const dm_geom_t *g, char c, uint16_t *px)
{
    const uint8_t *gl = glyph(c);
    uint32_t w = 5u * g->pitch + g->gap, h = 7u * g->pitch, x, y;
    uint16_t on_c = mix565(C_DOT_ON, C_PANEL, 100), off_c = mix565(C_DOT_OFF, C_PANEL, 100);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            px[y * w + x] = C_PANEL;
    for (y = 0; y < 7u; y++) {
        for (x = 0; x < 5u; x++) {
            int lit = (gl[y] >> (4u - x)) & 1u;
            uint16_t full = lit ? C_DOT_ON : C_DOT_OFF, soft = lit ? on_c : off_c;
            uint32_t dx, dy, bx = x * g->pitch, by = y * g->pitch;
            for (dy = 0; dy < g->dot; dy++)
                for (dx = 0; dx < g->dot; dx++) {
                    /* a 3 x 3 dot with its corners blended into the glass reads as round */
                    int corner = g->dot >= 3u && (dx == 0 || dx == g->dot - 1u) && (dy == 0 || dy == g->dot - 1u);
                    px[(by + dy) * w + bx + dx] = corner ? soft : full;
                }
        }
    }
}

static int dm_put(const scr_io_t *io, const dm_geom_t *g, uint32_t col, uint32_t row, char c)
{
    uint32_t w = 5u * g->pitch + g->gap, h = 7u * g->pitch;
    uint32_t x = g->x0 + col * w, y = g->y0 + row * g->row_step;
    if (col == g->cols - 1u)
        w -= g->gap;                  /* the last cell: no gap past the panel's text area */
    dm_cell(g, c, cellbuf);
    if (w != 5u * g->pitch + g->gap) {            /* repack without the gap column(s) */
        uint32_t full = w + g->gap, i, j;
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++)
                cellbuf[j * w + i] = cellbuf[j * full + i];
    }
    return io->blit(x, y, w, h, cellbuf, sizeof cellbuf / sizeof cellbuf[0]);
}

/* plain pixel text, scale 1 or 2 (5x7 font, one column of space): 6 x scale px a character */
static uint16_t txtbuf[12u * 14u];
static int txt_char(const scr_io_t *io, uint32_t x, uint32_t y, char c, uint32_t scale, uint16_t fg, uint16_t bg)
{
    const uint8_t *gl = glyph(c);
    uint32_t w = 6u * scale, h = 7u * scale, i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            uint32_t gx = i / scale, gy = j / scale;
            txtbuf[j * w + i] = gx < 5u && ((gl[gy] >> (4u - gx)) & 1u) ? fg : bg;
        }
    return io->blit(x, y, w, h, txtbuf, sizeof txtbuf / sizeof txtbuf[0]);
}

static void txt(const scr_io_t *io, uint32_t x, uint32_t y, const char *s, uint32_t scale, uint16_t fg, uint16_t bg)
{
    while (*s && x + 6u * scale <= SCR_W) {
        txt_char(io, x, y, *s++, scale, fg, bg);
        x += 6u * scale;
    }
}

static uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static void txt_center(const scr_io_t *io, uint32_t y, const char *s, uint32_t scale, uint16_t fg, uint16_t bg)
{
    uint32_t w = slen(s) * 6u * scale;
    if (w > SCR_W)
        w = SCR_W;
    txt(io, (SCR_W - w) / 2u + scale / 2u, y, s, scale, fg, bg);
}

static void panel_frame(const scr_io_t *io, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    io->fill(x, y, w, h, C_BEZEL);
    io->fill(x + 1u, y + 1u, w - 2u, h - 2u, C_PANEL);
}

/* ---------------------------------------------------------- formatting --- */
static void put_num(char *d, uint32_t v, uint32_t width)   /* right-aligned, spaces in front */
{
    uint32_t i;
    for (i = width; i--;) {
        d[i] = (char)('0' + v % 10u);
        v /= 10u;
        if (!v) {
            while (i--)
                d[i] = ' ';
            break;
        }
    }
}

static void put_str(char *d, const char *s, uint32_t width)  /* left-aligned, padded */
{
    uint32_t i;
    for (i = 0; i < width; i++)
        d[i] = *s ? *s++ : ' ';
}

void scr_format_status(const scr_state_t *st, char l1[SCR_CHARS + 1], char l2[SCR_CHARS + 1])
{
    static const char *const REV[4] = {"ROOM", "HALL", "PLATE", "TAP"};
    uint32_t i;
    for (i = 0; i < SCR_CHARS; i++)
        l1[i] = l2[i] = ' ';
    l1[SCR_CHARS] = l2[SCR_CHARS] = 0;
    if (st->countdown) {
        /* "UPDATE MODE IN 3 s  " */
        put_str(l1, "UPDATE MODE IN", 14);
        put_num(l1 + 15, st->countdown, 1);
        put_str(l1 + 17, "s", 1);
    } else {
        /* "V12/16 CPU 43% PK 58" */
        l1[0] = 'V';
        put_num(l1 + 1, st->voices, 2);
        l1[3] = '/';
        put_num(l1 + 4, st->nvoices, 2);
        if (l1[4] == ' ') { l1[4] = l1[5]; l1[5] = ' '; }
        put_str(l1 + 7, "CPU", 3);
        put_num(l1 + 10, st->cpu > 199 ? 199 : st->cpu, 3);
        l1[13] = '%';
        put_str(l1 + 15, "PK", 2);
        put_num(l1 + 17, st->cpu_peak > 199 ? 199 : st->cpu_peak, 3);
    }
    /* "PLATE 2-10 VOL100 U*" */
    put_str(l2, REV[st->reverb_mode & 3u], 5);
    put_str(l2 + 6, st->layout ? "1-8" : "2-10", 4);
    if (st->octave != 2) {            /* keyboard octave shown while shifted: "PLATE 2-10 OCT-1 U*" */
        put_str(l2 + 11, "OCT", 3);
        l2[14] = st->octave < 2 ? '-' : '+';
        l2[15] = (char)('0' + (st->octave < 2 ? 2 - st->octave : st->octave - 2));
    } else {
        put_str(l2 + 11, "VOL", 3);
        put_num(l2 + 14, st->volume > 100 ? 100 : st->volume, 3);
    }
    l2[18] = st->usb ? 'U' : ' ';
    l2[19] = st->warn ? '!' : st->midi_activity ? '*' : ' ';
}

uint32_t scr_meter_segments(uint8_t level)
{
    /* the synth holds a sounding part at 128 and lets it decay from there: 128 and up is full scale */
    uint32_t s = ((uint32_t)level * MET_SEGS + 64u) / 128u;
    return s > MET_SEGS ? MET_SEGS : s;
}

static uint16_t seg_color(uint32_t i)        /* i = 0 bottom */
{
    return i >= MET_SEGS - 2u ? C_SEG_HI : i >= MET_SEGS - 6u ? C_SEG_MID : C_SEG_LO;
}

static void meter_draw(const scr_io_t *io, uint32_t p, uint32_t from, uint32_t to)   /* segments [from, to) */
{
    uint32_t i, have = shown.segs[p], x = MET_X0 + p * MET_PITCH;
    for (i = from; i < to; i++) {
        uint32_t y = MET_BOT - (i + 1u) * (MET_SEG_H + MET_SEG_GAP);
        io->fill(x, y, MET_W, MET_SEG_H, i < have ? seg_color(i) : C_SEG_OFF);
    }
}

/* -------------------------------------------------------------- screens --- */
void scr_boot(const scr_io_t *io, const char *version, const char *note)
{
    static const char NAME[] = "MTvave-32";
    uint32_t i;
    io->fill(0, 0, SCR_W, SCR_H, C_BG);
    panel_frame(io, 8, 56, 224, 60);
    for (i = 0; NAME[i] && i < G_BOOT.cols; i++)
        dm_put(io, &G_BOOT, i, 0, NAME[i]);
    txt_center(io, 132, version, 2, SCR_COL_TEXT, C_BG);
    txt_center(io, 156, "FM sound module", 2, C_LABEL, C_BG);
    if (note && *note)
        txt_center(io, 184, note, 1, SCR_COL_WARN, C_BG);
    txt_center(io, 216, "Hold OCT- + OCT+ 5 s: update mode", 1, C_DIM, C_BG);
    shown.valid = 0;
}

void scr_main_begin(const scr_io_t *io)
{
    static const char LBL[SCR_PARTS] = {'1', '2', '3', '4', '5', '6', '7', '8', 'R'};
    uint32_t p;
    io->fill(0, 0, SCR_W, SCR_H, C_BG);
    panel_frame(io, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    for (p = 0; p < SCR_PARTS; p++) {
        uint32_t x = MET_X0 + p * MET_PITCH;
        io->fill(x - 1u, MET_TOP - 2u, MET_W + 2u, MET_BOT - MET_TOP + 2u, C_BG);
        txt_char(io, x + 3u, LBL_Y, LBL[p], 2, C_LABEL, C_BG);
    }
    io->fill(0, ST_Y0 - 5u, SCR_W, 1, C_BEZEL);
    shown.valid = 0;
}

uint32_t scr_update(const scr_io_t *io, const scr_state_t *st, uint32_t budget)
{
    static char line_now[SCR_CHARS];
    uint32_t used = 0, i, p, k;
    char l[2][SCR_CHARS + 1];
    uint16_t col[2];
    if (!shown.valid) {              /* nothing on the panel matches: draw it all, item by item */
        for (i = 0; i < SCR_CHARS; i++)
            shown.line[i] = 0;       /* (never a printable character) */
        for (p = 0; p < SCR_PARTS; p++)
            shown.segs[p] = 0xFF;
        for (k = 0; k < 2u; k++) {
            for (i = 0; i < SCR_CHARS; i++) {
                shown.st[k][i] = 0;
                shown.st_col[k][i] = 0;
            }
        }
        shown.valid = 1;
    }
    /* 1. the dot-matrix line, laid out for the selected mode; a change of layout repaints the glass */
    {
        char arranged[SCR_CHARS];
        const dm_geom_t *want = scr_arrange_line(sel_mode, st->line, arranged) == SCR_LINE_1X20 ? &G_1X20 : &G_2X10;
        if (want != geom) {
            geom = want;
            io->fill(PANEL_X + 1u, PANEL_Y + 1u, PANEL_W - 2u, PANEL_H - 2u, C_PANEL);
            for (i = 0; i < SCR_CHARS; i++)
                shown.line[i] = 0;
            used++;
        }
        for (i = 0; i < SCR_CHARS; i++)
            line_now[i] = arranged[i];
    }
    for (i = 0; i < SCR_CHARS && used < budget; i++) {
        char c = line_now[i];
        uint32_t per = geom->cols;
        if (c == shown.line[i])
            continue;
        dm_put(io, geom, i % per, i / per, c);
        shown.line[i] = c;
        used++;
    }
    /* 2. the meters */
    for (p = 0; p < SCR_PARTS && used < budget; p++) {
        uint32_t want = scr_meter_segments(st->meter[p]), have = shown.segs[p];
        if (want == have)
            continue;
        if (have == 0xFFu) {
            shown.segs[p] = (uint8_t)want;
            meter_draw(io, p, 0, MET_SEGS);
        } else {
            shown.segs[p] = (uint8_t)want;
            meter_draw(io, p, want < have ? want : have, want < have ? have : want);
        }
        used++;
    }
    /* 3. the status lines, character by character */
    scr_format_status(st, l[0], l[1]);
    col[0] = st->countdown ? SCR_COL_WARN : SCR_COL_TEXT;
    col[1] = SCR_COL_TEXT;
    for (k = 0; k < 2u; k++) {
        for (i = 0; i < SCR_CHARS && used < budget; i++) {
            uint16_t c = k == 1 && i == 19 && st->warn ? SCR_COL_WARN : col[k];
            if (l[k][i] == shown.st[k][i] && c == shown.st_col[k][i])
                continue;
            txt_char(io, i * 12u, k ? ST_Y1 : ST_Y0, l[k][i], 2, c, C_BG);
            shown.st[k][i] = l[k][i];
            shown.st_col[k][i] = c;
            used++;
        }
    }
    return used;
}

void scr_message(const scr_io_t *io, const char *title, const char *sub, int bar, uint16_t color)
{
    io->fill(0, 0, SCR_W, SCR_H, C_BG);
    txt_center(io, 92, title, 2, color, C_BG);
    if (sub && *sub)
        txt_center(io, 120, sub, 2, SCR_COL_TEXT, C_BG);
    if (bar >= 0) {
        uint32_t w = (uint32_t)(bar > 100 ? 100 : bar) * 200u / 100u;
        io->fill(20, 150, 200, 10, C_SEG_OFF);
        if (w)
            io->fill(20, 150, w, 10, color);
    }
    shown.valid = 0;
}
