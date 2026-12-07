// mixer.c: the audio mixer (task 1B-20). See mixer.h for the model and src/audio/README.md for
// the data layout and limits.

void bmf_mixer_init(bmf_mixer* m) {
    bmf_memset(m, 0, (i64)sizeof *m);
    for (i32 bus = 0; bus < BMF_MIXER_BUS_COUNT; bus++) {
        m->bus_gain[bus].value = 1.0f;
        m->bus_gain[bus].target = 1.0f;
    }
}

// ---------------------------------------------------------------- producer

// Writes one command into the ring. Only the producer writes command_written; the consumer's
// command_read tells how many slots it has finished with. Counters wrap as u32.
static b32 mixer_push(bmf_mixer* m, const bmf_mixer_command* command) {
    u32 written = (u32)m->command_written;
    u32 read = (u32)bmf_atomic_load_i32(&m->command_read);
    if (written - read >= (u32)BMF_MIXER_COMMAND_CAPACITY) {
        bmf_atomic_add_i64(&m->stats.commands_dropped, 1);
        return 0;
    }
    m->commands[written & (u32)(BMF_MIXER_COMMAND_CAPACITY - 1)] = *command;
    bmf_atomic_store_i32(&m->command_written, (i32)(written + 1u));   // release: publishes the slot
    return 1;
}

u32 bmf_mixer_play(bmf_mixer* m, const bmf_mixer_play_desc* desc) {
    const bmf_mixer_sound* s = &desc->sound;
    BMF_ASSERT((s->samples != 0) != (s->adpcm != 0) && s->frame_count >= 1 && "bmf_mixer_play: the sound needs samples or adpcm blocks (one of them)");
    BMF_ASSERT((s->channel_count == 1 || s->channel_count == 2) && "bmf_mixer_play: channel_count must be 1 or 2");
    BMF_ASSERT(s->sample_rate >= 8000 && s->sample_rate <= 192000 && "bmf_mixer_play: sample_rate must be 8000..192000");
    BMF_ASSERT(desc->gain >= 0.0f && desc->gain <= 1.0f && "bmf_mixer_play: gain must be 0..1");
    BMF_ASSERT(desc->pan >= -1.0f && desc->pan <= 1.0f && "bmf_mixer_play: pan must be -1..1");
    BMF_ASSERT(desc->pitch >= 1.0f / 16.0f && desc->pitch <= 16.0f && "bmf_mixer_play: pitch must be 1/16..16");
    BMF_ASSERT((desc->bus == BMF_MIXER_BUS_MUSIC || desc->bus == BMF_MIXER_BUS_SFX) && "bmf_mixer_play: bus must be MUSIC or SFX");
    BMF_ASSERT(desc->delay_frames >= 0 && desc->delay_frames <= BMF_MIXER_MAX_DELAY_FRAMES && "bmf_mixer_play: delay_frames must be 0..BMF_MIXER_MAX_DELAY_FRAMES");
    (void)s;   // only the asserts read it (release builds compile them out)
    u32 handle = m->next_handle + 1u;
    if (handle == 0) handle = 1;   // after 2^32 - 1 plays
    bmf_mixer_command command = { .type = BMF_MIXER_COMMAND_PLAY, .handle = handle, .play = *desc };
    if (!mixer_push(m, &command)) return 0;
    m->next_handle = handle;
    return handle;
}

b32 bmf_mixer_stop(bmf_mixer* m, u32 handle) {
    bmf_mixer_command command = { .type = BMF_MIXER_COMMAND_STOP, .handle = handle };
    return mixer_push(m, &command);
}

b32 bmf_mixer_set_param(bmf_mixer* m, u32 handle, bmf_mixer_param param, f32 value) {
    BMF_ASSERT((param != BMF_MIXER_PARAM_GAIN || (value >= 0.0f && value <= 1.0f)) && "bmf_mixer_set_param: gain must be 0..1");
    BMF_ASSERT((param != BMF_MIXER_PARAM_PAN || (value >= -1.0f && value <= 1.0f)) && "bmf_mixer_set_param: pan must be -1..1");
    BMF_ASSERT((param != BMF_MIXER_PARAM_PITCH || (value >= 1.0f / 16.0f && value <= 16.0f)) && "bmf_mixer_set_param: pitch must be 1/16..16");
    BMF_ASSERT(param >= BMF_MIXER_PARAM_GAIN && param <= BMF_MIXER_PARAM_PITCH && "bmf_mixer_set_param: unknown param");
    bmf_mixer_command command = { .type = BMF_MIXER_COMMAND_SET_PARAM, .handle = handle, .index = (i32)param, .value = value };
    return mixer_push(m, &command);
}

b32 bmf_mixer_set_bus_gain(bmf_mixer* m, bmf_mixer_bus bus, f32 gain) {
    BMF_ASSERT(bus >= BMF_MIXER_BUS_MASTER && bus < BMF_MIXER_BUS_COUNT && "bmf_mixer_set_bus_gain: unknown bus");
    BMF_ASSERT(gain >= 0.0f && gain <= 4.0f && "bmf_mixer_set_bus_gain: gain must be 0..4");
    bmf_mixer_command command = { .type = BMF_MIXER_COMMAND_SET_BUS_GAIN, .index = (i32)bus, .value = gain };
    return mixer_push(m, &command);
}

// ---------------------------------------------------------------- consumer

// Position increment per output frame in 32.32 source frames. pitch is in 1/16..16 and the rate
// in 8000..192000, so the step is below 2^6 frames and fits easily.
static u64 mixer_step(i32 sample_rate, f32 pitch) {
    f64 step = (f64)sample_rate * (f64)pitch / (f64)BMF_MIXER_SAMPLE_RATE * 4294967296.0;
    return (u64)(step + 0.5);
}

// Starts a ramp of the channel gains from their current values to gain * pan law (0 when the
// voice is stopping). Mono: constant power, angle (pan + 1) * pi / 4. Stereo: balance.
static void mixer_voice_retarget(bmf_mixer_voice* v) {
    f32 left, right;
    if (v->channel_count == 1) {
        f32 sine, cosine;
        bmf_fast_sincosf((v->pan + 1.0f) * 0.785398163f, &sine, &cosine);
        left = cosine;
        right = sine;
    } else {
        left = v->pan <= 0.0f ? 1.0f : 1.0f - v->pan;
        right = v->pan >= 0.0f ? 1.0f : 1.0f + v->pan;
    }
    f32 gain = v->stopping ? 0.0f : v->gain;
    v->target_left = gain * left;
    v->target_right = gain * right;
    v->left_step = (v->target_left - v->left) * (1.0f / (f32)BMF_MIXER_RAMP_FRAMES);
    v->right_step = (v->target_right - v->right) * (1.0f / (f32)BMF_MIXER_RAMP_FRAMES);
    v->ramp_frames = BMF_MIXER_RAMP_FRAMES;
}

static void mixer_voice_begin_stop(bmf_mixer_voice* v) {
    if (v->delay_frames > 0) { v->handle = 0; return; }   // never started (task B-05): nothing to fade
    v->stopping = 1;
    mixer_voice_retarget(v);
}

static void mixer_ramp_set(bmf_mixer_ramp* r, f32 target) {
    r->target = target;
    r->step = (target - r->value) * (1.0f / (f32)BMF_MIXER_RAMP_FRAMES);
    r->frames = BMF_MIXER_RAMP_FRAMES;
}

static inline void mixer_ramp_advance(bmf_mixer_ramp* r) {
    if (r->frames > 0) {
        r->value += r->step;
        r->frames -= 1;
        if (r->frames == 0) r->value = r->target;   // land exactly, no drift
    }
}

// The playing (not stopping) voice with this handle, or 0.
static bmf_mixer_voice* mixer_find_playing(bmf_mixer* m, u32 handle) {
    if (handle == 0) return 0;
    for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT; i++) {
        bmf_mixer_voice* v = &m->voices[i];
        if (v->handle == handle && !v->stopping) return v;
    }
    return 0;
}

static void mixer_apply_play(bmf_mixer* m, const bmf_mixer_command* command) {
    const bmf_mixer_play_desc* desc = &command->play;
    // Steal when every playing voice is taken: the lowest priority, the oldest among equals.
    i32 playing = 0;
    bmf_mixer_voice* victim = 0;
    for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT; i++) {
        bmf_mixer_voice* v = &m->voices[i];
        if (v->handle == 0 || v->stopping) continue;
        playing++;
        if (!victim || v->priority < victim->priority || (v->priority == victim->priority && v->sequence < victim->sequence)) victim = v;
    }
    if (playing >= BMF_MIXER_MAX_VOICES) {
        if (victim->priority > desc->priority) {
            bmf_atomic_store_i64(&m->stats.plays_dropped, m->stats.plays_dropped + 1);
            return;
        }
        mixer_voice_begin_stop(victim);
        bmf_atomic_store_i64(&m->stats.voices_stolen, m->stats.voices_stolen + 1);
    }
    // A free slot, else the quietest fading voice (at least BMF_MIXER_TAIL_VOICES slots are free
    // or fading here, because at most BMF_MIXER_MAX_VOICES - 1 voices are playing).
    bmf_mixer_voice* slot = 0;
    for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT && !slot; i++) {
        if (m->voices[i].handle == 0) slot = &m->voices[i];
    }
    if (!slot) {
        f32 quietest = 0.0f;
        for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT; i++) {
            bmf_mixer_voice* v = &m->voices[i];
            if (!v->stopping) continue;
            f32 level = bmf_fabsf(v->left) > bmf_fabsf(v->right) ? bmf_fabsf(v->left) : bmf_fabsf(v->right);
            if (!slot || level < quietest) { slot = v; quietest = level; }
        }
        BMF_ASSERT(slot && "mixer: no free or fading slot (cannot happen)");
        bmf_atomic_store_i64(&m->stats.tails_cut, m->stats.tails_cut + 1);
    }
    bmf_memset(slot, 0, (i64)sizeof *slot);
    slot->samples = desc->sound.samples;
    slot->adpcm = desc->sound.adpcm;
    slot->frame_count = desc->sound.frame_count;
    slot->channel_count = desc->sound.channel_count;
    slot->sample_rate = desc->sound.sample_rate;
    slot->handle = command->handle;
    if (m->block_handle == command->handle) m->block_handle = 0;   // handles repeat after 2^32 plays: never reuse a block of another sound
    slot->sequence = m->next_sequence++;
    slot->step = mixer_step(desc->sound.sample_rate, desc->pitch);
    slot->bus = (i32)desc->bus;
    slot->priority = desc->priority;
    slot->loop = desc->loop;
    slot->gain = desc->gain;
    slot->pan = desc->pan;
    slot->delay_frames = desc->delay_frames;   // task B-05: silent until then, the fade-in starts after it
    mixer_voice_retarget(slot);   // fades in from 0
}

static void mixer_apply(bmf_mixer* m, const bmf_mixer_command* command) {
    switch (command->type) {
    case BMF_MIXER_COMMAND_PLAY:
        mixer_apply_play(m, command);
        bmf_atomic_store_i64(&m->stats.plays, m->stats.plays + 1);
        break;
    case BMF_MIXER_COMMAND_STOP: {
        bmf_mixer_voice* v = mixer_find_playing(m, command->handle);
        if (v) mixer_voice_begin_stop(v);
    } break;
    case BMF_MIXER_COMMAND_SET_PARAM: {
        bmf_mixer_voice* v = mixer_find_playing(m, command->handle);
        if (!v) break;
        if (command->index == BMF_MIXER_PARAM_GAIN) { v->gain = command->value; mixer_voice_retarget(v); }
        else if (command->index == BMF_MIXER_PARAM_PAN) { v->pan = command->value; mixer_voice_retarget(v); }
        else v->step = mixer_step(v->sample_rate, command->value);
    } break;
    case BMF_MIXER_COMMAND_SET_BUS_GAIN:
        mixer_ramp_set(&m->bus_gain[command->index], command->value);
        break;
    }
}

// Mixes up to `frames` frames of one voice into an interleaved stereo bus buffer. Frees the slot
// (handle 0) when a non-looping voice runs past its last frame or a fade-out ends. Linear
// interpolation between frame i and i + 1 (the frame after the last is frame 0 when looping,
// silence otherwise).
static void mixer_voice_mix(bmf_mixer_voice* v, f32* bus, i32 frames) {
    const f32 sample_scale = 1.0f / 32768.0f;
    const u64 end = (u64)(u32)v->frame_count << 32;
    const i16* samples = v->samples;
    u32 frame_count = (u32)v->frame_count;
    for (i32 f = 0; f < frames; f++) {
        if (v->position >= end) {
            if (!v->loop) { v->handle = 0; return; }
            v->position %= end;
        }
        u32 index = (u32)(v->position >> 32);
        f32 fraction = (f32)((u32)v->position >> 8) * (1.0f / 16777216.0f);   // top 24 bits: exact in f32
        u32 next = index + 1u;
        b32 has_next = 1;
        if (next >= frame_count) {
            if (v->loop) next = 0;
            else has_next = 0;
        }
        f32 out_left, out_right;
        if (v->channel_count == 1) {
            f32 a = (f32)samples[index];
            f32 b = has_next ? (f32)samples[next] : 0.0f;
            f32 x = (a + (b - a) * fraction) * sample_scale;
            out_left = x * v->left;
            out_right = x * v->right;
        } else {
            f32 a_left = (f32)samples[2 * index], a_right = (f32)samples[2 * index + 1];
            f32 b_left = has_next ? (f32)samples[2 * next] : 0.0f;
            f32 b_right = has_next ? (f32)samples[2 * next + 1] : 0.0f;
            out_left = (a_left + (b_left - a_left) * fraction) * sample_scale * v->left;
            out_right = (a_right + (b_right - a_right) * fraction) * sample_scale * v->right;
        }
        bus[2 * f] += out_left;
        bus[2 * f + 1] += out_right;
        if (v->ramp_frames > 0) {
            v->left += v->left_step;
            v->right += v->right_step;
            v->ramp_frames -= 1;
            if (v->ramp_frames == 0) {
                v->left = v->target_left;
                v->right = v->target_right;
                if (v->stopping) { v->handle = 0; return; }
            }
        }
        v->position += v->step;
    }
}

// Fills the block buffer with block `block` of the ADPCM voice v, plus the frame after its last:
// the next block's stored first frame, frame 0 when the block is the last of a looping sound,
// silence otherwise (the same frames a PCM voice interpolates towards).
static void mixer_block_fill(bmf_mixer* m, const bmf_mixer_voice* v, i32 block) {
    i32 channels = v->channel_count;
    i32 frames = bmf_adpcm_decode_block(v->adpcm, v->frame_count, channels, block, m->block_frames);
    i16* after = m->block_frames + frames * channels;
    if (block + 1 < bmf_adpcm_block_count(v->frame_count)) bmf_adpcm_first_frame(v->adpcm, channels, block + 1, after);
    else if (v->loop) bmf_adpcm_first_frame(v->adpcm, channels, 0, after);
    else for (i32 c = 0; c < channels; c++) after[c] = 0;
    m->block_handle = v->handle;
    m->block_index = block;
    bmf_atomic_store_i64(&m->stats.adpcm_blocks, m->stats.adpcm_blocks + 1);
}

// mixer_voice_mix for an ADPCM voice: the same loop, reading frames i and i + 1 from the block
// buffer, which is refilled when i enters another block (or another voice used it meanwhile).
// Frame i + 1 of a block's last frame is the buffer's extra frame, so no frame needs a test.
static void mixer_voice_mix_adpcm(bmf_mixer* m, bmf_mixer_voice* v, f32* bus, i32 frames) {
    const f32 sample_scale = 1.0f / 32768.0f;
    const u64 end = (u64)(u32)v->frame_count << 32;
    const i16* buffer = m->block_frames;
    for (i32 f = 0; f < frames; f++) {
        if (v->position >= end) {
            if (!v->loop) { v->handle = 0; return; }
            v->position %= end;
        }
        u32 index = (u32)(v->position >> 32);
        i32 block = (i32)(index / (u32)BMF_ADPCM_BLOCK_FRAMES);
        if (m->block_handle != v->handle || m->block_index != block) mixer_block_fill(m, v, block);
        u32 local = index % (u32)BMF_ADPCM_BLOCK_FRAMES;
        f32 fraction = (f32)((u32)v->position >> 8) * (1.0f / 16777216.0f);   // top 24 bits: exact in f32
        f32 out_left, out_right;
        if (v->channel_count == 1) {
            f32 a = (f32)buffer[local];
            f32 b = (f32)buffer[local + 1];
            f32 x = (a + (b - a) * fraction) * sample_scale;
            out_left = x * v->left;
            out_right = x * v->right;
        } else {
            f32 a_left = (f32)buffer[2 * local], a_right = (f32)buffer[2 * local + 1];
            f32 b_left = (f32)buffer[2 * local + 2], b_right = (f32)buffer[2 * local + 3];
            out_left = (a_left + (b_left - a_left) * fraction) * sample_scale * v->left;
            out_right = (a_right + (b_right - a_right) * fraction) * sample_scale * v->right;
        }
        bus[2 * f] += out_left;
        bus[2 * f + 1] += out_right;
        if (v->ramp_frames > 0) {
            v->left += v->left_step;
            v->right += v->right_step;
            v->ramp_frames -= 1;
            if (v->ramp_frames == 0) {
                v->left = v->target_left;
                v->right = v->target_right;
                if (v->stopping) { v->handle = 0; return; }
            }
        }
        v->position += v->step;
    }
}

// Passes |x| <= knee unchanged; above, knee + (1 - knee) * u / (1 + u) with u the excess over
// the knee in units of (1 - knee): continuous value and slope at the knee, below 1 for all x.
static inline f32 mixer_soft_clip(f32 x, i64* clipped) {
    f32 a = bmf_fabsf(x);
    if (a <= BMF_MIXER_CLIP_KNEE) return x;
    *clipped += 1;
    f32 u = (a - BMF_MIXER_CLIP_KNEE) * (1.0f / (1.0f - BMF_MIXER_CLIP_KNEE));
    f32 y = BMF_MIXER_CLIP_KNEE + (1.0f - BMF_MIXER_CLIP_KNEE) * (u / (1.0f + u));
    return x < 0.0f ? -y : y;
}

void bmf_mixer_render(bmf_mixer* m, f32* out, i32 frame_count) {
    BMF_ASSERT(frame_count >= 0 && (out != 0 || frame_count == 0) && "bmf_mixer_render: bad output");
    // Commands: everything published so far, in order. command_read is released only after the
    // slots were read, so the producer never overwrites a slot still being applied.
    u32 read = (u32)m->command_read;
    u32 written = (u32)bmf_atomic_load_i32(&m->command_written);   // acquire: the slots are visible
    while (read != written) {
        mixer_apply(m, &m->commands[read & (u32)(BMF_MIXER_COMMAND_CAPACITY - 1)]);
        read++;
    }
    bmf_atomic_store_i32(&m->command_read, (i32)read);

    i64 clipped = 0;
    for (i32 done = 0; done < frame_count;) {
        i32 frames = frame_count - done < BMF_MIXER_BLOCK_FRAMES ? frame_count - done : BMF_MIXER_BLOCK_FRAMES;
        f32* music = m->bus_buffer[0];
        f32* sfx = m->bus_buffer[1];
        bmf_memset(music, 0, (i64)frames * 2 * (i64)sizeof(f32));
        bmf_memset(sfx, 0, (i64)frames * 2 * (i64)sizeof(f32));
        for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT; i++) {
            bmf_mixer_voice* v = &m->voices[i];
            if (v->handle == 0) continue;
            f32* bus = v->bus == BMF_MIXER_BUS_MUSIC ? music : sfx;
            i32 skip = 0;
            if (v->delay_frames > 0) {   // a delayed play (task B-05): silent until its frame
                if (v->delay_frames >= frames) { v->delay_frames -= frames; continue; }
                skip = v->delay_frames;
                v->delay_frames = 0;
            }
            if (v->adpcm) mixer_voice_mix_adpcm(m, v, bus + 2 * skip, frames - skip);
            else mixer_voice_mix(v, bus + 2 * skip, frames - skip);
        }
        bmf_mixer_ramp* master_gain = &m->bus_gain[BMF_MIXER_BUS_MASTER];
        bmf_mixer_ramp* music_gain = &m->bus_gain[BMF_MIXER_BUS_MUSIC];
        bmf_mixer_ramp* sfx_gain = &m->bus_gain[BMF_MIXER_BUS_SFX];
        f32* target = out + 2 * (i64)done;
        for (i32 f = 0; f < frames; f++) {
            f32 left = (music[2 * f] * music_gain->value + sfx[2 * f] * sfx_gain->value) * master_gain->value;
            f32 right = (music[2 * f + 1] * music_gain->value + sfx[2 * f + 1] * sfx_gain->value) * master_gain->value;
            target[2 * f] = mixer_soft_clip(left, &clipped);
            target[2 * f + 1] = mixer_soft_clip(right, &clipped);
            mixer_ramp_advance(master_gain);
            mixer_ramp_advance(music_gain);
            mixer_ramp_advance(sfx_gain);
        }
        done += frames;
    }

    i32 playing = 0, fading = 0;
    for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT; i++) {
        if (m->voices[i].handle == 0) continue;
        if (m->voices[i].stopping) fading++;
        else playing++;
    }
    bmf_atomic_store_i32(&m->stats.voices_playing, playing);
    bmf_atomic_store_i32(&m->stats.voices_fading, fading);
    bmf_atomic_store_i64(&m->stats.frames_rendered, m->stats.frames_rendered + frame_count);
    bmf_atomic_store_i64(&m->stats.samples_clipped, m->stats.samples_clipped + clipped);
}
