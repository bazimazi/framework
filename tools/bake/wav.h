// wav.h: the baker's WAV decoder and resampler (task 1B-30). Tools only (the baker, the test
// runner). Output is what the mixer plays without resampling: 16-bit samples at 48 kHz, mono or
// stereo as in the file (SPEC §14.2).
//
// Accepted: RIFF/WAVE with a `fmt ` chunk before the `data` chunk; PCM 16-bit or IEEE float
// 32-bit, as WAVE_FORMAT_PCM / WAVE_FORMAT_IEEE_FLOAT or WAVE_FORMAT_EXTENSIBLE with the PCM or
// float subformat; 1 or 2 channels; 1000..384000 Hz. Other chunks (LIST, fact, cue, ...) are
// skipped; odd-sized chunks are followed by their pad byte.
//
// Resampling (when the rate is not 48 kHz): windowed sinc, Blackman window, 16 zero crossings
// on each side of the narrower of the two bands, cutoff at 0.95 of the lower Nyquist frequency,
// weights normalized to sum 1 at every output frame (exact DC). Output frame n is source time
// n * rate / 48000 (exact integer arithmetic for the position); samples outside the sound count
// as 0. 16-bit input at 48 kHz is copied unchanged. Otherwise samples are converted to float
// (16-bit / 32768; float NaN becomes 0, infinities +-1), resampled when needed, scaled by 32768,
// rounded half away from zero and clamped to -32768..32767. Deterministic: the same file gives
// the same samples on every run.
#ifndef BMF_TOOLS_WAV_H
#define BMF_TOOLS_WAV_H

#include "../../src/bmf.h"

enum {
    BMF_WAV_OUTPUT_RATE = 48000,
    BMF_WAV_MIN_RATE = 1000,
    BMF_WAV_MAX_RATE = 384000,
    BMF_WAV_SINC_ZERO_CROSSINGS = 16,
};

typedef struct bmf_wav_sound {
    i16* samples;          // frame_count * channel_count, interleaved
    i32 frame_count;       // ceil(source frames * 48000 / source rate)
    i32 channel_count;     // 1 or 2
    i32 sample_rate;       // always BMF_WAV_OUTPUT_RATE
    i32 source_rate;       // the file's rate
} bmf_wav_sound;

// Decodes the WAV at data[0..size) into 48 kHz 16-bit samples pushed on `arena` (temporary
// buffers are popped before returning; on an error the arena is back where it was and *out is
// zeroed). Errors: BMF_ERR_INVALID (not RIFF/WAVE, a chunk running past the end, no fmt or data
// chunk, data before fmt, a block align that does not match, a data size that is not a whole
// number of frames, a rate outside 1000..384000), BMF_ERR_UNSUPPORTED (another sample format or
// bit depth, more than 2 channels), BMF_ERR_RANGE (the arena cannot hold the buffers, or more than
// 2^31 - 1 output frames). O(size + output frames * taps): 44.1 -> 48 kHz uses 34 taps per output
// sample. Weights come from a table of the 48000 / gcd(rate, 48000) phases when there are at most
// 4096 of them and no more than output frames (44.1 kHz: 160), else they are computed per output
// frame; both give the same weights.
bmf_err bmf_wav_decode(const u8* data, i64 size, bmf_arena* arena, bmf_wav_sound* out);

#endif // BMF_TOOLS_WAV_H
