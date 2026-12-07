/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * test_host.c - host (Linux/macOS/Windows) harness for the portable part
 * of MTVTEST.  Builds tests.c, timbres.c and mtvmidi.c with a normal C
 * compiler and writes the same log MTVTEST.EXE /DUMP writes, so the
 * message stream can be validated without DOS or hardware.
 *
 *   test_host [/T:n[,n..]|ALL] [/DELAY:n] [/TEXT:str] [/ALT] [/DUMP:file]
 *   test_host /SELFTEST
 *
 * MIT licensed, part of MTvave-32.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "mtvmidi.h"
#include "tests.h"

int plat_write(const unsigned char *buf, unsigned len) { (void)buf; (void)len; return 1; }
unsigned long plat_now_ms(void) { return 0; }
void plat_idle(void) { }

static int list[64], n;

static void add_tests(const char *s)
{
    if (!strcasecmp(s, "ALL")) {
        int i;
        for (i = 1; i <= NUM_TESTS; i++)
            list[n++] = i;
        return;
    }
    while (*s && n < 64) {
        int v = atoi(s);
        if (v >= 1 && v <= NUM_TESTS)
            list[n++] = v;
        while (*s && *s != ',' && *s != '+')
            s++;
        if (*s)
            s++;
    }
}

int main(int argc, char **argv)
{
    struct test_opts o;
    const char *out = "MTVTEST.LOG";
    int i;

    memset(&o, 0, sizeof o);
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strncasecmp(a, "/T:", 3))          add_tests(a + 3);
        else if (!strncasecmp(a, "/DELAY:", 7)) mt_sysex_delay = (unsigned)atoi(a + 7);
        else if (!strncasecmp(a, "/TEXT:", 6))  o.text = a + 6;
        else if (!strcasecmp(a, "/ALT"))        o.alt_map = 1;
        else if (!strncasecmp(a, "/DUMP:", 6))  out = a + 6;
        else if (!strcasecmp(a, "/SELFTEST")) {
            int f = mt_selftest(1);
            printf("%s (%d failures)\n", f ? "SELF TEST FAILED" : "Self test passed", f);
            return f ? 3 : 0;
        } else {
            fprintf(stderr, "unknown argument %s\n", a);
            return 1;
        }
    }
    if (mt_selftest(0)) {
        fprintf(stderr, "self test failed\n");
        return 3;
    }
    if (!n) {
        fprintf(stderr, "no tests given (/T:n or /T:ALL)\n");
        return 1;
    }
    mt_virtual_clock = 1;
    mt_send_to_device = 0;
    mt_log = fopen(out, "w");
    if (!mt_log) {
        perror(out);
        return 1;
    }
    fprintf(mt_log, "# MTVTEST " MTVTEST_VERSION " log, sysex delay %u ms, %s clock\n",
            mt_sysex_delay, "virtual");
    mt_clock_reset();
    for (i = 0; i < n; i++)
        run_test(list[i], &o);
    fclose(mt_log);
    return 0;
}
