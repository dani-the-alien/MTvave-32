/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 on the M-VAVE FM-1: the device layer over felucca-bsp (device/bsp, MPL-2.0, included here
 * as the BSP's single compilation unit) and the portable core (core/, linked as separate objects).
 *
 * Contexts
 *   ALNK0 interrupt (priority 3)   audio: each free half buffer, mtv_synth_render (the synth's consumer
 *                                  side and its whole state), measured with TIMER4 (and the cycle counter
 *                                  in the perf build); RQ1 replies go into out_q.
 *   TIMER5 interrupt (priority 4)  10 kHz: key scan, ms, and at 2 kHz the TRS UART and USB (usb_poll).
 *                                  It outranks ALNK0 and nests into the render; usb_poll is then deferred
 *                                  to the next tick outside the render (as the BSP's contract wants SIE
 *                                  access in one place). Every byte the synth gets is pushed from here:
 *                                  USB (usb.c hands each event packet to FELUCCA_MIDI_IN_RAW), TRS (DMA
 *                                  ring), and the panel's own messages (loc_q, filled by the main loop),
 *                                  merged by midi_merge.c: TIMER5 is the synth ring's single producer.
 *   main loop                      screen, keys, the update handshake (ota_service) and sessions, UBOOT.
 *
 * Flash: never written in normal running. The flash driver may write only the update staging area
 * (0xE0000..0xE5000, chip/ota.c's OTA_AREA: FM1_FLASH_WRITE_REGIONS below), during an update session the
 * installer starts, and at boot to clear what an interrupted update left there (ota_boot_cleanup). */
#include <stdint.h>
#include "version.h"

/* ---------------------------------------------------- build options --- */
#ifndef MTV_PERF_CYCLES
#define MTV_PERF_CYCLES 0          /* 1: also count CPU cycles per render (fm1_perf.h; sets DBG_CON, see there) */
#endif
#ifndef MTV_POT_VOLUME
#define MTV_POT_VOLUME 1           /* 1: turning the MASTER knob sets the master volume */
#endif
#ifndef MTV_PANEL_BGR
#define MTV_PANEL_BGR 0            /* 1: switch the panel to BGR order after the BSP's RGB set-up, for a unit whose
                                    * red and blue come out swapped (not seen yet: on fw-test-1's unit RGB is right) */
#endif
#ifndef MTV_LINE_MODE
#define MTV_LINE_MODE 2            /* power-on layout of the 20-character line (screen.h): 0 two rows of 10,
                                    * 1 one row of 20, 2 AUTO (word-wrapped 2 x 10, else 1 x 20) */
#endif
#ifndef MTV_UNIT_ID
#define MTV_UNIT_ID 0x10u          /* the synth's device id (the MT-32's default) */
#endif
#ifndef MTV_CONSOLE
#define MTV_CONSOLE 1              /* 1: a USB serial console (CDC-ACM) beside MIDI: a status log (dev builds) */
#endif
#ifndef MTV_UAC
#define MTV_UAC 0                  /* 1: a USB sound card input: the synth's stereo output to the computer */
#endif

/* ------------------------------------------- the BSP, configured here --- */
#define HALF_FRAMES 256u           /* audio: frames a half buffer, 5.8 ms at ~44,117.6 Hz (usb.c's UAC uses it) */
#define FELUCCA_CDC MTV_CONSOLE    /* the console: an IAD composite, MIDI + CDC-ACM (chip/usb.c) */
#define FELUCCA_UAC MTV_UAC        /* USB audio input (UAC1), 16-bit stereo at 44.1 kHz, asynchronous */
#define FELUCCA_UAC_48K 0          /* 44.1 kHz only: 48 kHz would need uac_fir.h (not in the BSP) and a resampler */
#define FELUCCA_UAC_MIDI_LAST 1    /* macOS 13-15 find the audio device only with MIDI the last interface (#67) */
#define FELUCCA_UAC_DEEP 1         /* a half more in usb.c's ring (+5.8 ms): our renders may take over 40 % */
#define FELUCCA_OTA 1              /* the update entry (M-UPGRADE over USB-MIDI): must stay on */
#define FELUCCA_ID MTV_FW_ID
#define FELUCCA_USB_MANUFACTURER "MTvave-32"
#define FELUCCA_USB_PRODUCT "FM-1 MTvave-32"  /* "FM-1" first: felucca-bsp's fm1_install.py (and Felucca's tools) find the device by it */
#define FELUCCA_MIDI_IN_RAW(pkt) dev_usb_raw(pkt)
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
/* the only flash the firmware may write: chip/ota.c's staging area for the package's update loader */
#define FM1_FLASH_WRITE_REGIONS(X) X(0xE0000u, 0xE5000u)
static void dev_usb_raw(uint32_t pkt);

#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_timer.h"
#include "fm1_input.h"
#include "fm1_adc.h"
#include "fm1_lcd.h"
#include "fm1_audio.h"
#include "fm1_uart.h"
#include "fm1_perf.h"
#include "fm1_flash.h"
#include "fm1_clock.h"
#include "libc.c"
#include "usb.c"
#include "ota.c"

_Static_assert(OTA_AREA == 0xE0000u && OTA_AREA_LEN == 0x5000u, "FM1_FLASH_WRITE_REGIONS must cover OTA_AREA");

/* ------------------------------------------------------------- ours --- */
#include "mtv_synth.h"
#include "mtv_patches.h"
#ifdef MTV_PROFILE
#include "mt32_mem.h"
#include "mtv_translate.h"
#endif
#include "mtv_device_api.h"
#include "midi_merge.h"
#include "keys.h"
#include "screen.h"

extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _rt_start[], _rt_end[], _rt_load[];
extern void isr_timer5(void), isr_alnk0(void);
void fm1_spi1_irq(void) {}        /* fm1_isr.S's weak isr_spi1 calls it: defined so the call links (unused) */

/* boot guard: two boots in a row that never reach the main loop's healthy point enter UBOOT, so a
 * build that hangs or crashes at start can still be replaced (fm1_rescue / the chip's update mode) */
static volatile struct { uint32_t magic, pending, failed; } guard __attribute__((section(".noinit")));
#define GUARD_MAGIC 0x4D545631u    /* "MTV1" */
#define HEALTHY_MS 3000u

/* ---------------------------------------------------------------- audio --- */
#define HALF_WORDS (HALF_FRAMES * FM1_AUDIO_CHANNELS)
#define HALF_TICKS (HALF_FRAMES * FM1_AUDIO_RATE_DEN)      /* TIMER4 ticks a half: 139,264 */
#define SYNTH_RATE ((FM1_AUDIO_RATE_NUM + FM1_AUDIO_RATE_DEN / 2u) / FM1_AUDIO_RATE_DEN)   /* 44118 */
_Static_assert(HALF_FRAMES % MTV_FM_BLOCK == 0, "a half is whole render blocks");
_Static_assert(HALF_TICKS % 256u == 0, "the load arithmetic below");

static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));
static int16_t rbuf[2u * HALF_FRAMES];
static volatile uint8_t in_audio;                  /* the render runs: TIMER5 defers USB */
static volatile uint32_t t5_nested;                /* TIMER4 ticks TIMER5 spent nested in this render */
static volatile uint8_t req_layout = 0xFFu;        /* main -> audio: apply this channel layout */
static int audio_rc;                               /* fm1_audio_init_checked's last result */

static volatile struct {
    uint32_t halves;              /* rendered */
    uint32_t late;                /* the DMA had moved on when the render finished */
    uint32_t last, max;           /* render ticks (TIMER4, nested TIMER5 left out) */
    uint32_t avg_q8;              /* load, % x 256, ~0.1 s average */
    uint32_t win_max, peak;       /* load % : this second's highest, the last second's */
    uint32_t win_n;
    uint32_t cyc_last, cyc_max;   /* cycles a render (MTV_PERF_CYCLES: nested TIMER5 included) */
    uint32_t mhz;                 /* measured core clock (MTV_PERF_CYCLES) */
    uint32_t uac_last;            /* ticks uac_tap took (MTV_UAC), inside the render's figure */
    uint32_t nested_last;         /* ticks TIMER5 spent nested in the last render (the UAC's packets among them) */
} perf;

#ifdef MTV_PROFILE
/* where the render time goes (MTV_PROFILE builds): mtv_synth_render marks each section of each block */
static struct {
    uint32_t acc[MTV_PROF_N];     /* ticks per section since the last report */
    uint32_t t, cur, halves, voice_blocks;
} prof;
void mtv_profile_mark(int section)
{
    uint32_t t = fm1_ticks();
    if (prof.cur < MTV_PROF_N)
        prof.acc[prof.cur] += t - prof.t;
    prof.t = t;
    prof.cur = (uint32_t)section;
}
#endif

void fm1_alnk0_irq(void)                           /* via isr_alnk0 (chip/fm1_isr.S) */
{
    uint8_t p;
    in_audio = 1;
    p = fm1_audio_pending();
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t t0 = fm1_ticks(), half = fm1_audio_free_half(), i, dt, pct;
        uint32_t c0 = MTV_PERF_CYCLES ? fm1_perf_cycles() : 0u;
        int32_t *o = abuf + half * HALF_WORDS;
        t5_nested = 0;
        if (req_layout != 0xFFu) {                 /* (here: the synth's state is this context's) */
            mtv_synth_set_channel_layout(req_layout);
            req_layout = 0xFFu;
        }
#if MTV_UAC
        uac_render_start();                        /* (is a host recording? room in usb.c's ring?) */
#endif
#ifdef MTV_PROFILE
        prof.cur = MTV_PROF_N;                     /* nothing counted until the first mark */
#endif
        mtv_synth_render(rbuf, HALF_FRAMES);
#ifdef MTV_PROFILE
        prof.cur = MTV_PROF_N;                     /* (the time after the last block's IDLE mark: not ours) */
        prof.halves++;
        prof.voice_blocks += mtv_synth_ui()->voices_used * (HALF_FRAMES / MTV_FM_BLOCK);
#endif
        for (i = 0; i < HALF_WORDS; i++)
            o[i] = (int32_t)rbuf[i] * 256;         /* PCM16 -> the DMA's Q23 in 32 bits */
        fm1_audio_ack_half();
#if MTV_UAC
        {
            uint32_t u0 = fm1_ticks();
            uac_tap(o, HALF_FRAMES);               /* the same half to the USB audio ring (TIMER5 sends it) */
            perf.uac_last = fm1_ticks() - u0;
        }
#endif
        perf.nested_last = t5_nested;
        dt = fm1_ticks() - t0 - t5_nested;
        if (MTV_PERF_CYCLES) {
            perf.cyc_last = fm1_perf_cycles() - c0;
            if (perf.cyc_last > perf.cyc_max)
                perf.cyc_max = perf.cyc_last;
        }
        if (fm1_audio_free_half() != half)
            perf.late++;
        perf.halves++;
        perf.last = dt;
        if (dt > perf.max)
            perf.max = dt;
        /* % x 256 = dt x 100 / (HALF_TICKS / 256) = dt x 100 / 544 (32-bit: dt capped at ten halves) */
        pct = (dt > 10u * HALF_TICKS ? 10u * HALF_TICKS : dt) * 100u / (HALF_TICKS / 256u);
        perf.avg_q8 = perf.avg_q8 + (pct >> 4) - (perf.avg_q8 >> 4);       /* 1/16 a half: ~0.1 s */
        if (pct >> 8 > perf.win_max)
            perf.win_max = pct >> 8;
        if (++perf.win_n >= 172u) {                /* ~1 s of halves */
            perf.peak = perf.win_max;
            perf.win_max = 0;
            perf.win_n = 0;
        }
    }
    in_audio = 0;
}

static int audio_start(void)                       /* interrupts off */
{
    audio_rc = fm1_audio_init_checked(abuf, sizeof abuf / sizeof abuf[0], HALF_WORDS, FM1_AUDIO_RATE, isr_alnk0, 3);
    return audio_rc;
}

static void audio_stop(void)
{
    fm1_irq_off();
    fm1_audio_stop();
    fm1_irq_on();
}

/* ----------------------------------------------------- MIDI plumbing --- */
static mm_t mm;

/* the synth -> USB (RQ1 replies): bytes from the audio context, packed and sent from TIMER5 */
#define OUT_Q 4096u
static uint8_t out_q[OUT_Q];
static volatile uint32_t oq_w, oq_r, out_dropped;
static mo_pack_t mo;
static uint32_t mo_pkt_held;
static uint8_t mo_have;

static void synth_out(const uint8_t *b, uint32_t n)   /* audio context; whole messages or nothing */
{
    uint32_t w = oq_w, i;
    if (OUT_Q - (w - oq_r) < n) {
        out_dropped++;
        return;
    }
    for (i = 0; i < n; i++)
        out_q[(w + i) % OUT_Q] = b[i];
    RING_PUBLISH();
    oq_w = w + n;
}

static void out_pump(void)                         /* TIMER5, after usb_poll */
{
    uint32_t r = oq_r, w = oq_w;
    if (!usb.config) {                             /* no host: nothing to send to */
        oq_r = w;
        mo_have = 0;
        mo_init(&mo);
        return;
    }
    for (;;) {
        if (mo_have) {
            if (!midi_out_try(mo_pkt_held))
                break;                             /* usb.c's ring is full: next poll */
            mo_have = 0;
        }
        if (r == w)
            break;
        if (mo_feed(&mo, out_q[r % OUT_Q], &mo_pkt_held))
            mo_have = 1;
        r++;
    }
    oq_r = r;
}

/* the panel's own messages (keys, volume, panic) -> the merge: main loop -> TIMER5, framed [n][bytes] */
#define LOC_Q 1024u
static uint8_t loc_q[LOC_Q];
static volatile uint32_t lq_w, lq_r, loc_dropped;

static void local_send(const uint8_t *m, uint32_t n)  /* main loop */
{
    uint32_t w = lq_w, i;
    if (!n || n > 255u || LOC_Q - (w - lq_r) < n + 1u) {
        loc_dropped++;
        return;
    }
    loc_q[w % LOC_Q] = (uint8_t)n;
    for (i = 0; i < n; i++)
        loc_q[(w + 1u + i) % LOC_Q] = m[i];
    RING_PUBLISH();
    lq_w = w + n + 1u;
}

static void local_drain(uint32_t now)              /* TIMER5: whole messages, only while no SysEx streams */
{
    uint32_t r = lq_r;
    while (r != lq_w && !mm_busy(&mm)) {
        uint32_t n = loc_q[r % LOC_Q], i;
        if (mtv_synth_midi_space() < n + 64u)
            break;
        for (i = 0; i < n; i++)
            mm_byte(&mm, MM_LOCAL, loc_q[(r + 1u + i) % LOC_Q], now);
        r += n + 1u;
    }
    lq_r = r;
}

/* TRS MIDI IN: UART1 RX DMA into a ring, polled at 2 kHz (fm1_uart.h) */
#define TRS_RING 256u
static volatile uint8_t trs_ring[TRS_RING] __attribute__((aligned(16)));
static uint32_t trs_rd;
static volatile uint32_t trs_bytes, trs_lost;

static void trs_poll(uint32_t now)                 /* TIMER5 (also nested in the render) */
{
    uint32_t n = fm1_uart1_rx_take();
    if (n > TRS_RING) {                            /* (~80 ms of input missed: cannot happen at 2 kHz) */
        trs_lost += n - TRS_RING;
        trs_rd = (trs_rd + n - TRS_RING) % TRS_RING;
        n = TRS_RING;
        mm_lost(&mm, MM_TRS);
    }
    trs_bytes += n;
    while (n--) {
        mm_byte(&mm, MM_TRS, trs_ring[trs_rd], now);
        trs_rd = (trs_rd + 1u) % TRS_RING;
    }
}

/* USB: usb.c hands every EP1 OUT event packet here, in order, from usb_poll (TIMER5), before its own
 * handling (the UBOOT key, the M-UPGRADE frames), which goes on unchanged in parallel. */
static volatile uint8_t ota_running;
static void dev_usb_raw(uint32_t pkt)
{
    if (!ota_running)
        mm_usb_packet(&mm, pkt, fm1_ms);
}

/* USB back-pressure. usb.c takes an EP1 OUT packet only while its own 64-slot MIDI ring (midi_in_q) has
 * EP1_ROOM free; otherwise it leaves the packet in the FIFO (the host is NAKed) and retries at the next
 * poll. We take every packet through FELUCCA_MIDI_IN_RAW, so its ring's contents are never needed: we
 * empty it after each poll (we are its only consumer), or, while the synth's ring is short of room or
 * USB's messages wait behind another source's SysEx, leave it looking full so the next packet waits. */
#define USB_HOLD_SPACE 1024u                       /* bytes free in the synth ring below which USB waits */
static volatile uint32_t usb_holds;
static void usb_flow(void)                         /* TIMER5, right after usb_poll */
{
    int hold = !ota_running && (mtv_synth_midi_space() < USB_HOLD_SPACE || mm_pending(&mm, MM_USB) > MM_PEND - 48u);
    midi_in_overflow = 0;
    if (hold) {
        mi_r = mi_w - (MQ - EP1_ROOM + 1u);        /* EP1_ROOM - 1 free: ep1_take leaves the packet */
        usb_holds++;
    } else {
        mi_r = mi_w;
    }
}

static void synth_in(const uint8_t *b, uint32_t n)
{
    if (!ota_running)
        mtv_synth_midi_in(b, n);
}

/* ---------------------------------------------------------------- TIMER5 --- */
void fm1_timer5_irq(void)                          /* 10 kHz, via isr_timer5 */
{
    static uint32_t sub, last, acc, owed;
    uint32_t t0 = fm1_ticks(), usb_due;
    fm1_timer5_ack();
    fm1_input_tick();
    acc += t0 - last;
    last = t0;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        fm1_ms++;
    }
    usb_due = sub % 5u == 0u;
    if (usb_due)
        owed = 1;                                  /* 2 kHz: USB */
    if (sub % 5u == 2u)
        trs_poll(fm1_ms);                          /* 2 kHz: TRS, even during the render */
    if (++sub == 10u)
        sub = 0;
    if (in_audio) {
#if MTV_UAC
        if (usb_due)
            uac_service();                         /* a USB audio packet a ms cannot wait for the render (EP4 only) */
#endif
        t5_nested += fm1_ticks() - t0;
        return;
    }
    if (owed) {
        owed = 0;
        usb_poll();
        usb_flow();
        out_pump();
    }
    local_drain(fm1_ms);
    mm_poll(&mm, fm1_ms);
}

/* ------------------------------------------------------------- screen --- */
static volatile uint8_t lcd_err;
static int lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    int rc = fm1_lcd_fill_rect(x, y, w, h, c);
    if (rc == -1)
        lcd_err = 1;
    return rc;
}
static int lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px, uint32_t n)
{
    int rc = fm1_lcd_blit(x, y, w, h, px, n);
    if (rc == -1)
        lcd_err = 1;
    return rc;
}
static const scr_io_t lcd = {lcd_fill, lcd_blit};


/* the BSP's panel start-up, then the colour order this panel really has (MADCTL bit 3 = BGR) */
static int lcd_init(void)
{
    int rc = fm1_lcd_init();
#if MTV_PANEL_BGR
    static const uint8_t madctl = 0x08;
    if (!rc)
        rc = fm1_lcd_command(0x36, &madctl, 1);
#endif
    return rc;
}

static void lcd_recover(void)                      /* a transfer timed out: the driver switched SPI1 off */
{
    if (!lcd_err)
        return;
    lcd_err = 0;
    lcd_init();
    scr_main_begin(&lcd);
}

/* ----------------------------------------------- the update entry (ota.c) --- */
static uint8_t flash_ok;                           /* a known flash part: the update may write it */
static uint32_t ota_now_ms(void) { return fm1_ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n) { return fl_read(off, p, n); }
static void ota_show(uint32_t step, int32_t code)
{
    static const char *const STEP[7] = {"", "PACKAGE", "CHECK HEAD", "LOADER", "CONFIRM", "RESTART", ""};
    if (step < 9u) {
        scr_message(&lcd, "UPDATING", STEP[step < 7u ? step : 0], (int)(step > 5u ? 100u : step * 20u), SCR_COL_OK);
        return;
    }
    if (code == 1) {
        scr_message(&lcd, "UPDATE", "DRY RUN OK", 100, SCR_COL_OK);
    } else {
        char b[16] = "FAILED -";
        uint32_t v = (uint32_t)-code, k = 8;
        if (v >= 10u)
            b[k++] = (char)('0' + v / 10u % 10u);
        b[k++] = (char)('0' + v % 10u);
        b[k] = 0;
        scr_message(&lcd, "UPDATE", b, -1, SCR_COL_WARN);
    }
    fm1_delay_ms(1500);
}
static void ota_commit(const uint8_t *parm)
{
    guard.pending = 0;                             /* an intentional reset, not a failed boot */
    guard.failed = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);
}

static void enter_uboot(const char *why)          /* the chip's update mode (never returns) */
{
    audio_stop();
    scr_message(&lcd, "UPDATE MODE", why, -1, SCR_COL_WARN);
    guard.pending = 0;
    guard.failed = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_uboot();
}

static void update_session(void)                  /* the installer sent F0 22 24 35 7F F7 */
{
    if (!flash_ok) {
        scr_message(&lcd, "UPDATE REFUSED", "UNKNOWN FLASH", -1, SCR_COL_WARN);
        fm1_delay_ms(1500);
        return;
    }
    ota_running = 1;                               /* MIDI into the synth stops; no back-pressure */
    audio_stop();                                  /* flash erases stall XIP: no half-rendered audio */
    ota_session();                                 /* returns only when nothing was committed */
    fm1_irq_off();
    audio_start();
    fm1_irq_on();
    ota_running = 0;
}

/* a fault (fm1_irq.h): red screen, then reset; the record in fm1_crash survives for the next boot */
static void fm1_fault(const fm1_crash_t *c)
{
    static const char HEX[] = "0123456789ABCDEF";
    char b[16] = "PC ";
    uint32_t i;
    for (i = 0; i < 8u; i++)
        b[3 + i] = HEX[(c->pc >> (28u - 4u * i)) & 15u];
    b[11] = 0;
    scr_message(&lcd, "CRASH", b, -1, SCR_COL_WARN);
    fm1_delay_ms(1500);
    fm1_reboot();
}

/* -------------------------------------------------------------- console --- */
/* MTV_CONSOLE: the USB serial port (CDC-ACM; any baud rate) carries a status line once a second and a line
 * at each event (the display's text, SysEx errors, drops, panel actions). Main loop only: lines go into
 * usb.c's console ring, which usb_poll sends; while no terminal is open (DTR off) or the ring is full,
 * they are dropped (counted), never waited for. Keys typed: h help, p status now, z zero the maxima,
 * u update mode (UBOOT). */
static void display_cycle(void);
#if MTV_CONSOLE
static uint32_t con_lost;
static char con_buf[160];
static uint32_t con_n;
static void con_c(char c)
{
    if (con_n < sizeof con_buf)
        con_buf[con_n++] = c;
}
static void con_s(const char *s)
{
    while (*s)
        con_c(*s++);
}
static void con_u(uint32_t v)
{
    char b[10];
    uint32_t n = 0;
    do {
        b[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n)
        con_c(b[--n]);
}
static void con_kv(const char *k, uint32_t v)
{
    con_c(' ');
    con_s(k);
    con_c('=');
    con_u(v);
}
static void con_end(void)                          /* the line, whole or not at all */
{
    uint32_t w = co_w, i;
    con_c('\r');
    con_c('\n');
    if (!cdc.dtr || CO_N - (w - co_r) < con_n) {
        con_lost++;
    } else {
        for (i = 0; i < con_n; i++)
            cdc_out[(w + i) % CO_N] = (uint8_t)con_buf[i];
        RING_PUBLISH();
        co_w = w + con_n;
    }
    con_n = 0;
}
static void con_begin(const char *what)
{
    con_n = 0;
    con_u(fm1_ms / 1000u);
    con_c('.');
    con_c((char)('0' + fm1_ms / 100u % 10u));
    con_c(' ');
    con_s(what);
}
static void con_status(void)
{
    const mtv_ui_t *ui = mtv_synth_ui();
    uint32_t us = perf.last / FM1_TICKS_PER_US, max_us = perf.max / FM1_TICKS_PER_US;
    con_begin("stat");
    con_kv("cpu%", (perf.avg_q8 + 128u) >> 8);
    con_kv("pk%", perf.peak);
    con_kv("us", us);
    con_kv("max_us", max_us);
    con_kv("budget_us", HALF_TICKS / FM1_TICKS_PER_US);
    con_kv("late", perf.late);
    con_kv("v", ui->voices_used);
    con_kv("of", MTV_NVOICES);
    con_kv("stolen", ui->voices_stolen);
    con_kv("nodrop", ui->notes_dropped);
    con_end();
    con_begin("midi");
    con_kv("usb", mm.msgs[MM_USB]);
    con_kv("trs", mm.msgs[MM_TRS]);
    con_kv("sysex", mm.sysex_frames);
    con_kv("sx_drop", ui->sysex_dropped);
    con_kv("cks_err", ui->checksum_errors);
    con_kv("ring_drop", ui->midi_dropped);
    con_kv("lost", mm.lost_short + mm.lost_sysex);
    con_kv("trs_lost", trs_lost);
    con_kv("holds", usb_holds);
    con_kv("out_drop", out_dropped);
    con_kv("con_lost", con_lost);
    con_end();
    if (MTV_PERF_CYCLES || MTV_UAC) {
        con_begin("perf");
        con_kv("cyc", perf.cyc_last);
        con_kv("cyc_max", perf.cyc_max);
        con_kv("mhz", perf.mhz);
        con_kv("uac_us_x10", perf.uac_last * 10u / FM1_TICKS_PER_US);
        con_kv("nested_us", perf.nested_last / FM1_TICKS_PER_US);
        con_end();
    }
}
static void con_event(const char *what, uint32_t v)
{
    con_begin(what);
    con_kv("v", v);
    con_end();
}
static void con_lcd(const char *line)
{
    uint32_t i;
    con_begin("lcd \"");
    for (i = 0; i < SCR_CHARS && line[i]; i++)
        con_c(line[i] >= 32 && line[i] < 127 ? line[i] : '?');
    con_c('"');
    con_end();
}
#ifdef MTV_PROFILE
#define PROF_HELP ", f profile, b bench, t translation bench"
/* 'f': microseconds per audio half (256 frames, 5.8 ms) by section, averaged since the last 'f', and the
 * FM render's cost per voice-block (32 samples) */
static void prof_report(void)
{
    static const char *const NAME[MTV_PROF_N] = {"midi", "fm", "pcm", "reverb", "out", "idle"};
    uint32_t a[MTV_PROF_N], h, vb, k, f = irq_save();
    for (k = 0; k < MTV_PROF_N; k++) {
        a[k] = prof.acc[k];
        prof.acc[k] = 0;
    }
    h = prof.halves;
    vb = prof.voice_blocks;
    prof.halves = prof.voice_blocks = 0;
    irq_restore(f);
    con_begin("profile");
    con_kv("halves", h);
    if (h) {
        for (k = 0; k < MTV_PROF_N; k++)
            con_kv(NAME[k], a[k] / h / FM1_TICKS_PER_US);              /* us per half */
        con_kv("fm_per_voiceblock_us_x10", vb ? a[MTV_PROF_FM] * 10u / vb / FM1_TICKS_PER_US : 0u);
        con_kv("half_budget_us", HALF_TICKS / FM1_TICKS_PER_US);
    }
    con_end();
}

/* 'b': the FM engine alone, outside the audio interrupt: four voices of a preset each, 20 blocks at a time
 * with interrupts off (the engine is not re-entrant; the audio may skip a half meanwhile), the best of ten.
 * Prints microseconds per voice-block x 10 per algorithm. */
static void bench(void)
{
    static mtv_fm_voice_t bv[4];
    static int32_t bb[MTV_FM_BLOCK];
    static const struct { uint8_t prog; const char *name; } B[] = {
        {0, "bench_alg5_piano"}, {9, "bench_alg32_organ"}, {24, "bench_alg2_brass"}, {48, "bench_alg5_strings"},
    };
    static const uint8_t NOTE[4] = {48, 55, 60, 64};
    uint32_t b, v, rep, blk;
    for (b = 0; b < sizeof B / sizeof B[0]; b++) {
        const uint8_t *p = mtv_preset_patch[B[b].prog];
        uint32_t best = 0xFFFFFFFFu;
        for (rep = 0; rep < 10u; rep++) {
            uint32_t f = irq_save(), t0;
            if (rep == 0)
                for (v = 0; v < 4u; v++) {
                    memset(&bv[v], 0, sizeof bv[v]);
                    mtv_fm_voice_start(&bv[v], p, NOTE[v], 100);
                }
            t0 = fm1_ticks();
            for (blk = 0; blk < 20u; blk++)
                for (v = 0; v < 4u; v++)
                    mtv_fm_voice_render(&bv[v], p, bb, 0, 0);
            t0 = fm1_ticks() - t0;
            irq_restore(f);
            if (t0 < best)
                best = t0;
            fm1_wdt_feed();
        }
        con_begin(B[b].name);
        con_kv("us_per_voiceblock_x10", best * 10u / 80u / FM1_TICKS_PER_US);
        con_end();
    }
}

/* 't': one LA timbre (four synth partials at different pitches) translated to FM, with interrupts off, the
 * best of ten: with the direct ratio fit, and with the full 32 x 100 search it replaced. Microseconds x 10.
 * (A memory timbre is translated once and then cached; this is the cost of that once, or of a timbre
 * temp write.) */
static void translate_bench(void)
{
    static uint8_t t[MT32_TIMBRE_SIZE], pa[MTV_FM_PATCH_SIZE];
    static const char *const NAME[2] = {"translate_direct", "translate_full_search"};
    uint32_t k, mode, rep;
    memset(t, 0, sizeof t);
    memcpy(t + TC_NAME, "Bench Tone", 10);
    t[TC_MUTE] = 15;
    for (k = 0; k < 4u; k++) {
        uint8_t *q = t + MT32_TIMBRE_COMMON + k * MT32_PARTIAL_SIZE;
        q[WG_COARSE] = (uint8_t)(36 + 7 * k);      /* C, G, D, A: four different ratios */
        q[WG_FINE] = (uint8_t)(50 + 3 * k);
        q[WG_KEYFOLLOW] = 11;
        q[WG_WAVEFORM] = (uint8_t)(k & 1u);
        q[TVF_CUTOFF] = (uint8_t)(50 + 10 * k);
        q[TVF_ENVDEPTH] = 40;
        q[TVA_LEVEL] = 100;
        q[TVA_TIME1 + 1] = q[TVA_TIME1 + 2] = q[TVA_TIME1 + 3] = q[TVA_TIME1 + 4] = 20;
        q[TVA_LEVEL1] = q[TVA_LEVEL1 + 1] = q[TVA_LEVEL1 + 2] = q[TVA_LEVEL1 + 3] = 100;
    }
    for (mode = 0; mode < 2u; mode++) {
        uint32_t best = 0xFFFFFFFFu;
        for (rep = 0; rep < 10u; rep++) {
            uint32_t f = irq_save(), t0;
            mtv_translate_full_search = (int)mode;
            t0 = fm1_ticks();
            mtv_translate_timbre(t, pa);
            t0 = fm1_ticks() - t0;
            mtv_translate_full_search = 0;
            irq_restore(f);
            if (t0 < best)
                best = t0;
            fm1_wdt_feed();
        }
        con_begin(NAME[mode]);
        con_kv("us_x10", best * 10u / FM1_TICKS_PER_US);
        con_kv("half_budget_us", HALF_TICKS / FM1_TICKS_PER_US);
        con_end();
    }
}
#else
#define PROF_HELP ""
#endif

static void con_poll(void)                         /* main loop */
{
    static uint32_t last_s, seen_sx, seen_cks, seen_drop, seen_steal;
    static char seen_line[SCR_CHARS];
    const mtv_ui_t *ui = mtv_synth_ui();
    uint32_t i, diff = 0;
    while (ci_r != ci_w) {
        char c = (char)cdc_in[ci_r % CI_N];
        ci_r++;
        if (c == 'h') {
            con_begin("keys: h help, p status, z zero maxima, l display layout, u update mode (UBOOT)"
                      PROF_HELP);
            con_end();
        } else if (c == 'p') {
            con_status();
        } else if (c == 'l') {
            display_cycle();
#ifdef MTV_PROFILE
        } else if (c == 'f') {
            prof_report();
        } else if (c == 'b') {
            bench();
        } else if (c == 't') {
            translate_bench();
#endif
        } else if (c == 'z') {
            perf.max = 0;
            perf.cyc_max = 0;
        } else if (c == 'u') {
            con_begin("UBOOT");
            con_end();
            fm1_delay_ms(30);
            enter_uboot("console");
        }
    }
    for (i = 0; i < SCR_CHARS; i++)
        diff |= (uint32_t)(seen_line[i] != ui->line[i]);
    if (diff) {
        for (i = 0; i < SCR_CHARS; i++)
            seen_line[i] = ui->line[i];
        con_lcd(seen_line);
    }
    if (ui->sysex_dropped != seen_sx)
        con_event("sysex_dropped", seen_sx = ui->sysex_dropped);
    if (ui->checksum_errors != seen_cks)
        con_event("checksum_errors", seen_cks = ui->checksum_errors);
    if (ui->midi_dropped != seen_drop)
        con_event("midi_ring_dropped", seen_drop = ui->midi_dropped);
    if (ui->voices_stolen - seen_steal >= 16u)      /* (not each one: a busy song steals all the time) */
        con_event("voices_stolen", seen_steal = ui->voices_stolen);
    if (fm1_ms - last_s >= 1000u) {
        last_s = fm1_ms;
        con_status();
    }
}
#define CON_EVENT(what, v) con_event(what, v)
#else
#define con_poll() ((void)0)
#define CON_EVENT(what, v) ((void)0)
#endif

static void display_cycle(void)                    /* main loop: AUTO -> 2x10 -> 1x20 -> AUTO (not saved) */
{
    static const int NEXT[SCR_LINE_MODES] = {SCR_LINE_1X20, SCR_LINE_AUTO, SCR_LINE_2X10};
    static const char *const NAME[SCR_LINE_MODES] = {"display_2x10", "display_1x20", "display_auto"};
    int m = NEXT[scr_line_mode()];
    scr_set_line_mode(m);
    CON_EVENT(NAME[m], (uint32_t)m);
    (void)NAME;                                    /* (unused when the console is compiled out) */
}

/* ------------------------------------------------------------ main loop --- */
static keys_t keys;
static uint8_t layout = MTV_CHAN_2_10;

static void set_volume(uint32_t v)
{
    uint8_t m[11];
#ifdef MTV_HAVE_SET_MASTER_VOLUME
    (void)m;
    mtv_synth_set_master_volume(v);                /* TODO: from the audio context, as req_layout */
#else
    local_send(m, keys_volume_dt1(MTV_UNIT_ID, v, m));
#endif
}

static void app_main(void)
{
    const mtv_ui_t *ui = mtv_synth_ui();
    scr_state_t st;
    uint32_t i, last_draw = 0, last_pot = 0, pot_ref = 0xFFFFu, vol_t = 0, vol_cur = 0, vol_known = 0;
    uint32_t act_t = 0, act_n = 0, warn_t = 0, warn_n = 0, boot_until;
    uint8_t countdown = 0;
    char note[40] = "";
    {
        uint32_t id = fl_jedec();
        flash_ok = id == 0x856014u || id == 0xB36014u;   /* the 1 MiB parts: Puya P25Q80, UC25HQ80 */
        if (flash_ok)
            ota_boot_cleanup();                    /* what an interrupted update left in the staging area */
    }
    lcd_init();
    fm1_lcd_backlight(1);                          /* (TIMER5 is not running yet: port A is ours) */
    if (fm1_crash.magic == FM1_CRASH_MAGIC && fm1_crash.early)
        str_cpy(note, "the last run crashed at start", sizeof note);
    if (!flash_ok)
        str_cpy(note, "unknown flash: updates refused", sizeof note);
    scr_set_line_mode(MTV_LINE_MODE);
    scr_boot(&lcd, "v" MTV_VERSION, note);

    fm1_input_init();
    fm1_adc_init();
    fm1_uart1_midi_init(trs_ring, TRS_RING);       /* before TIMER5 (port H read-modify-write) */
    mm_init(&mm, synth_in);
    mo_init(&mo);
    mtv_synth_init(SYNTH_RATE);
    mtv_synth_set_unit_id(MTV_UNIT_ID);
    mtv_synth_set_channel_layout(layout);
    mtv_synth_set_midi_out(synth_out);
    keys_init(&keys, local_send, layout);
#if MTV_PERF_CYCLES
    fm1_perf_stalls_enable(1);
    if (fm1_perf_cycles_run()) {
        uint32_t c0 = fm1_perf_cycles(), t0 = fm1_ticks();
        while (fm1_ticks() - t0 < 10000u * FM1_TICKS_PER_US)
            ;
        perf.mhz = (fm1_perf_cycles() - c0) / 10000u;
    }
#endif
    usb_start();
    fm1_timer5_start(isr_timer5, 4);
    audio_start();
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    if (audio_rc) {
        static const char *const ERR[] = {"", "AUDIO: BUFFER", "AUDIO: RATE", "AUDIO: IRQ", "AUDIO: BUSY", "AUDIO: CLOCK"};
        uint32_t e = (uint32_t)-audio_rc;
        scr_message(&lcd, "NO SOUND", e < 6u ? ERR[e] : "AUDIO", -1, SCR_COL_WARN);   /* TODO(verify) codes */
        fm1_delay_ms(1500);
    }
    boot_until = fm1_ms + 1200u;
    for (;;) {
        uint32_t now = fm1_ms;
        keys_out_t ko;
        fm1_wdt_feed();
        usb_retry(now);
        lcd_recover();
        con_poll();

        /* the update paths, first and always */
        if (usb.uboot_req)                         /* SysEx F0 22 24 35 7D F7 */
            enter_uboot("USB");
        ota_service();                             /* the installer's handshake (identity) */
        if (usb.ota_req) {                         /* SysEx F0 22 24 35 7F F7: the update itself */
            usb.ota_req = 0;
            CON_EVENT("update_session", 0);
            update_session();
            CON_EVENT("update_session_returned", 0);
            keys_panic(&keys);
            scr_main_begin(&lcd);
        }
        if (now > HEALTHY_MS && guard.pending) {
            guard.pending = 0;
            guard.failed = 0;
        }

        /* the panel */
        keys_step(&keys, fm1_in.buttons, fm1_in.notes, now, &ko);
        if (ko.enter_update_mode)
            enter_uboot("OCT- + OCT+");
        countdown = ko.countdown;
        if (ko.layout_toggle) {
            keys_panic(&keys);                     /* every channel: no note outlives the move */
            layout = keys.layout;
            req_layout = layout;                   /* applied by the audio interrupt, before its next render */
            CON_EVENT(layout ? "layout_1_8" : "layout_2_10", layout);
        }
        if (ko.panic)
            CON_EVENT("panic", 0);
        if (ko.display_cycle)
            display_cycle();
        if (now - vol_t > 1500u)
            vol_known = 0;                         /* (afterwards the synth's own value: a SysEx may have set it) */
        if (ko.vol_step) {
            int v = (int)(vol_known ? vol_cur : ui->master_volume) + ko.vol_step;
            vol_cur = (uint32_t)(v < 0 ? 0 : v > 100 ? 100 : v);
            vol_known = 1;
            vol_t = now;
            set_volume(vol_cur);
            CON_EVENT("volume", vol_cur);
        }
#if MTV_POT_VOLUME
        if (now - last_pot >= 40u) {               /* the MASTER knob: only when it moves */
            int32_t raw = fm1_adc_read(FM1_ADC_MASTER);
            last_pot = now;
            if (raw >= 0) {
                if (pot_ref == 0xFFFFu)
                    pot_ref = (uint32_t)raw;
                else if ((uint32_t)raw > pot_ref + 12u || (uint32_t)raw + 12u < pot_ref) {
                    pot_ref = (uint32_t)raw;
                    vol_cur = (pot_ref * 100u + 511u) / 1023u;
                    vol_known = 1;
                    vol_t = now;
                    set_volume(vol_cur);
                }
            }
        }
#endif

        /* the screen: the boot screen a moment, then at most ~60 updates a second, a few items each */
        if (boot_until) {
            if ((int32_t)(now - boot_until) < 0)
                continue;
            boot_until = 0;
            scr_main_begin(&lcd);
        }
        if (now - last_draw < 16u)
            continue;
        last_draw = now;
        for (i = 0; i < SCR_CHARS; i++)
            st.line[i] = ui->line[i];
        st.line[SCR_CHARS] = 0;
        for (i = 0; i < SCR_PARTS; i++)
            st.meter[i] = ui->part_active[i];
        st.voices = ui->voices_used;
        st.nvoices = MTV_NVOICES;
        st.cpu = (uint8_t)((perf.avg_q8 + 128u) >> 8 > 255u ? 255u : (perf.avg_q8 + 128u) >> 8);
        st.cpu_peak = (uint8_t)(perf.peak > 255u ? 255u : perf.peak);
        st.reverb_mode = ui->reverb_mode;
#ifdef MTV_HAVE_GET_CHANNEL_LAYOUT
        st.layout = (uint8_t)(mtv_synth_get_channel_layout() == MTV_CHAN_1_8);
#else
        st.layout = layout;
#endif
        st.volume = ui->master_volume;
        st.usb = usb.config != 0;
        {
            uint32_t n = mm.msgs[MM_USB] + mm.msgs[MM_TRS];
            uint32_t w = ui->midi_dropped + ui->sysex_dropped + mm.lost_short + mm.lost_sysex + trs_lost + out_dropped +
                         loc_dropped;
            if (n != act_n) {
                act_n = n;
                act_t = now;
            }
            if (w != warn_n) {
                warn_n = w;
                warn_t = now;
            }
            st.midi_activity = now - act_t < 150u;
            st.warn = warn_t && now - warn_t < 2000u;
        }
        st.octave = (uint8_t)(keys.octave + 2);
        st.countdown = countdown;
        scr_update(&lcd, &st, 10);
    }
}

void fm1_cstart(void)
{
    uint32_t *s, *d;
    fm1_time_init();
    fm1_wdt_arm(0x0D);
    if (guard.magic != GUARD_MAGIC || guard.pending > 1u || guard.failed > 2u) {
        guard.magic = GUARD_MAGIC;
        guard.failed = 0;
        guard.pending = 0;
    }
    if (guard.pending)
        guard.failed++;
    guard.pending = 1;
    if (guard.failed >= 2u) {
        guard.failed = 0;
        guard.pending = 0;
        fm1_enter_uboot();
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)    /* the flash driver (and the clock setup) to RAM */
        *d = *s;
    /* M-VAVE's supply levels, then its 360 MHz clock if another boot loader left a different one (the audio
     * driver refuses an unknown audio PLL; the UART's MIDI baud rate and the LCD's SPI follow the clock) */
    fm1_vdc14_raise(7);
    fm1_sysvdd_raise(15);
    (void)fm1_clock_stock();
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    app_main();
    for (;;)
        ;
}
