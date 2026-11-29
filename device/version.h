/* SPDX-License-Identifier: MIT */
/* MTvave-32 firmware version and the identity the updater sees.
 * MTV_FW_ID is what chip/ota.c answers to the installer's handshake and what the package carries
 * (tools/fm1pkg.py --product, set from this file by device/build.sh): "FM-1_" and digits. M-UPGRADE 3.11
 * reads only the first three digits ("FM-1_320"); tools/fm1_install.py reads them all. 320 = MTvave-32,
 * then the version, two digits each part: 0.1.0 -> 000100. Keep it at most 23 characters. */
#ifndef MTV_VERSION_H
#define MTV_VERSION_H
#define MTV_VERSION "0.1.2"
#define MTV_FW_ID "FM-1_320000100"
#endif
