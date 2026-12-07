// SPDX-License-Identifier: MIT
// Copyright (c) 2026 the MTvave-32 authors
// Reference renderer for tests/fm_compare.py: renders one note of a 155-byte VCED patch with Dexed's
// original msfa (C++, Apache-2.0; not in this repo: built from a Dexed checkout by tests/build_fm.sh,
// with tests/fm_oracle_stubs/ standing in for JUCE, MTS-ESP and the tuning library).
//
//   fm_oracle patch.vced note velocity samples release_at modwheel out.raw
//
// Writes msfa's raw int32 output (Dexed's voice buffer before its >> 4), mono, 44100 Hz. Like Dexed:
// one LFO, reset and keyed at the note-on; the note is transposed by TRNSP - 24; mod wheel routed to
// pitch and amplitude at range 99.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "synth.h"
#include "exp2.h"
#include "sin.h"
#include "freqlut.h"
#include "lfo.h"
#include "pitchenv.h"
#include "env.h"
#include "porta.h"
#include "controllers.h"
#include "fm_core.h"
#include "dx7note.h"

struct StdTuning : public TuningState {
    int32_t midinote_to_logfreq(int mn) override { return 50857777 + ((1 << 24) / 12) * mn; }
};

int main(int argc, char **argv)
{
    if (argc != 8) {
        fprintf(stderr, "usage: %s patch.vced note velocity samples release_at modwheel out.raw\n", argv[0]);
        return 2;
    }
    uint8_t patch[156];
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(patch, 1, 155, f) != 155) {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 1;
    }
    fclose(f);
    patch[155] = 0x3f;   // operator switches: all on
    int note = atoi(argv[2]) + patch[144] - 24, vel = atoi(argv[3]), n = atoi(argv[4]), rel = atoi(argv[5]);
    int wheel = atoi(argv[6]);

    const double fs = 44100;
    Exp2::init();
    Tanh::init();
    Sin::init();
    Freqlut::init(fs);
    Lfo::init(fs);
    PitchEnv::init(fs);
    Env::init_sr(fs);
    Porta::init_sr(fs);

    FmCore core;
    Controllers ctrls;
    ctrls.core = &core;
    ctrls.pitch_cc = 0x2000;
    ctrls.pitch_range_up = ctrls.pitch_range_dn = 2;
    ctrls.pitch_step = 0;
    ctrls.masterTune = 0;
    ctrls.mpeEnabled = false;
    ctrls.portamento_enable_cc = false;
    ctrls.portamento_cc = 0;
    ctrls.portamento_gliss_cc = false;
    ctrls.modwheel_cc = wheel;
    ctrls.breath_cc = ctrls.foot_cc = ctrls.aftertouch_cc = 0;
    ctrls.wheel.range = 99;
    ctrls.wheel.pitch = ctrls.wheel.amp = true;
    ctrls.refresh();

    static Lfo lfo;
    lfo.reset(patch + 137);
    lfo.keydown();
    std::shared_ptr<TuningState> ts = std::make_shared<StdTuning>();
    Dx7Note dn(ts, nullptr);
    dn.init(patch, note, vel, 1, &ctrls);
    if (patch[136])
        dn.oscSync();

    int32_t *out = (int32_t *)calloc((size_t)n + N, sizeof(int32_t));
    for (int i = 0; i < n; i += N) {
        if (rel >= 0 && i <= rel && rel < i + N)   // fm_test releases on a multiple of 64 samples
            dn.keyup();
        int32_t lv = lfo.getsample(), ld = lfo.getdelay();
        dn.compute(out + i, lv, ld, &ctrls);
    }
    f = fopen(argv[7], "wb");
    if (!f)
        return 1;
    fwrite(out, sizeof(int32_t), (size_t)n, f);
    fclose(f);
    free(out);
    return 0;
}
