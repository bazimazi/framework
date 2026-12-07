// synth.h: the procedural sound synthesizer (SPEC §14.2, task 1B-21). The desc, the waves and the
// presets are public in bmf.h (task 1B-60), where games bake with bmf_sfx_bind; this header has
// the engine side: the bake into any arena and the frame count.
//
// A sound is data: a bmf_sfx_desc POD in physical units (seconds, Hz, octaves, semitones).
// bmf_sfx_bake renders it once, at load time, into a 16-bit mono 48 kHz buffer that the mixer
// plays like any other sound. Start from a preset (bmf_sfx_preset) and change fields.
//
// Signal chain per output frame (oscillators and filters run 4x oversampled and are averaged
// down, which keeps square and saw aliasing low):
//   pitch (start frequency, slide, delta slide, one jump, vibrato; restarted every `repeat`)
//   -> oscillator (square with duty and duty sweep, saw, sine, triangle, or pitched noise)
//   -> low-pass (resonant state-variable filter, cutoff sweep) -> high-pass (one pole, sweep)
//   -> band-pass (a second state-variable filter, unity peak, sweep; task B-05)
//   -> envelope (attack, decay to the sustain level, sustain, release; each stage straight or
//      exponential by its curve, task B-05) * gain -> clamp -> i16.
//
// Determinism: only exact bmf math (bmf_sinf, bmf_exp2f) and basic f32/f64 operations, so the
// same desc bakes the same samples on every run and every target. Main thread (arenas).
#ifndef BMF_SYNTH_H
#define BMF_SYNTH_H

#include "../bmf.h"
#include "mixer.h"

enum {
    BMF_SFX_SAMPLE_RATE = 48000,   // baked buffers are mono at the mixer's rate (no resampling)
    BMF_SFX_OVERSAMPLE = 4,        // oscillator and filter steps per output frame
};

// bmf_sfx_wave, bmf_sfx_desc (field ranges), bmf_sfx_preset_id, bmf_sfx_preset and
// bmf_sfx_preset_name are public: bmf.h (task 1B-60), with bmf_sfx_bind for games.

// Number of frames the desc bakes to: the envelope stages, each rounded to whole frames, summed
// (at least 1). Checks the desc. O(1).
i32 bmf_sfx_frame_count(const bmf_sfx_desc* desc);

// Renders the desc into frame_count mono 16-bit samples at BMF_SFX_SAMPLE_RATE pushed on `arena`
// and returns them as a mixer sound (valid while the arena keeps them). Checks every field
// (BMF_ASSERT naming it). The arena panics when exhausted (D-39). Deterministic, main thread.
// O(frames): about 4 oscillator steps and filter steps per frame (see README for timings).
bmf_mixer_sound bmf_sfx_bake(const bmf_sfx_desc* desc, bmf_arena* arena);

#endif // BMF_SYNTH_H
