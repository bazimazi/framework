// adpcm.h: the music codec (task 2-30): 4-bit adaptive differential PCM in independent blocks.
// Engine side. The baker encodes assets/music/*.wav with it (tools/bake/adpcm.h); the mixer
// decodes each playing music voice one block at a time into its block buffer (mixer.c), so a
// music asset never exists as PCM in memory. Sound effects stay PCM16.
//
// Block layout (little-endian), BMF_ADPCM_BLOCK_FRAMES frames per block, channel_count channels:
//   for each channel c (0, then 1), BMF_ADPCM_CHANNEL_BYTES bytes:
//     i16 first   the block's first frame of this channel, stored exactly (also the predictor)
//     u8  index   the step index the block starts with (values above BMF_ADPCM_STEP_COUNT - 1
//                 decode as BMF_ADPCM_STEP_COUNT - 1, so any byte decodes safely)
//     u8  0
//     128 bytes   nibble k (k = 0..254) codes frame k + 1: byte k / 2, low nibble first; the
//                 256th nibble is 0 (padding)
// The last block may hold fewer frames (frame_count is in the pak entry); its unused nibbles are
// 0. A sound of F frames takes ceil(F / 256) blocks: bmf_adpcm_size. 4.125 bits per sample.
//
// Decoding a nibble (sign bit 8, magnitude m = nibble & 7) with step = BMF_ADPCM_STEPS[index]:
//   delta = ((2m + 1) * step) >> 3;  predictor += sign ? -delta : delta;  clamp to [-32768, 32767]
//   index += BMF_ADPCM_INDEX_ADJUST[m];  clamp to [0, BMF_ADPCM_STEP_COUNT - 1]
// Integers only: the same bytes decode to the same samples on every target. The step table is
// step[0] = 7, step[i + 1] = max(step[i] + 1, (step[i] * 11 + 5) / 10), the last one capped at
// 32767 (audio.adpcm.tables recomputes it).
#ifndef BMF_AUDIO_ADPCM_H
#define BMF_AUDIO_ADPCM_H

#include "../bmf.h"

enum {
    BMF_ADPCM_BLOCK_FRAMES = 256,      // frames per block (the first stored, 255 coded)
    BMF_ADPCM_HEADER_BYTES = 4,        // per channel: first sample, step index, 0
    BMF_ADPCM_CHANNEL_BYTES = 132,     // per channel per block: header + 128 bytes of nibbles
    BMF_ADPCM_STEP_COUNT = 89,
};

static const i16 BMF_ADPCM_STEPS[BMF_ADPCM_STEP_COUNT] = {
    7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 61, 67, 74, 81, 89, 98, 108, 119,
    131, 144, 158, 174, 191, 210, 231, 254, 279, 307, 338, 372, 409, 450, 495, 545, 600, 660, 726, 799, 879, 967, 1064,
    1170, 1287, 1416, 1558, 1714, 1885, 2074, 2281, 2509, 2760, 3036, 3340, 3674, 4041, 4445, 4890, 5379, 5917, 6509,
    7160, 7876, 8664, 9530, 10483, 11531, 12684, 13952, 15347, 16882, 18570, 20427, 22470, 24717, 27189, 29908, 32767,
};

// Step index change after a nibble of magnitude m: small codes shrink the step, large ones grow it.
static const i8 BMF_ADPCM_INDEX_ADJUST[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

// Blocks of a sound of frame_count frames (>= 1). O(1).
static inline i32 bmf_adpcm_block_count(i32 frame_count) { return (frame_count + BMF_ADPCM_BLOCK_FRAMES - 1) / BMF_ADPCM_BLOCK_FRAMES; }

// Bytes of one block with channel_count (1 or 2) channels. O(1).
static inline i32 bmf_adpcm_block_bytes(i32 channel_count) { return channel_count * BMF_ADPCM_CHANNEL_BYTES; }

// Bytes of a whole sound: blocks * block bytes. O(1).
static inline i64 bmf_adpcm_size(i32 frame_count, i32 channel_count) {
    return (i64)bmf_adpcm_block_count(frame_count) * (i64)bmf_adpcm_block_bytes(channel_count);
}

// Decodes block `block` (0..bmf_adpcm_block_count(frame_count) - 1) of the sound at `data`
// (bmf_adpcm_size(frame_count, channel_count) bytes) into out: its frames, interleaved
// (channel_count i16 per frame, at most BMF_ADPCM_BLOCK_FRAMES frames). Returns the frame count
// (BMF_ADPCM_BLOCK_FRAMES, fewer in the last block). Reads only that block. O(frames).
i32 bmf_adpcm_decode_block(const u8* data, i32 frame_count, i32 channel_count, i32 block, i16* out);

// The first frame of block `block` (channel_count samples into out), straight from its header:
// the sample after the previous block's last, without decoding. O(1).
void bmf_adpcm_first_frame(const u8* data, i32 channel_count, i32 block, i16* out);

#endif // BMF_AUDIO_ADPCM_H
