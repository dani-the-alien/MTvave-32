// SPDX-License-Identifier: MIT
// Stub of MTS-ESP's client header for tests/fm_oracle.cpp (no MTS master: standard tuning).
#pragma once
struct MTSClient;
static inline bool MTS_HasMaster(MTSClient *) { return false; }
static inline double MTS_NoteToFrequency(MTSClient *, char, char) { return 0; }
