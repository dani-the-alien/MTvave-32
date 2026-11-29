/*
 * tests.h - the MTVTEST test catalogue (portable, no DOS dependencies).
 * MIT licensed, part of MTvave-32.
 */
#ifndef TESTS_H
#define TESTS_H

#define NUM_TESTS 10

struct test_opts {
    const char *text;   /* test 1 display string (NULL = default)       */
    int alt_map;        /* test 3: parts 1-8 on MIDI channels 1-8        */
};

#define DEFAULT_DISPLAY_TEXT "MTvave-32 says hi!"

const char *test_name(int n);           /* n = 1..NUM_TESTS */
void run_test(int n, const struct test_opts *o);

#endif
