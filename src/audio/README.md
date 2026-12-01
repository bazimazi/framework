# src/audio

The mixer and the procedural synth (SPEC §14.2). **Done: 1B-20 mixer** (`mixer.h`, `mixer.c`) **and 1B-21 synth** (`synth.h`, `synth.c`), compiled into the runtime and the test runner (the desc, the waves and the presets are public in `bmf.h` since 1B-60, where games bake with `bmf_sfx_bind(cx, id, &desc)` in init: on the level arena, bound to a sound id for `bmf_sfx_play`; `bmf_sfx_bake` into any arena and `bmf_sfx_frame_count` stay engine side in `synth.h`). **1B-22**: the WASAPI device (`src/platform/win32/win32_audio.c`, contract in `platform.h`) plays the core's mixer: `bmf_core_run` opens the stream (the null device with `--headless`), and `bmf_sfx_play` events become mixer plays after each tick when a sound is bound to their id (`bmf_core_sound_set`, engine side; the pak loader (1B-32) and baked synth sounds bind ids), otherwise they are counted in `stats.sfx_silent`. The device path is written but has not played on hardware yet (the development machine has no audio output; see `src/platform/README.md`). **Not implemented yet**: the web backend (1B-43).

## Invariants (to keep)
- Audio is presentation, not simulation: the game's tick asks for sounds with `bmf_sfx_play` (queued per tick, delivered after the tick, at most `BMF_CORE_MAX_SFX_PER_TICK` = 256 per tick, extra ones dropped and counted in `stats.sfx_dropped`); the mixer never touches the state, so replays and hashes do not depend on audio. `bmf_fast_*` math is allowed here.
- One producer (main thread: `bmf_mixer_play`, `_stop`, `_set_param`, `_set_bus_gain`) and one consumer (audio thread or an offline test: `bmf_mixer_render`) share a single-producer single-consumer lock-free command ring (1024 commands). Neither side ever waits: a full ring refuses the command (counted in `stats.commands_dropped`). Handles are issued by the producer (consecutive, never 0), so `play` returns at once; commands for a voice that has ended, been stolen or was dropped are ignored.
- No clicks: a voice fades in and out over 128 frames (2.7 ms; start, stop, steal); gain and pan changes ramp over the same length; bus gains ramp; master ends in a soft clipper (identity up to 0.75, then `knee + (1 - knee) * u / (1 + u)`: continuous slope, output always in (-1, 1)). Pitch changes apply at once.
- Voice stealing: at most 64 voices play. A play beyond that fades out the playing voice with the lowest priority (the oldest among equals); a play below every playing priority is dropped (`stats.plays_dropped`). Stolen and stopped voices fade out in 16 extra tail slots; only when all 80 slots are busy is the quietest fading voice cut (`stats.tails_cut`).
- Determinism: the same commands at the same render calls give bit-identical output; splitting one render call into several (no commands in between) gives the same samples. The -O0 + sanitizer test runner and an -O2 + LTO build produced the same 96 000 samples.
- Offline rendering is `bmf_mixer_render` itself, called directly (no second code path for tests).
- Procedural sounds are data: a `bmf_sfx_desc` POD in physical units (seconds, Hz, octaves, semitones) baked once at load time by `bmf_sfx_bake` into an arena as a mono 16-bit 48 kHz `bmf_mixer_sound` (the mixer plays it without resampling). Bakes use only exact bmf math and basic float operations, so a desc gives the same samples on every run and target (the -O0 test build and an -O2 + LTO build gave the same preset hashes).
- Synth chain per output frame, oscillator and filters 4x oversampled and box-averaged: pitch = frequency * 2^(slide t + delta_slide t^2 / 2 + jump / 12 after jump_time + vibrato), clamped to 20..20000 Hz; oscillator square (duty, duty sweep) / saw / sine / triangle / pitched noise (xorshift32, a new value every half cycle); resonant Chamberlin state-variable low-pass and one-pole high-pass, both with exponential cutoff sweeps; linear ADSR envelope (stages rounded to whole frames; release reaches exactly 0 on the last frame) * gain; clamp; round to i16. `repeat` restarts pitch and duty every period, never the phase (no click), the envelope, vibrato or filters.
- 8 presets (`bmf_sfx_preset`): jump, coin, hit, explosion, power_up, blip, laser, bounce. `build test` writes them to `out/test/sfx_<name>.wav` for listening.

## Data layout
- `bmf_mixer` (one per output device, about 78 KB, no heap): the producer counters and the consumer counter 64 bytes apart (no shared cache line); the command ring (1024 x 64-byte commands, 64 KB); 80 voice slots (64 + 16 tails); 3 bus gain ramps (master, music, sfx); two 256-frame stereo bus buffers (music, sfx); stats (atomic stores, readable from any thread).
- Voice: 16-bit PCM source (`samples`, frames, 1 or 2 channels, 8..192 kHz, owned by the caller and alive while playing), 32.32 fixed-point position and step (`rate * pitch / 48000`), bus, priority, loop, stopping, gain and pan targets, current and target channel gains with a per-frame ramp step.
- Output: f32 stereo interleaved, 48 kHz.
- The core owns one `bmf_mixer` (`core_mixer`, static) and a table of 1024 `bmf_mixer_sound` bindings (24 KB), indexed by sound id.

## Hot paths
- `bmf_sfx_bake` (load time, not per frame): about 3.3 ms per second of sound in -O2 + LTO (10 ms in the -O0 test build), both including the WAV writes of the preset test.
- `bmf_mixer_render`: applies queued commands (O(slots) per command), then per 256-frame block mixes every live voice into its bus (linear interpolation between frame i and i + 1; the frame after the last is frame 0 when looping, silence otherwise), then sums buses with their ramps, applies master and the clipper.
- Measured (`audio.mixer.cost`, 64 looping voices, mono and stereo, resampled from 24 and 44.1 kHz, 10 ms calls): 45.5 us per 10 ms call in an -O2 + LTO build (0.46 % of one core), 477 us in the -O0 test build.

## Limits
- 64 playing voices, 16 fading tails, 1024 queued commands per render call. Mono pan is constant power (center 0.707 per side); stereo pan is balance (center: both sides at 1).
- Linear interpolation only (no band-limited resampling): pitching up aliases.
- Synth: each envelope stage at most 5 s (a sound at most 20 s); no phaser (optional in the plan, left out); naive oscillators with 4x oversampling, so very high square and saw tones still alias a little.
- Streaming music (own ADPCM-style codec) is Phase 2. Web audio (AudioWorklet fed by messages, about 40 ms) until a SharedArrayBuffer ring is available.

## Files
- `mixer.h`: types, constants and the contract of every function. `mixer.c`: producer, command application, voice mixing, clipper, render.
- `synth.h`: `bmf_sfx_frame_count`, `bmf_sfx_bake` (the desc with its field ranges, the waves and the presets are in `bmf.h`; `bmf_sfx_bind` is in `src/core/core.c`). `synth.c`: presets, checks, envelope, bake.
- Tests: `tests/audio/test_mixer.c` (`audio.mixer.*`), `tests/audio/test_synth.c` (`audio.synth.*`); the device in `tests/test_platform_audio.c` (`platform.audio.*`) and the core wiring in `tests/test_core.c` (`core.sfx_to_mixer`, `core.sfx_bind`, `core.sfx_bind_asset_id`; the pak clash in `asset.load`).
