// adpcm.c: the music codec's encoder (task 2-30). Contract in adpcm.h; format in
// src/audio/adpcm.h. The inner loop is written out by hand (no helper calls): the baker runs as
// an -O0 + UBSan build, where calls dominate.

#include "adpcm.h"

// Codes one channel of one block: input frames x[0], x[stride], ... (frames of them), starting at
// step index `index`, into out (BMF_ADPCM_CHANNEL_BYTES, zeroed here). Returns the squared error
// over the block; *end_index gets the step index after the last frame.
static i64 adpcm_encode_channel(const i16* x, i32 stride, i32 frames, i32 index, u8* out, i32* end_index) {
    bmf_memset(out, 0, BMF_ADPCM_CHANNEL_BYTES);
    u16 first = (u16)x[0];
    out[0] = (u8)(first & 0xFFu);
    out[1] = (u8)(first >> 8);
    out[2] = (u8)index;
    i32 predictor = x[0];
    i64 error_sum = 0;
    for (i32 k = 1; k < frames; k++) {
        i32 target = x[(i64)k * stride];
        i32 diff = target - predictor;
        i32 sign = diff < 0 ? 8 : 0;
        i32 step = BMF_ADPCM_STEPS[index];
        i32 guess = ((diff < 0 ? -diff : diff) * 4) / step;   // the boundary between m and m + 1 is near (m + 1) * step / 4
        if (guess > 7) guess = 7;
        b32 has_next = k + 1 < frames;
        i32 next_target = has_next ? x[(i64)(k + 1) * stride] : 0;
        // Each candidate magnitude is scored by its own squared error plus the least one the next
        // frame can then reach (one frame of lookahead); ties keep the smaller magnitude.
        i32 best_magnitude = 0, best_value = 0;
        i64 best_score = -1, best_error = 0;
        for (i32 m = guess > 0 ? guess - 1 : 0; m <= guess + 1 && m <= 7; m++) {
            i32 delta = ((2 * m + 1) * step) >> 3;
            i32 value = sign ? predictor - delta : predictor + delta;
            value = value < -32768 ? -32768 : value > 32767 ? 32767 : value;
            i64 e = (i64)(target - value) * (i64)(target - value);
            i64 score = e;
            if (has_next) {
                i32 next_index = index + BMF_ADPCM_INDEX_ADJUST[m];
                next_index = next_index < 0 ? 0 : next_index > BMF_ADPCM_STEP_COUNT - 1 ? BMF_ADPCM_STEP_COUNT - 1 : next_index;
                i32 next_step = BMF_ADPCM_STEPS[next_index];
                i32 next_diff = next_target - value;
                i32 next_guess = ((next_diff < 0 ? -next_diff : next_diff) * 4) / next_step;
                if (next_guess > 7) next_guess = 7;
                i64 next_best = -1;
                for (i32 n = next_guess > 0 ? next_guess - 1 : 0; n <= next_guess + 1 && n <= 7; n++) {
                    i32 next_delta = ((2 * n + 1) * next_step) >> 3;
                    i32 next_value = next_diff < 0 ? value - next_delta : value + next_delta;
                    next_value = next_value < -32768 ? -32768 : next_value > 32767 ? 32767 : next_value;
                    i64 ne = (i64)(next_target - next_value) * (i64)(next_target - next_value);
                    if (next_best < 0 || ne < next_best) next_best = ne;
                }
                score += next_best;
            }
            if (best_score < 0 || score < best_score) { best_score = score; best_error = e; best_magnitude = m; best_value = value; }
        }
        error_sum += best_error;
        predictor = best_value;
        i32 next_index = index + BMF_ADPCM_INDEX_ADJUST[best_magnitude];
        index = next_index < 0 ? 0 : next_index > BMF_ADPCM_STEP_COUNT - 1 ? BMF_ADPCM_STEP_COUNT - 1 : next_index;
        i32 nibble = sign | best_magnitude;
        i32 n = k - 1;   // nibble n: byte n / 2, low nibble first
        out[BMF_ADPCM_HEADER_BYTES + (n >> 1)] |= (u8)((n & 1) ? nibble << 4 : nibble);
    }
    *end_index = index;
    return error_sum;
}

void bmf_adpcm_encode(const i16* samples, i32 frame_count, i32 channel_count, u8* out) {
    BMF_ASSERT(samples && out && frame_count >= 1 && (channel_count == 1 || channel_count == 2) && "bmf_adpcm_encode: bad input");
    i32 block_count = bmf_adpcm_block_count(frame_count);
    i32 block_bytes = bmf_adpcm_block_bytes(channel_count);
    i32 carried[2] = { 0, 0 };   // the step index each channel ended the previous block with
    for (i32 b = 0; b < block_count; b++) {
        i32 first_frame = b * BMF_ADPCM_BLOCK_FRAMES;
        i32 frames = frame_count - first_frame < BMF_ADPCM_BLOCK_FRAMES ? frame_count - first_frame : BMF_ADPCM_BLOCK_FRAMES;
        for (i32 c = 0; c < channel_count; c++) {
            const i16* x = samples + (i64)first_frame * channel_count + c;
            u8* channel_out = out + (i64)b * block_bytes + (i64)c * BMF_ADPCM_CHANNEL_BYTES;
            i32 low = carried[c] - BMF_ADPCM_ENCODE_SEARCH, high = carried[c] + BMF_ADPCM_ENCODE_SEARCH;
            if (low < 0) low = 0;
            if (high > BMF_ADPCM_STEP_COUNT - 1) high = BMF_ADPCM_STEP_COUNT - 1;
            i64 best_error = -1;
            for (i32 index = low; index <= high; index++) {   // ascending: ties keep the lower index
                u8 trial[BMF_ADPCM_CHANNEL_BYTES];
                i32 end_index = 0;
                i64 e = adpcm_encode_channel(x, channel_count, frames, index, trial, &end_index);
                if (best_error >= 0 && e >= best_error) continue;
                best_error = e;
                carried[c] = end_index;
                bmf_memcpy(channel_out, trial, BMF_ADPCM_CHANNEL_BYTES);
            }
        }
    }
}
