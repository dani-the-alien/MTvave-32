/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * dosplat.h - DOS platform layer: 1 kHz PIT timer, MPU-401 UART, keyboard.
 * MIT licensed, part of MTvave-32.
 */
#ifndef DOSPLAT_H
#define DOSPLAT_H

void timer_install(void);       /* PIT ch0 -> ~1000 Hz, chains BIOS at 18.2 Hz */
void timer_remove(void);        /* safe to call more than once                 */

/* Reset the MPU-401 and enter UART mode.  Returns 1 on success; on failure
 * returns 0 and leaves a message in err.  force = accept a missing reset ACK. */
int mpu_init(unsigned port, int force, char *err);
void mpu_shutdown(void);        /* leave UART mode (reset)                     */

unsigned blaster_mpu_port(void);   /* P field of BLASTER, or 0               */

#endif
