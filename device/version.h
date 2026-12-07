/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 firmware version and the identity the updater sees.
 * MTV_FW_ID is what chip/ota.c answers to the installer's handshake and what the package carries
 * (tools/fm1pkg.py --product, set from this file by device/build.sh): "FM-1_" and digits. M-UPGRADE 3.11
 * reads only the first three digits ("FM-1_326"); tools/fm1_install.py reads them all. 326 = MTvave-32
 * ("MT-32 on six-operator FM"; 320 is DARK-1's on the firmware hub, so 1.0.0's FM-1_320010000 was retired),
 * then the version, two digits each part: 1.0.1 -> 010001. Keep it at most 23 characters; build.sh checks
 * that it matches MTV_VERSION. */
#ifndef MTV_VERSION_H
#define MTV_VERSION_H
#define MTV_VERSION "1.0.1"
#define MTV_FW_ID "FM-1_326010001"
#endif
