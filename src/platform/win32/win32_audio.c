// win32_audio.c: the audio device on Windows (task 1B-22, SPEC §14.2). Contract in platform.h;
// measured numbers in src/audio/README.md.
//
// WASAPI shared mode, event driven, on a platform thread registered with MMCSS ("Pro Audio",
// avrt.dll, amendment A-07). COM is initialized (multithreaded) on the audio thread only.
// Opening the default render device (console role) tries, in order:
//   1. Low latency: when the device's mix format is f32 at 48 kHz, IAudioClient3::
//      InitializeSharedAudioStream at that format with the longest period the audio engine allows
//      up to BMF_AUDIO_TARGET_PERIOD_FRAMES (10 ms). bmf maps its stereo output onto the device's
//      channels (win32_audio_convert).
//   2. Shared: IAudioClient::Initialize, event driven, with a buffer of two default periods: at the
//      mix format when that is f32 at 48 kHz, else at 48 kHz stereo f32 with AUTOCONVERTPCM, so
//      Windows converts the sample rate and the sample format.
//   3. Null: no usable device. The callback runs in real time into a scratch buffer; the default
//      device is tried again every BMF_AUDIO_RETRY_MS.
// Reopen triggers: the default render device changed (an IMMNotificationClient, a static COM
// object whose methods only set a flag and an event), AUDCLNT_E_DEVICE_INVALIDATED or another
// stream error (unplugged device, audio service restart), no buffer event for BMF_AUDIO_STALL_MS,
// and bmf_platform_audio_reopen.
// Underruns: see win32_audio_is_underrun.

static struct {
    bmf_thread thread;
    bmf_audio_desc desc;
    HANDLE control_event;     // auto-reset: stop or reopen requested (created once, never closed)
    HANDLE stream_event;      // auto-reset: WASAPI buffer event (created once, never closed)
    i32 stop_requested;       // atomic
    i32 reopen_requested;     // atomic
    // Device state: audio thread only.
    IMMDeviceEnumerator* enumerator;
    b32 notifications_registered;
    IMMDevice* device;
    IAudioClient* client;
    IAudioRenderClient* render_client;
    i32 channels;             // channels of the stream buffer (f32 samples)
    u32 buffer_frames;
    u32 period_frames;        // 48 kHz frames
    b32 filled_once;          // underruns count only after the first fill
    i64 last_wake_ns;
    i64 null_start_ns;        // null mode pacing: frames due = elapsed time * 48 kHz
    i64 null_frames;
    // Stats: written by the audio thread with atomic stores, read by any thread.
    i32 stat_mode, stat_device_rate, stat_device_channels, stat_period_frames, stat_buffer_frames;
    i64 stat_frames_rendered, stat_wakes, stat_underruns, stat_opens, stat_open_failures, stat_last_open_ns;
    i64 stat_wake_max_ns, stat_render_max_ns;
    f32 scratch[2 * BMF_AUDIO_MAX_CALLBACK_FRAMES];
} win32_audio;

static void win32_audio_stat_add(i64* stat, i64 value) {   // single writer: the audio thread
    bmf_atomic_store_i64(stat, bmf_atomic_load_i64(stat) + value);
}

static void win32_audio_stat_max(i64* stat, i64 value) {
    if (value > bmf_atomic_load_i64(stat)) bmf_atomic_store_i64(stat, value);
}

// ---------------------------------------------------------------- device change notifications
static HRESULT win32_audio_notify_query_interface(IMMNotificationClient* self, const GUID* iid, void** out) {
    if (bmf_memcmp(iid, &WIN32_IID_IUnknown, sizeof(GUID)) == 0 ||
        bmf_memcmp(iid, &WIN32_IID_IMMNotificationClient, sizeof(GUID)) == 0) {
        *out = self;
        return WIN32_S_OK;
    }
    *out = 0;
    return WIN32_E_NOINTERFACE;
}
static u32 win32_audio_notify_add_ref(IMMNotificationClient* self) { return 1; }   // static object
static u32 win32_audio_notify_release(IMMNotificationClient* self) { return 1; }
static HRESULT win32_audio_notify_state_changed(IMMNotificationClient* self, const WCHAR* device_id, u32 new_state) { return WIN32_S_OK; }
static HRESULT win32_audio_notify_added(IMMNotificationClient* self, const WCHAR* device_id) { return WIN32_S_OK; }
static HRESULT win32_audio_notify_removed(IMMNotificationClient* self, const WCHAR* device_id) { return WIN32_S_OK; }
// Runs on a system thread and must not block or call back into the audio service.
static HRESULT win32_audio_notify_default_changed(IMMNotificationClient* self, u32 data_flow, u32 role, const WCHAR* default_device_id) {
    if (data_flow == WIN32_eRender && role == WIN32_eConsole) bmf_platform_audio_reopen();
    return WIN32_S_OK;
}
static HRESULT win32_audio_notify_property_changed(IMMNotificationClient* self, const WCHAR* device_id, PROPERTYKEY key) { return WIN32_S_OK; }

static const IMMNotificationClientVtbl WIN32_AUDIO_NOTIFY_VTBL = {
    win32_audio_notify_query_interface, win32_audio_notify_add_ref, win32_audio_notify_release,
    win32_audio_notify_state_changed, win32_audio_notify_added, win32_audio_notify_removed,
    win32_audio_notify_default_changed, win32_audio_notify_property_changed,
};
static IMMNotificationClient win32_audio_notify = { &WIN32_AUDIO_NOTIFY_VTBL };

// ---------------------------------------------------------------- formats
static b32 win32_audio_format_is_f32(const WAVEFORMATEX* format) {
    if (format->wBitsPerSample != 32) return 0;
    if (format->wFormatTag == WIN32_WAVE_FORMAT_IEEE_FLOAT) return 1;
    if (format->wFormatTag != (u16)WIN32_WAVE_FORMAT_EXTENSIBLE || format->cbSize < 22) return 0;
    const WAVEFORMATEXTENSIBLE* extensible = (const WAVEFORMATEXTENSIBLE*)format;
    return bmf_memcmp(&extensible->SubFormat, &WIN32_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, sizeof(GUID)) == 0;
}

// Writes frame_count frames of `channels` (>= 1) interleaved f32 samples from interleaved stereo:
// one channel gets (L + R) / 2, two or more get L and R in the first two (front left and right in
// every WASAPI channel mask order) and silence in the rest. O(frame_count * channels).
static void win32_audio_convert(const f32* stereo, i32 frame_count, f32* out, i32 channels) {
    if (channels == 1) {
        for (i32 i = 0; i < frame_count; i++) out[i] = (stereo[2 * i] + stereo[2 * i + 1]) * 0.5f;
        return;
    }
    for (i32 i = 0; i < frame_count; i++) {
        f32* frame = out + (i64)i * channels;
        frame[0] = stereo[2 * i];
        frame[1] = stereo[2 * i + 1];
        for (i32 c = 2; c < channels; c++) frame[c] = 0.0f;
    }
}

// Calls the render callback for `frame_count` frames in chunks of at most
// BMF_AUDIO_MAX_CALLBACK_FRAMES, writing `channels` f32 samples per frame to `out` (0: discard).
static void win32_audio_render(f32* out, i32 frame_count, i32 channels) {
    for (i32 done = 0; done < frame_count;) {
        i32 count = frame_count - done < BMF_AUDIO_MAX_CALLBACK_FRAMES ? frame_count - done : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        b32 direct = out && channels == 2;
        f32* target = direct ? out + (i64)done * 2 : win32_audio.scratch;
        i64 start = bmf_platform_time_ns();
        win32_audio.desc.render(win32_audio.desc.user, target, count);
        win32_audio_stat_max(&win32_audio.stat_render_max_ns, bmf_platform_time_ns() - start);
        if (out && !direct) win32_audio_convert(win32_audio.scratch, count, out + (i64)done * channels, channels);
        done += count;
    }
    win32_audio_stat_add(&win32_audio.stat_frames_rendered, frame_count);
}

// ---------------------------------------------------------------- device
static void win32_audio_device_close(void) {
    if (win32_audio.client) win32_audio.client->lpVtbl->Stop(win32_audio.client);
    if (win32_audio.render_client) win32_audio.render_client->lpVtbl->Release(win32_audio.render_client);
    if (win32_audio.client) win32_audio.client->lpVtbl->Release(win32_audio.client);
    if (win32_audio.device) win32_audio.device->lpVtbl->Release(win32_audio.device);
    win32_audio.render_client = 0;
    win32_audio.client = 0;
    win32_audio.device = 0;
    win32_audio.filled_once = 0;
    win32_audio.last_wake_ns = 0;
}

// Whether a buffer event shows that the device ran out of data since the previous refill (an
// audible gap). Every wake refills the whole buffer, and each engine pass takes about one period,
// so after a refill the buffer lasts floor(buffer / period) passes:
// - buffer >= 2 periods: a normal wake still finds about buffer - period frames queued; finding
//   none (padding 0) means at least one pass came up short.
// - buffer < 2 periods: padding 0 is normal at every wake (the pass took the whole buffer), so
//   only a wake later than the buffer lasts (gap > floor(buffer / period) periods + half a period
//   of scheduling tolerance) shows a gap.
// padding and the frame counts are in stream frames (48 kHz), gap_ns is the time since the
// previous wake (0 for the first wake after a start). O(1).
static b32 win32_audio_is_underrun(u32 padding, u32 buffer_frames, u32 period_frames, i64 gap_ns) {
    if (period_frames == 0) return 0;
    if (buffer_frames >= 2 * period_frames) return padding == 0;
    i64 period_ns = (i64)period_frames * 1000000000 / BMF_AUDIO_SAMPLE_RATE;
    i64 lasts_ns = (i64)(buffer_frames / period_frames) * period_ns + period_ns / 2;
    return gap_ns > lasts_ns;
}

// Refills everything the device consumed. Returns 0 on a stream error (the caller reopens).
static b32 win32_audio_fill(void) {
    i64 now = bmf_platform_time_ns();
    i64 gap_ns = win32_audio.last_wake_ns ? now - win32_audio.last_wake_ns : 0;
    win32_audio_stat_max(&win32_audio.stat_wake_max_ns, gap_ns);
    win32_audio.last_wake_ns = now;
    u32 padding = 0;
    if (win32_audio.client->lpVtbl->GetCurrentPadding(win32_audio.client, &padding) < 0) return 0;
    if (win32_audio.filled_once) {
        win32_audio_stat_add(&win32_audio.stat_wakes, 1);
        if (win32_audio_is_underrun(padding, win32_audio.buffer_frames, win32_audio.period_frames, gap_ns))
            win32_audio_stat_add(&win32_audio.stat_underruns, 1);
    }
    u32 available = win32_audio.buffer_frames - padding;
    if (available == 0) return 1;
    u8* data = 0;
    if (win32_audio.render_client->lpVtbl->GetBuffer(win32_audio.render_client, available, &data) < 0) return 0;
    win32_audio_render((f32*)data, (i32)available, win32_audio.channels);
    if (win32_audio.render_client->lpVtbl->ReleaseBuffer(win32_audio.render_client, available, 0) < 0) return 0;
    win32_audio.filled_once = 1;
    return 1;
}

// Activates a fresh IAudioClient on the open device (0 on failure).
static IAudioClient* win32_audio_activate(void) {
    IAudioClient* client = 0;
    if (win32_audio.device->lpVtbl->Activate(win32_audio.device, &WIN32_IID_IAudioClient, WIN32_CLSCTX_ALL, 0, (void**)&client) < 0) return 0;
    return client;
}

// Opens the default device, prefills and starts the stream. Returns 0 (everything released)
// when there is no usable device.
static b32 win32_audio_device_open(void) {
    if (win32_audio.enumerator->lpVtbl->GetDefaultAudioEndpoint(win32_audio.enumerator, WIN32_eRender, WIN32_eConsole, &win32_audio.device) < 0) {
        win32_audio.device = 0;
        return 0;
    }
    win32_audio.client = win32_audio_activate();
    WAVEFORMATEX* mix = 0;
    if (!win32_audio.client || win32_audio.client->lpVtbl->GetMixFormat(win32_audio.client, &mix) < 0) {
        win32_audio_device_close();
        return 0;
    }
    b32 mix_usable = win32_audio_format_is_f32(mix) && mix->nSamplesPerSec == BMF_AUDIO_SAMPLE_RATE && mix->nChannels >= 1;
    i32 device_rate = (i32)mix->nSamplesPerSec;
    i32 device_channels = mix->nChannels;
    bmf_audio_mode mode = BMF_AUDIO_MODE_CLOSED;
    i32 period_frames = 0;
    i32 channels = 2;

    if (mix_usable) {   // 1. low latency at the device's own format
        IAudioClient3* client3 = 0;
        if (win32_audio.client->lpVtbl->QueryInterface(win32_audio.client, &WIN32_IID_IAudioClient3, (void**)&client3) >= 0) {
            u32 default_period = 0, fundamental = 0, minimum = 0, maximum = 0;
            if (client3->lpVtbl->GetSharedModeEnginePeriod(client3, mix, &default_period, &fundamental, &minimum, &maximum) >= 0 &&
                fundamental > 0 && minimum > 0) {
                u32 period = minimum;
                while (period + fundamental <= maximum && period + fundamental <= BMF_AUDIO_TARGET_PERIOD_FRAMES) period += fundamental;
                if (client3->lpVtbl->InitializeSharedAudioStream(client3, WIN32_AUDCLNT_STREAMFLAGS_EVENTCALLBACK, period, mix, 0) >= 0) {
                    mode = BMF_AUDIO_MODE_LOW_LATENCY;
                    period_frames = (i32)period;
                    channels = device_channels;
                }
            }
            client3->lpVtbl->Release(client3);
        }
        if (mode == BMF_AUDIO_MODE_CLOSED) {   // a failed Initialize may leave the client unusable
            win32_audio.client->lpVtbl->Release(win32_audio.client);
            win32_audio.client = win32_audio_activate();
        }
    }
    if (mode == BMF_AUDIO_MODE_CLOSED && win32_audio.client) {   // 2. shared, event driven
        WAVEFORMATEXTENSIBLE own;
        bmf_memset(&own, 0, sizeof own);
        own.Format.wFormatTag = (u16)WIN32_WAVE_FORMAT_EXTENSIBLE;
        own.Format.nChannels = 2;
        own.Format.nSamplesPerSec = BMF_AUDIO_SAMPLE_RATE;
        own.Format.nAvgBytesPerSec = BMF_AUDIO_SAMPLE_RATE * 8;
        own.Format.nBlockAlign = 8;
        own.Format.wBitsPerSample = 32;
        own.Format.cbSize = 22;
        own.Samples.wValidBitsPerSample = 32;
        own.dwChannelMask = WIN32_SPEAKER_FRONT_LEFT | WIN32_SPEAKER_FRONT_RIGHT;
        own.SubFormat = WIN32_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        const WAVEFORMATEX* format = mix_usable ? mix : &own.Format;
        u32 flags = (u32)WIN32_AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (!mix_usable) flags |= (u32)WIN32_AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | (u32)WIN32_AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        i64 default_period = 0, minimum_period = 0;   // 100 ns units
        if (win32_audio.client->lpVtbl->GetDevicePeriod(win32_audio.client, &default_period, &minimum_period) >= 0 && default_period > 0 &&
            win32_audio.client->lpVtbl->Initialize(win32_audio.client, WIN32_AUDCLNT_SHAREMODE_SHARED, flags, 2 * default_period, 0, format, 0) >= 0) {
            mode = BMF_AUDIO_MODE_SHARED;
            period_frames = (i32)(default_period * BMF_AUDIO_SAMPLE_RATE / 10000000);
            channels = format->nChannels;
        }
    }
    CoTaskMemFree(mix);
    if (mode == BMF_AUDIO_MODE_CLOSED) {
        win32_audio_device_close();
        return 0;
    }

    win32_audio.channels = channels;
    win32_audio.period_frames = (u32)period_frames;
    if (win32_audio.client->lpVtbl->GetBufferSize(win32_audio.client, &win32_audio.buffer_frames) < 0 ||
        win32_audio.client->lpVtbl->SetEventHandle(win32_audio.client, win32_audio.stream_event) < 0 ||
        win32_audio.client->lpVtbl->GetService(win32_audio.client, &WIN32_IID_IAudioRenderClient, (void**)&win32_audio.render_client) < 0) {
        win32_audio.render_client = 0;
        win32_audio_device_close();
        return 0;
    }
    WaitForSingleObject(win32_audio.stream_event, 0);   // drop a stale signal from the previous stream
    win32_audio.filled_once = 0;
    win32_audio.last_wake_ns = 0;
    if (!win32_audio_fill() || win32_audio.client->lpVtbl->Start(win32_audio.client) < 0) {
        win32_audio_device_close();
        return 0;
    }
    win32_audio.last_wake_ns = bmf_platform_time_ns();
    bmf_atomic_store_i32(&win32_audio.stat_mode, (i32)mode);
    bmf_atomic_store_i32(&win32_audio.stat_device_rate, device_rate);
    bmf_atomic_store_i32(&win32_audio.stat_device_channels, device_channels);
    bmf_atomic_store_i32(&win32_audio.stat_period_frames, period_frames);
    bmf_atomic_store_i32(&win32_audio.stat_buffer_frames, (i32)win32_audio.buffer_frames);
    bmf_atomic_store_i64(&win32_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&win32_audio.stat_last_open_ns, bmf_platform_time_ns());
    win32_audio_stat_add(&win32_audio.stat_opens, 1);
    return 1;
}

// Null mode bookkeeping: what the stats show while no device is open.
static void win32_audio_enter_null(void) {
    win32_audio.null_start_ns = bmf_platform_time_ns();
    win32_audio.null_frames = 0;
    bmf_atomic_store_i32(&win32_audio.stat_mode, BMF_AUDIO_MODE_NULL);
    bmf_atomic_store_i32(&win32_audio.stat_device_rate, 0);
    bmf_atomic_store_i32(&win32_audio.stat_device_channels, 0);
    bmf_atomic_store_i32(&win32_audio.stat_period_frames, BMF_AUDIO_TARGET_PERIOD_FRAMES);
    bmf_atomic_store_i32(&win32_audio.stat_buffer_frames, 0);
    bmf_atomic_store_i64(&win32_audio.stat_last_open_ns, 0);
}

// ---------------------------------------------------------------- the audio thread
static void win32_audio_thread(void* user) {
    b32 com = CoInitializeEx(0, WIN32_COINIT_MULTITHREADED) >= 0;
    static const WCHAR task_name[] = u"Pro Audio";
    u32 task_index = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(task_name, &task_index);
    if (com && !win32_audio.desc.null_device) {
        if (CoCreateInstance(&WIN32_CLSID_MMDeviceEnumerator, 0, WIN32_CLSCTX_ALL, &WIN32_IID_IMMDeviceEnumerator,
                             (void**)&win32_audio.enumerator) < 0) win32_audio.enumerator = 0;
        if (win32_audio.enumerator)
            win32_audio.notifications_registered =
                win32_audio.enumerator->lpVtbl->RegisterEndpointNotificationCallback(win32_audio.enumerator, &win32_audio_notify) >= 0;
    }
    win32_audio_enter_null();
    i64 next_attempt_ns = 0;   // device open attempts (0: now)
    while (!bmf_atomic_load_i32(&win32_audio.stop_requested)) {
        if (bmf_atomic_exchange_i32(&win32_audio.reopen_requested, 0)) {
            if (win32_audio.client) {
                win32_audio_device_close();
                win32_audio_enter_null();
            }
            next_attempt_ns = 0;
        }
        i64 now = bmf_platform_time_ns();
        if (!win32_audio.client && win32_audio.enumerator && now >= next_attempt_ns) {
            if (!win32_audio_device_open()) {
                win32_audio_stat_add(&win32_audio.stat_open_failures, 1);
                next_attempt_ns = now + (i64)BMF_AUDIO_RETRY_MS * 1000000;
                win32_audio_enter_null();
            }
        }
        if (win32_audio.client) {
            HANDLE handles[2] = { win32_audio.control_event, win32_audio.stream_event };
            u32 wait = WaitForMultipleObjects(2, handles, 0, BMF_AUDIO_STALL_MS);
            if (wait == WIN32_WAIT_OBJECT_0 + 1 && win32_audio_fill()) continue;
            if (wait == WIN32_WAIT_OBJECT_0) continue;   // stop or reopen: handled at the top
            // A stream error (device invalidated, service restarted) or a stall: reopen now.
            win32_audio_device_close();
            win32_audio_enter_null();
            next_attempt_ns = 0;
        } else {
            WaitForSingleObject(win32_audio.control_event, 1000 * BMF_AUDIO_TARGET_PERIOD_FRAMES / BMF_AUDIO_SAMPLE_RATE);
            i64 due = (bmf_platform_time_ns() - win32_audio.null_start_ns) * BMF_AUDIO_SAMPLE_RATE / 1000000000 - win32_audio.null_frames;
            if (due > 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES) {   // the thread was held up: skip ahead instead of a burst
                win32_audio.null_frames += due - 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
                due = 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
            }
            if (due > 0) win32_audio_render(0, (i32)due, 2);
            win32_audio.null_frames += due > 0 ? due : 0;
        }
    }
    win32_audio_device_close();
    if (win32_audio.notifications_registered)
        win32_audio.enumerator->lpVtbl->UnregisterEndpointNotificationCallback(win32_audio.enumerator, &win32_audio_notify);
    if (win32_audio.enumerator) win32_audio.enumerator->lpVtbl->Release(win32_audio.enumerator);
    win32_audio.notifications_registered = 0;
    win32_audio.enumerator = 0;
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    if (com) CoUninitialize();
}

// ---------------------------------------------------------------- platform.h
void bmf_platform_audio_open(const bmf_audio_desc* desc) {
    BMF_ASSERT(bmf_platform_is_main_thread() && desc && desc->render);
    BMF_ASSERT(!win32_audio.thread.handle && "bmf_platform_audio_open: a stream is already open");
    if (!win32_audio.control_event) {
        win32_audio.control_event = CreateEventW(0, 0, 0, 0);
        win32_audio.stream_event = CreateEventW(0, 0, 0, 0);
        if (!win32_audio.control_event || !win32_audio.stream_event) bmf_panic("bmf_platform_audio_open: CreateEventW failed");
    }
    WaitForSingleObject(win32_audio.control_event, 0);   // clear a signal left from a previous stream
    win32_audio.desc = *desc;
    bmf_atomic_store_i32(&win32_audio.stop_requested, 0);
    bmf_atomic_store_i32(&win32_audio.reopen_requested, 0);
    bmf_atomic_store_i64(&win32_audio.stat_frames_rendered, 0);
    bmf_atomic_store_i64(&win32_audio.stat_wakes, 0);
    bmf_atomic_store_i64(&win32_audio.stat_underruns, 0);
    bmf_atomic_store_i64(&win32_audio.stat_opens, 0);
    bmf_atomic_store_i64(&win32_audio.stat_open_failures, 0);
    bmf_atomic_store_i64(&win32_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&win32_audio.stat_render_max_ns, 0);
    win32_audio.thread = bmf_platform_thread_start(win32_audio_thread, 0, 256 * 1024, "bmf audio");
}

void bmf_platform_audio_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!win32_audio.thread.handle) return;
    bmf_atomic_store_i32(&win32_audio.stop_requested, 1);
    SetEvent(win32_audio.control_event);
    bmf_platform_thread_join(&win32_audio.thread);
    bmf_atomic_store_i32(&win32_audio.stat_mode, BMF_AUDIO_MODE_CLOSED);
    bmf_atomic_store_i32(&win32_audio.stat_device_rate, 0);
    bmf_atomic_store_i32(&win32_audio.stat_device_channels, 0);
    bmf_atomic_store_i32(&win32_audio.stat_period_frames, 0);
    bmf_atomic_store_i32(&win32_audio.stat_buffer_frames, 0);
    bmf_atomic_store_i64(&win32_audio.stat_frames_rendered, 0);
    bmf_atomic_store_i64(&win32_audio.stat_wakes, 0);
    bmf_atomic_store_i64(&win32_audio.stat_underruns, 0);
    bmf_atomic_store_i64(&win32_audio.stat_opens, 0);
    bmf_atomic_store_i64(&win32_audio.stat_open_failures, 0);
    bmf_atomic_store_i64(&win32_audio.stat_last_open_ns, 0);
    bmf_atomic_store_i64(&win32_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&win32_audio.stat_render_max_ns, 0);
}

bmf_audio_stats bmf_platform_audio_stats(void) {
    bmf_audio_stats stats;
    stats.mode = (bmf_audio_mode)bmf_atomic_load_i32(&win32_audio.stat_mode);
    stats.device_rate = bmf_atomic_load_i32(&win32_audio.stat_device_rate);
    stats.device_channels = bmf_atomic_load_i32(&win32_audio.stat_device_channels);
    stats.period_frames = bmf_atomic_load_i32(&win32_audio.stat_period_frames);
    stats.buffer_frames = bmf_atomic_load_i32(&win32_audio.stat_buffer_frames);
    stats.frames_rendered = bmf_atomic_load_i64(&win32_audio.stat_frames_rendered);
    stats.wakes = bmf_atomic_load_i64(&win32_audio.stat_wakes);
    stats.underruns = bmf_atomic_load_i64(&win32_audio.stat_underruns);
    stats.opens = bmf_atomic_load_i64(&win32_audio.stat_opens);
    stats.open_failures = bmf_atomic_load_i64(&win32_audio.stat_open_failures);
    stats.last_open_ns = bmf_atomic_load_i64(&win32_audio.stat_last_open_ns);
    stats.wake_max_ns = bmf_atomic_load_i64(&win32_audio.stat_wake_max_ns);
    stats.render_max_ns = bmf_atomic_load_i64(&win32_audio.stat_render_max_ns);
    return stats;
}

void bmf_platform_audio_reopen(void) {
    if (!win32_audio.control_event) return;
    bmf_atomic_store_i32(&win32_audio.reopen_requested, 1);
    SetEvent(win32_audio.control_event);
}
