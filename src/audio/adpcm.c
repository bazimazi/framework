// adpcm.c: the music codec's decoder (task 2-30). Format and contract in adpcm.h; the encoder is
// tools/bake/adpcm.c. Called by the mixer on the audio thread: no allocation, no waiting.

// One nibble: the predictor and step index advance; returns the new sample. Integers only.
static inline i32 adpcm_decode_nibble(i32 nibble, i32* predictor, i32* index) {
    i32 magnitude = nibble & 7;
    i32 delta = ((2 * magnitude + 1) * (i32)BMF_ADPCM_STEPS[*index]) >> 3;
    i32 value = (nibble & 8) ? *predictor - delta : *predictor + delta;
    value = value < -32768 ? -32768 : value > 32767 ? 32767 : value;
    i32 next = *index + BMF_ADPCM_INDEX_ADJUST[magnitude];
    *index = next < 0 ? 0 : next > BMF_ADPCM_STEP_COUNT - 1 ? BMF_ADPCM_STEP_COUNT - 1 : next;
    *predictor = value;
    return value;
}

i32 bmf_adpcm_decode_block(const u8* data, i32 frame_count, i32 channel_count, i32 block, i16* out) {
    BMF_ASSERT(data && out && frame_count >= 1 && (channel_count == 1 || channel_count == 2) && "bmf_adpcm_decode_block: bad sound");
    BMF_ASSERT(block >= 0 && block < bmf_adpcm_block_count(frame_count) && "bmf_adpcm_decode_block: block out of range");
    i32 first_frame = block * BMF_ADPCM_BLOCK_FRAMES;
    i32 frames = frame_count - first_frame < BMF_ADPCM_BLOCK_FRAMES ? frame_count - first_frame : BMF_ADPCM_BLOCK_FRAMES;
    const u8* block_data = data + (i64)block * bmf_adpcm_block_bytes(channel_count);
    for (i32 c = 0; c < channel_count; c++) {
        const u8* channel = block_data + c * BMF_ADPCM_CHANNEL_BYTES;
        i32 predictor = (i32)(i16)(u16)((u32)channel[0] | (u32)channel[1] << 8);
        i32 index = channel[2] < BMF_ADPCM_STEP_COUNT ? (i32)channel[2] : BMF_ADPCM_STEP_COUNT - 1;
        const u8* nibbles = channel + BMF_ADPCM_HEADER_BYTES;
        i16* target = out + c;
        target[0] = (i16)predictor;
        // Frames 1..frames-1: two per byte (low nibble first), then a last odd one.
        i32 k = 1;
        for (; k + 1 < frames; k += 2) {
            u32 byte = nibbles[(k - 1) >> 1];
            target[k * channel_count] = (i16)adpcm_decode_nibble((i32)(byte & 15u), &predictor, &index);
            target[(k + 1) * channel_count] = (i16)adpcm_decode_nibble((i32)(byte >> 4), &predictor, &index);
        }
        if (k < frames) target[k * channel_count] = (i16)adpcm_decode_nibble((i32)(nibbles[(k - 1) >> 1] & 15u), &predictor, &index);
    }
    return frames;
}

void bmf_adpcm_first_frame(const u8* data, i32 channel_count, i32 block, i16* out) {
    const u8* block_data = data + (i64)block * bmf_adpcm_block_bytes(channel_count);
    for (i32 c = 0; c < channel_count; c++) {
        const u8* channel = block_data + c * BMF_ADPCM_CHANNEL_BYTES;
        out[c] = (i16)(u16)((u32)channel[0] | (u32)channel[1] << 8);
    }
}
