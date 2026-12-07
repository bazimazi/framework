// mixer.h: the audio mixer (SPEC §14.2, task 1B-20). Engine side only; games ask for sounds with
// bmf_sfx_play (bmf.h), and the engine turns those into mixer commands.
//
// Output: f32 stereo, interleaved, at BMF_MIXER_SAMPLE_RATE (48 kHz). Sources are 16-bit PCM
// sounds (mono or stereo, any rate from 8 to 192 kHz) that the caller keeps alive while they
// play: pak blobs (1B-32) and baked synth sounds (1B-21); or 4-bit ADPCM sounds (music, task
// 2-30, src/audio/adpcm.h), which a voice decodes one block at a time into the mixer's block
// buffer while it plays (never the whole sound). Each voice resamples its source with linear
// interpolation (32.32 fixed-point position) and pans it into one bus. Buses: music and sfx are
// summed into master; master ends in a soft clipper, so the output stays in (-1, 1).
//
// Two sides, one producer and one consumer:
// - The producer (the main thread) calls bmf_mixer_play, _stop, _set_param and _set_bus_gain.
//   They only write commands into a single-producer single-consumer lock-free ring and never
//   wait. bmf_mixer_play returns a voice handle at once (handles are issued by the producer).
// - The consumer (the audio thread, or a test that renders offline) calls bmf_mixer_render. It
//   applies every queued command, then mixes the requested frames. It never waits either.
// Offline rendering is the same bmf_mixer_render called directly (no thread, no device), so tests
// check exactly the code that plays.
//
// No clicks: a voice fades in and out over BMF_MIXER_RAMP_FRAMES (stop, steal), gain and pan
// changes ramp over the same length, and bus gain changes ramp too. Pitch changes apply at once
// (they do not jump the waveform, only its speed).
//
// Voice stealing: at most BMF_MIXER_MAX_VOICES voices play. A play beyond that steals the voice
// with the lowest priority, the oldest among equals; a play whose priority is lower than every
// playing voice's is dropped. A stolen or stopped voice keeps fading out in one of
// BMF_MIXER_TAIL_VOICES extra slots, so a steal never clicks either; only when every slot is
// busy is the quietest fading voice cut (counted in stats.tails_cut).
//
// Determinism: the same commands, applied at the same render calls with the same frame counts,
// give bit-identical output, and one render of N frames equals several renders summing to N
// when no command arrives in between. Audio is presentation, never simulation state (R2 does
// not apply; bmf_fast_* math is allowed).
#ifndef BMF_MIXER_H
#define BMF_MIXER_H

#include "../bmf.h"
#include "../platform/platform.h"
#include "adpcm.h"

enum {
    BMF_MIXER_SAMPLE_RATE = 48000,     // output frames per second
    BMF_MIXER_MAX_VOICES = 64,         // voices playing at once (not counting fading tails)
    BMF_MIXER_TAIL_VOICES = 16,        // extra slots in which stopped or stolen voices fade out
    BMF_MIXER_SLOT_COUNT = BMF_MIXER_MAX_VOICES + BMF_MIXER_TAIL_VOICES,
    BMF_MIXER_RAMP_FRAMES = 128,       // fade and parameter ramp length (2.7 ms)
    BMF_MIXER_BLOCK_FRAMES = 256,      // frames mixed per inner block (bus buffers)
    BMF_MIXER_COMMAND_CAPACITY = 1024, // queued commands (power of two)
    BMF_MIXER_MAX_DELAY_FRAMES = 2 * 48000,   // a play's longest delay: 2 s (task B-05)
};

typedef enum bmf_mixer_bus {
    BMF_MIXER_BUS_MASTER = 0,   // the sum of the others; only its gain can be set
    BMF_MIXER_BUS_MUSIC = 1,
    BMF_MIXER_BUS_SFX = 2,
    BMF_MIXER_BUS_COUNT = 3,
} bmf_mixer_bus;

typedef enum bmf_mixer_param {
    BMF_MIXER_PARAM_GAIN = 0,    // 0..1, ramped
    BMF_MIXER_PARAM_PAN = 1,     // -1 (left) .. 1 (right), ramped
    BMF_MIXER_PARAM_PITCH = 2,   // playback rate factor 1/16..16, immediate
} bmf_mixer_param;

// A source: exactly one of `samples` (16-bit PCM: frame_count * channel_count interleaved
// samples) and `adpcm` (bmf_adpcm_size(frame_count, channel_count) bytes of ADPCM blocks,
// adpcm.h) is set. It must stay valid and unchanged while any voice plays it. An ADPCM voice
// gives the same output as a PCM voice playing the decoded samples (audio.mixer.adpcm).
typedef struct bmf_mixer_sound {
    const i16* samples;
    i32 frame_count;     // >= 1
    i32 channel_count;   // 1 or 2
    i32 sample_rate;     // 8000..192000
    const u8* adpcm;
} bmf_mixer_sound;

typedef struct bmf_mixer_play_desc {
    bmf_mixer_sound sound;
    f32 gain;            // 0..1
    f32 pan;             // -1..1. Mono: constant power (center = 0.707 per side). Stereo: balance (center = both sides at 1)
    f32 pitch;           // 1/16..16 (1 = the source's own rate)
    bmf_mixer_bus bus;   // BMF_MIXER_BUS_MUSIC or BMF_MIXER_BUS_SFX
    i32 priority;        // higher survives stealing longer
    b32 loop;            // 1: wraps to frame 0 at the end until stopped
    i32 delay_frames;    // 0..BMF_MIXER_MAX_DELAY_FRAMES output frames of silence before the voice starts
                         // (task B-05: bmf_sfx_play_delayed); it holds a slot meanwhile
} bmf_mixer_play_desc;

typedef enum bmf_mixer_command_type {
    BMF_MIXER_COMMAND_PLAY = 1,
    BMF_MIXER_COMMAND_STOP = 2,
    BMF_MIXER_COMMAND_SET_PARAM = 3,
    BMF_MIXER_COMMAND_SET_BUS_GAIN = 4,
} bmf_mixer_command_type;

typedef struct bmf_mixer_command {
    bmf_mixer_command_type type;
    u32 handle;          // PLAY: the new voice's handle; STOP, SET_PARAM: the target voice
    i32 index;           // SET_PARAM: bmf_mixer_param; SET_BUS_GAIN: bmf_mixer_bus
    f32 value;           // SET_PARAM, SET_BUS_GAIN
    bmf_mixer_play_desc play;
} bmf_mixer_command;

// Internal per-slot voice state (audio thread only). handle 0 = free slot.
typedef struct bmf_mixer_voice {
    const i16* samples;  // PCM sources
    const u8* adpcm;     // ADPCM sources (decoded through the mixer's block buffer)
    i32 frame_count;
    i32 channel_count;
    i32 sample_rate;
    u32 handle;
    u64 sequence;        // start order (stealing takes the oldest)
    u64 position;        // source frames, 32.32 fixed point
    u64 step;            // position increment per output frame, 32.32
    i32 bus;
    i32 priority;
    b32 loop;
    b32 stopping;        // fading out; freed when the ramp ends
    f32 gain, pan;       // current targets as set by the commands
    f32 left, right;     // current channel gains
    f32 target_left, target_right;
    f32 left_step, right_step;
    i32 ramp_frames;     // frames left in the current ramp
    i32 delay_frames;    // output frames left before the voice starts (task B-05)
} bmf_mixer_voice;

typedef struct bmf_mixer_ramp {
    f32 value, target, step;
    i32 frames;
} bmf_mixer_ramp;

// Counters, read from any thread with bmf_atomic_load_* (they are written with atomic stores).
typedef struct bmf_mixer_stats {
    i32 voices_playing;    // after the last render (not counting fading tails)
    i32 voices_fading;     // after the last render
    i64 plays;             // play commands applied
    i64 voices_stolen;     // playing voices faded out to make room
    i64 plays_dropped;     // plays refused: every playing voice had a higher priority
    i64 tails_cut;         // fading voices cut short because every slot was busy
    i64 commands_dropped;  // producer side: the ring was full (main thread writes this one)
    i64 frames_rendered;
    i64 samples_clipped;   // output samples whose mix exceeded the soft clipper's knee
    i64 adpcm_blocks;      // ADPCM blocks decoded into the block buffer (music voices, task 2-30)
} bmf_mixer_stats;

typedef struct bmf_mixer {
    // Producer side (main thread).
    i32 command_written;               // commands published (only grows; atomic store)
    u32 next_handle;                   // last handle issued
    u8 pad0[56];
    // Consumer side (audio thread).
    i32 command_read;                  // commands applied (only grows; atomic store)
    u8 pad1[60];
    bmf_mixer_command commands[BMF_MIXER_COMMAND_CAPACITY];
    bmf_mixer_voice voices[BMF_MIXER_SLOT_COUNT];
    bmf_mixer_ramp bus_gain[BMF_MIXER_BUS_COUNT];
    u64 next_sequence;
    f32 bus_buffer[2][BMF_MIXER_BLOCK_FRAMES * 2];   // music, sfx: interleaved stereo
    // ADPCM block buffer (task 2-30): one decoded block of the voice `block_handle`, plus the
    // frame after its last (the next block's stored first frame; frame 0 at the end of a looping
    // sound; silence at the end of another), so interpolation never reads past it. Shared by all
    // ADPCM voices: a voice decodes again only when the buffer holds another voice's or block.
    i16 block_frames[(BMF_ADPCM_BLOCK_FRAMES + 1) * 2];
    u32 block_handle;                  // 0: holds nothing
    i32 block_index;
    bmf_mixer_stats stats;
} bmf_mixer;

// Soft clipper knee: |x| <= knee passes unchanged; above it the output approaches 1 smoothly
// (continuous value and slope at the knee), never reaching it.
static const f32 BMF_MIXER_CLIP_KNEE = 0.75f;

// Resets the mixer: no voices, empty ring, all bus gains 1, stats zero, handles restart at 1.
// Neither side may use the mixer during the call. O(sizeof(bmf_mixer)).
void bmf_mixer_init(bmf_mixer* m);

// ---------------------------------------------------------------- producer (main thread)
// Queues a voice start and returns its handle (never 0), or 0 when the ring is full (counted in
// stats.commands_dropped). The desc is validated (BMF_ASSERT, see the field
// comments). The voice starts at the next bmf_mixer_render, fading in. O(1).
u32 bmf_mixer_play(bmf_mixer* m, const bmf_mixer_play_desc* desc);
// Queues a fade-out of the voice. A handle whose voice has ended, been stolen or never started
// is ignored when the command is applied. Returns 0 when the ring is full. O(1).
b32 bmf_mixer_stop(bmf_mixer* m, u32 handle);
// Queues a parameter change of the voice (ranges as in bmf_mixer_play_desc; asserted). Gain and
// pan ramp, pitch applies at once. Unknown handles are ignored. Returns 0 when the ring is full. O(1).
b32 bmf_mixer_set_param(bmf_mixer* m, u32 handle, bmf_mixer_param param, f32 value);
// Queues a bus gain change (0..4, ramped). Returns 0 when the ring is full. O(1).
b32 bmf_mixer_set_bus_gain(bmf_mixer* m, bmf_mixer_bus bus, f32 gain);

// ---------------------------------------------------------------- consumer (audio thread)
// Applies every queued command, then writes frame_count interleaved stereo frames to `out`
// (2 * frame_count f32 values, each in (-1, 1)). frame_count >= 0. Never waits, never allocates.
// O(commands * slots + frame_count * playing voices).
void bmf_mixer_render(bmf_mixer* m, f32* out, i32 frame_count);

#endif // BMF_MIXER_H
