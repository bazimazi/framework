// adpcm.h: the music codec's encoder (task 2-30). Tools only: the baker encodes assets/music
// with it; the format and the decoder are src/audio/adpcm.h (the runtime never encodes).
//
// Per block and channel the first frame is stored exactly; each later frame gets, among the
// magnitude nearest its difference and the two beside it (with the difference's sign), the
// nibble whose squared error plus the least squared error the next frame can then reach is
// smallest (one frame of lookahead; ties: the smaller magnitude). The encoder runs the decoder's
// exact integer arithmetic, so errors never accumulate. The block's starting step index is
// chosen by trying the index the previous block ended with and BMF_ADPCM_ENCODE_SEARCH indices
// on each side of it, keeping the one with the least squared error over the block (ties: the
// lower index). Deterministic: the same samples give the same bytes on every run and target.
// Measured choices (audio.adpcm.snr, 2026-12-01, -O0 test build, track fixture, a first
// version with helper calls): greedy nearest value with search 0/2/4: 32.58/33.11/33.26 dB at
// 53/124/204 ns a sample; lookahead with search 0/1/2/4: 33.52/33.97/34.14/34.30 dB at
// 199/367/536/890 ns a sample. The chosen lookahead with search 1, written out by hand and
// keeping the best trial's bytes: 237 ns a sample (-O0 + UBSan).
#ifndef BMF_TOOLS_BAKE_ADPCM_H
#define BMF_TOOLS_BAKE_ADPCM_H

#include "../../src/bmf.h"
#include "../../src/audio/adpcm.h"

enum { BMF_ADPCM_ENCODE_SEARCH = 1 };   // starting step indices tried on each side of the carried one

// Encodes frame_count (>= 1) frames of channel_count (1 or 2) interleaved samples into out,
// which receives exactly bmf_adpcm_size(frame_count, channel_count) bytes (padding zeroed).
// Allocates nothing. O(frame_count * channel_count * (2 * BMF_ADPCM_ENCODE_SEARCH + 2) * 12):
// 3 candidates, each with 3 lookahead candidates, per frame and trial.
void bmf_adpcm_encode(const i16* samples, i32 frame_count, i32 channel_count, u8* out);

#endif // BMF_TOOLS_BAKE_ADPCM_H
