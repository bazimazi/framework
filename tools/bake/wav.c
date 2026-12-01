// wav.c: the baker's WAV decoder and resampler (task 1B-30). Contract in wav.h.

#include "wav.h"

static u32 wav_le16(const u8* p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 wav_le32(const u8* p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static i64 wav_gcd(i64 a, i64 b) {
    while (b) { i64 t = a % b; a = b; b = t; }
    return a;
}

// Kernel weight of a source sample at distance d (in source samples) from the output position:
// sinc with the cutoff `cutoff` (cycles per source sample) times a Blackman window that reaches 0
// at +-half_width. Unnormalized (the caller divides by the sum of the weights it uses).
static f32 wav_kernel(f32 d, f32 cutoff, f32 half_width) {
    if (d <= -half_width || d >= half_width) return 0.0f;
    f32 x = BMF_PI * 2.0f * cutoff * d;
    f32 sinc = x == 0.0f ? 1.0f : bmf_sinf(x) / x;
    f32 w = d / half_width;
    f32 window = 0.42f + 0.5f * bmf_cosf(BMF_PI * w) + 0.08f * bmf_cosf(2.0f * BMF_PI * w);
    return sinc * window;
}

// Normalized weights of the `taps` source samples idx - taps/2 + 1 .. idx + taps/2 for an output
// position idx + frac (frac in [0, 1)).
static void wav_weights(f32* weights, i32 taps, f32 frac, f32 cutoff, f32 half_width) {
    f64 sum = 0.0;
    for (i32 t = 0; t < taps; t++) {
        weights[t] = wav_kernel((f32)(t - taps / 2 + 1) - frac, cutoff, half_width);
        sum += weights[t];
    }
    for (i32 t = 0; t < taps; t++) weights[t] = (f32)(weights[t] / sum);
}

static i16 wav_to_i16(f64 v) {
    f64 scaled = v * 32768.0;
    if (!(scaled > -32768.0)) return -32768;   // also NaN (cannot happen: inputs are sanitized)
    if (scaled >= 32767.0) return 32767;
    return (i16)(scaled >= 0.0 ? (i32)(scaled + 0.5) : -(i32)(-scaled + 0.5));
}

bmf_err bmf_wav_decode(const u8* data, i64 size, bmf_arena* arena, bmf_wav_sound* out) {
    BMF_ASSERT((data || size == 0) && size >= 0 && arena && out);
    bmf_memset(out, 0, sizeof *out);
    if (size < 12 || bmf_memcmp(data, "RIFF", 4) != 0 || bmf_memcmp(data + 8, "WAVE", 4) != 0) return BMF_ERR_INVALID;
    i64 end = 8 + (i64)wav_le32(data + 4);
    if (end > size) end = size;   // a RIFF size past the file (streamed writers) is tolerated; chunks are checked

    // ---- chunks
    b32 have_format = 0, have_data = 0;
    u32 format = 0, channels = 0, rate = 0, block_align = 0, bits = 0;
    i64 data_offset = 0, data_size = 0;
    for (i64 pos = 12; end - pos >= 8 && !have_data;) {
        const u8* id = data + pos;
        i64 length = wav_le32(data + pos + 4);
        if (length > end - pos - 8) return BMF_ERR_INVALID;
        const u8* body = data + pos + 8;
        if (bmf_memcmp(id, "fmt ", 4) == 0) {
            if (have_format || length < 16) return BMF_ERR_INVALID;
            format = wav_le16(body);
            channels = wav_le16(body + 2);
            rate = wav_le32(body + 4);
            block_align = wav_le16(body + 12);
            bits = wav_le16(body + 14);
            if (format == 0xFFFE) {   // WAVE_FORMAT_EXTENSIBLE: the real format is the subformat GUID
                static const u8 base_guid_tail[14] = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
                if (length < 40 || wav_le16(body + 16) < 22) return BMF_ERR_INVALID;
                u32 valid_bits = wav_le16(body + 18);
                if (bmf_memcmp(body + 26, base_guid_tail, 14) != 0) return BMF_ERR_UNSUPPORTED;
                format = wav_le16(body + 24);
                if (valid_bits != bits) return BMF_ERR_UNSUPPORTED;   // e.g. 20 valid bits in 24: not 16-bit PCM
            }
            have_format = 1;
        } else if (bmf_memcmp(id, "data", 4) == 0) {
            if (!have_format) return BMF_ERR_INVALID;
            data_offset = pos + 8;
            data_size = length;
            have_data = 1;
        }
        pos += 8 + length + (length & 1);
    }
    if (!have_format || !have_data) return BMF_ERR_INVALID;
    if (!((format == 1 && bits == 16) || (format == 3 && bits == 32))) return BMF_ERR_UNSUPPORTED;
    if (channels == 0) return BMF_ERR_INVALID;
    if (channels > 2) return BMF_ERR_UNSUPPORTED;
    if (rate < BMF_WAV_MIN_RATE || rate > BMF_WAV_MAX_RATE) return BMF_ERR_INVALID;
    if (block_align != channels * bits / 8 || data_size == 0 || data_size % block_align != 0) return BMF_ERR_INVALID;
    i64 frames = data_size / block_align;
    i64 out_frames = (frames * BMF_WAV_OUTPUT_RATE + rate - 1) / rate;
    if (out_frames > 0x7FFFFFFF) return BMF_ERR_RANGE;
    const u8* samples = data + data_offset;
    i32 channel_count = (i32)channels;

    // ---- resampling geometry and the arena check
    b32 resample = rate != BMF_WAV_OUTPUT_RATE;
    f32 band = resample && rate > BMF_WAV_OUTPUT_RATE ? (f32)BMF_WAV_OUTPUT_RATE / (f32)rate : 1.0f;
    f32 cutoff = 0.5f * 0.95f * band;                                      // cycles per source sample
    f32 half_width = (f32)BMF_WAV_SINC_ZERO_CROSSINGS / (2.0f * cutoff);   // source samples
    i32 taps = 2 * (i32)bmf_ceilf(half_width);
    i64 phases = BMF_WAV_OUTPUT_RATE / wav_gcd(rate, BMF_WAV_OUTPUT_RATE);
    b32 tabled = resample && phases <= 4096 && phases <= out_frames;   // a table only when it is the cheaper way (same weights)
    i64 output_bytes = out_frames * channel_count * 2;
    i64 float_bytes = (resample || format == 3) ? frames * channel_count * 4 : 0;
    i64 table_bytes = tabled ? phases * taps * 4 : 0;
    if (arena->reserved - arena->used < output_bytes + float_bytes + table_bytes + taps * 4 + 4 * 64) return BMF_ERR_RANGE;
    i16* output = (i16*)bmf_arena_push(arena, output_bytes);
    i64 temporary_mark = bmf_arena_mark(arena);   // temporaries go after the output and are popped

    if (!resample && format == 1) {   // 16-bit at 48 kHz: the samples as they are
        for (i64 i = 0; i < frames * channel_count; i++) output[i] = (i16)wav_le16(samples + i * 2);
    } else {
        f32* source = (f32*)bmf_arena_push(arena, float_bytes);
        for (i64 i = 0; i < frames * channel_count; i++) {
            if (format == 1) {
                source[i] = (f32)(i16)wav_le16(samples + i * 2) / 32768.0f;
            } else {
                u32 raw = wav_le32(samples + i * 4);
                f32 v;
                bmf_memcpy(&v, &raw, 4);
                source[i] = v != v ? 0.0f : v > 1e30f ? 1.0f : v < -1e30f ? -1.0f : v;   // NaN 0, infinities +-1
            }
        }
        if (!resample) {
            for (i64 i = 0; i < frames * channel_count; i++) output[i] = wav_to_i16(source[i]);
        } else {
            f32* table = tabled ? (f32*)bmf_arena_push(arena, table_bytes) : 0;
            f32* weights = (f32*)bmf_arena_push(arena, (i64)taps * 4);
            i64 step = BMF_WAV_OUTPUT_RATE / phases;   // = gcd: the remainder of n * rate is a multiple of it
            if (tabled)
                for (i64 p = 0; p < phases; p++)
                    wav_weights(table + p * taps, taps, (f32)(p * step) / (f32)BMF_WAV_OUTPUT_RATE, cutoff, half_width);
            for (i64 n = 0; n < out_frames; n++) {
                i64 position = n * rate;
                i64 index = position / BMF_WAV_OUTPUT_RATE;
                i64 remainder = position % BMF_WAV_OUTPUT_RATE;
                const f32* w = table ? table + (remainder / step) * taps : weights;
                if (!table) wav_weights(weights, taps, (f32)remainder / (f32)BMF_WAV_OUTPUT_RATE, cutoff, half_width);
                i64 first = index - taps / 2 + 1;
                for (i32 c = 0; c < channel_count; c++) {
                    f64 sum = 0.0;
                    for (i32 t = 0; t < taps; t++) {
                        i64 s = first + t;
                        if (s >= 0 && s < frames) sum += (f64)w[t] * source[s * channel_count + c];
                    }
                    output[n * channel_count + c] = wav_to_i16(sum);
                }
            }
        }
    }
    bmf_arena_pop_to(arena, temporary_mark);
    out->samples = output;
    out->frame_count = (i32)out_frames;
    out->channel_count = channel_count;
    out->sample_rate = BMF_WAV_OUTPUT_RATE;
    out->source_rate = (i32)rate;
    return BMF_OK;
}
