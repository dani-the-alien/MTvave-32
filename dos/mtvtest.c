/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * MTVTEST - MT-32 compatibility test program for MTvave-32.
 *
 * Talks to an MPU-401 in UART mode (or, with /DUMP, writes every MIDI
 * message to a text log instead).  Run "MTVTEST /?" for options.
 *
 * MIT licensed, part of MTvave-32.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include <conio.h>
#include <i86.h>
#include "mtvmidi.h"
#include "tests.h"
#include "dosplat.h"



static unsigned port = 0x330;
static int port_given = 0;
static int force = 0;
static int dump = 0;
static const char *log_name = NULL;
static int test_list[64];
static int n_tests = 0;
static struct test_opts topts;
static char text_buf[64];
static int device_open = 0;

static void usage(void)
{
    printf(
"MTVTEST " MTVTEST_VERSION " - MT-32 test program for MTvave-32 (MPU-401 UART mode)\n"
"\n"
"  MTVTEST [options]\n"
"\n"
"  /P:xxx      MPU-401 base port in hex (default: BLASTER P field, else 330)\n"
"  /DELAY:n    ms to wait after every SysEx message (default 40, 0 = none)\n"
"  /T:n[,n..]  run test(s) n (1-12, or ALL) and exit instead of the menu\n"
"  /TEXT:str   display text for test 1 (quote it if it has spaces)\n"
"  /ALT        test 3: parts 1-8 on MIDI channels 1-8 instead of 2-9\n"
"  /DUMP[:f]   don't touch the MPU: log every message to f (MTVTEST.LOG)\n"
"              with a virtual clock (no real waiting)\n"
"  /LOG:f      send to the MPU *and* log with real timestamps to f\n"
"  /FORCE      continue even if the MPU never acknowledges a reset\n"
"  /SELFTEST   print the checksum / address self test and exit\n"
"\n"
"Log format: one message per line, \"<ms> <hex bytes>\"; '#' lines are\n"
"comments marking where each test starts.\n");
}

static int match_opt(const char *arg, const char *name, const char **val)
{
    size_t n = strlen(name);
    if (strnicmp(arg + 1, name, n) != 0)
        return 0;
    if (arg[1 + n] == '\0') {
        *val = NULL;
        return 1;
    }
    if (arg[1 + n] == ':' || arg[1 + n] == '=') {
        *val = arg + 2 + n;
        return 1;
    }
    return 0;
}

static void parse_tests(const char *s)
{
    if (!stricmp(s, "ALL")) {
        int i;
        for (i = 1; i <= NUM_TESTS && n_tests < 64; i++)
            test_list[n_tests++] = i;
        return;
    }
    while (*s && n_tests < 64) {
        int v = atoi(s);
        if (v >= 1 && v <= NUM_TESTS)
            test_list[n_tests++] = v;
        else
            printf("Ignoring unknown test number in /T: %s\n", s);
        while (*s && *s != ',' && *s != '+')
            s++;
        if (*s)
            s++;
    }
}

static int parse_args(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *v;
        if (a[0] != '/' && a[0] != '-') {
            printf("Unknown argument: %s\n", a);
            return 0;
        }
        if (match_opt(a, "?", &v) || match_opt(a, "H", &v) || match_opt(a, "HELP", &v)) {
            usage();
            exit(0);
        } else if (match_opt(a, "SELFTEST", &v)) {
            int f = mt_selftest(1);
            printf("%s (%d failure%s)\n", f ? "SELF TEST FAILED" : "Self test passed",
                   f, f == 1 ? "" : "s");
            exit(f ? 3 : 0);
        } else if (match_opt(a, "P", &v) && v) {
            port = (unsigned)strtoul(v, NULL, 16);
            port_given = 1;
        } else if (match_opt(a, "DELAY", &v) && v) {
            mt_sysex_delay = (unsigned)atoi(v);
        } else if (match_opt(a, "TEXT", &v) && v) {
            strncpy(text_buf, v, sizeof text_buf - 1);
            topts.text = text_buf;
        } else if (match_opt(a, "T", &v) && v) {
            parse_tests(v);
        } else if (match_opt(a, "ALT", &v)) {
            topts.alt_map = 1;
        } else if (match_opt(a, "FORCE", &v)) {
            force = 1;
        } else if (match_opt(a, "DUMP", &v)) {
            dump = 1;
            log_name = (v && *v) ? v : "MTVTEST.LOG";
        } else if (match_opt(a, "LOG", &v) && v) {
            log_name = v;
        } else {
            printf("Unknown option: %s  (MTVTEST /? for help)\n", a);
            return 0;
        }
    }
    return 1;
}

static void on_break(int sig)
{
    mt_abort = 1;
    signal(sig, on_break);
}

static void cleanup(void)
{
    if (device_open) {
        mt_abort = 0;
        mt_send_to_device = 1;
        mt_all_notes_off();
        mpu_shutdown();
        device_open = 0;
    }
    timer_remove();
    if (mt_log) {
        fclose(mt_log);
        mt_log = NULL;
    }
}

static void after_test(void)
{
    if (mt_abort) {
        mt_abort = 0;
        mt_all_notes_off();
    }
    if (mt_log)
        fflush(mt_log);
}

/* ------------------------------------------------------------------ */
/* Menu                                                                 */
/* ------------------------------------------------------------------ */

static void cls(void)
{
    union REGS r;
    r.w.ax = 0x0003;                /* 80x25 colour text, clears screen */
    int86(0x10, &r, &r);
}

static void read_line(const char *prompt, char *buf, int size)
{
    char *nl;
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, size, stdin)) {
        buf[0] = '\0';
        return;
    }
    nl = strchr(buf, '\n');
    if (nl)
        *nl = '\0';
}

/* the menu key for test n: 1-9, 0 for 10, L(A) and S(torm) for 11 and 12 */
static char menu_key(int n)
{
    return n < 10 ? (char)('0' + n) : n == 10 ? '0' : n == 11 ? 'L' : 'S';
}

static void menu(void)
{
    char line[64];
    for (;;) {
        int i, c, t = 0;
        cls();
        printf("MTVTEST " MTVTEST_VERSION "  -  MT-32 test program for MTvave-32\n");
        if (dump)
            printf("Output: dump to %s (no MIDI sent)\n", log_name);
        else
            printf("Output: MPU-401 at %Xh%s%s\n", port, log_name ? ", logging to " : "",
                   log_name ? log_name : "");
        printf("SysEx delay: %u ms\n\n", mt_sysex_delay);
        for (i = 1; i <= NUM_TESTS; i++)
            printf("  %c  %s\n", menu_key(i), test_name(i));
        printf("\n  A  Per-part note test, alternate mapping (channels 1-8)\n");
        printf("  D  Change SysEx delay\n");
        printf("  R  Run tests 1-12 in order\n");
        printf("  Q  Quit            (ESC stops a running test)\n\n");
        printf("Choice: ");
        fflush(stdout);
        c = getch();
        if (c == 0 || c == 0xE0) {
            (void)getch();
            continue;
        }
        c = toupper(c);
        printf("%c\n", c);
        if (c == 'Q' || c == 27)
            return;
        if (c >= '1' && c <= '9')
            t = c - '0';
        else if (c == '0')
            t = 10;
        else if (c == 'L')
            t = 11;
        else if (c == 'S')
            t = 12;
        if (c == 'D') {
            read_line("New delay in ms: ", line, sizeof line);
            if (line[0])
                mt_sysex_delay = (unsigned)atoi(line);
            continue;
        }
        if (t == 1) {
            printf("Display text, up to 20 chars [%s]: ",
                   topts.text ? topts.text : DEFAULT_DISPLAY_TEXT);
            read_line("", line, sizeof line);
            if (line[0]) {
                strncpy(text_buf, line, sizeof text_buf - 1);
                topts.text = text_buf;
            }
        }
        if (t) {
            run_test(t, &topts);
        } else if (c == 'A') {
            struct test_opts o = topts;
            o.alt_map = 1;
            run_test(3, &o);
        } else if (c == 'R') {
            for (i = 1; i <= NUM_TESTS && !mt_abort; i++) {
                run_test(i, &topts);
            }
        } else {
            continue;
        }
        after_test();
        printf("\nDone. Press any key for the menu...");
        fflush(stdout);
        if (getch() == 0)
            (void)getch();
    }
}

int main(int argc, char **argv)
{
    char err[256];
    unsigned bp;
    int i;

    bp = blaster_mpu_port();
    if (bp)
        port = bp;
    if (!parse_args(argc, argv))
        return 1;
    (void)port_given;

    if (mt_selftest(0)) {
        printf("Internal SysEx self test failed - not sending anything.\n");
        return 3;
    }

    signal(SIGINT, on_break);
    signal(SIGBREAK, on_break);
    atexit(cleanup);

    if (dump) {
        mt_virtual_clock = 1;
        mt_send_to_device = 0;
    } else {
        timer_install();
        printf("Initialising MPU-401 at %Xh... ", port);
        fflush(stdout);
        if (!mpu_init(port, force, err)) {
            printf("failed.\n%s\n", err);
            return 2;
        }
        device_open = 1;
        printf("UART mode.\n");
    }
    if (log_name) {
        mt_log = fopen(log_name, "w");
        if (!mt_log) {
            printf("Cannot create log file %s\n", log_name);
            return 1;
        }
        fprintf(mt_log, "# MTVTEST " MTVTEST_VERSION " log, sysex delay %u ms, %s clock\n",
                mt_sysex_delay, dump ? "virtual" : "real");
    }
    mt_clock_reset();

    if (n_tests) {
        for (i = 0; i < n_tests; i++) {
            run_test(test_list[i], &topts);
            if (mt_abort)
                break;
        }
        after_test();
    } else {
        menu();
    }
    return mt_device_failed ? 4 : 0;
}
