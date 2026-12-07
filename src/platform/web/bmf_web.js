// bmf_web.js: the JS side of the web platform (tasks 1B-40, 1B-41, 1B-45). It checks for WebGPU
// (D-28: without it the page says so and stops), creates the module's memory, implements the
// imports in imports.txt (one function per name, `env` module), fetches the files the module may
// read (game.pak), sizes the canvas in physical pixels, writes DOM input into the module's event
// ring and the gamepads into its pad records (no call per event), runs bmf_web_start once and
// bmf_web_frame once per animation frame, and keeps every output line in `bmf.lines`.
//
// Arguments come from the page URL: each query parameter becomes a flag, `?seed=3&headless`
// gives `--seed 3 --headless`. The run's state is in the global `bmf`:
//   bmf.state     "loading", "running", "done", "crashed" or "unsupported"
//   bmf.exitCode  the exit code once done (null before)
//   bmf.lines     output lines [{stream: "stdout" | "stderr", text}]
//   bmf.onExit    optional callback(exitCode, lines), set before load (test pages report with it)
//   bmf.textInput(on)  shows (true) or hides the hidden text field that brings up a phone keyboard
//
// Served by tools/serve the page connects to ws://<host>/ws before start and becomes the bridge:
// every output line also goes to the server (which prints it), request bytes from the server's
// stdin go into the module between frames, the end of that input ends the run, and the server can
// ask for a reload after a rebuild. Message kinds (first character): to the server 'h' hello,
// 'o' stdout, 'e' stderr, 'x' exit code; from it 'i' input, 'e' end, 'r' reload.
// Request lines starting with "web " are not for the game: the page runs them as DOM input, so an
// agent can test the browser path (tools/serve/README.md lists them).
//
// WebGPU (task 1B-42): the device is acquired before the module starts. The bmf_wgpu_* imports
// create objects in arrays indexed by the C frontend's pool slots; bmf_wgpu_submit runs a frame's
// command stream (gpu_webgpu.c: passes, draws, readback copies) as one command encoder. Bind group
// layouts come from each shader's WGSL @binding declarations, so one bind set works with every
// pipeline of its shader (gpu.h). Readbacks map asynchronously: bmf_wgpu_read_end answers 0 until
// the map is back.
//
// Audio (task 1B-43): an AudioContext at 48 kHz with one AudioWorklet node (its processor is an
// inline Blob module) that plays the stereo chunks web_audio.c posts (bmf_js_audio_push, a
// transferable Float32Array each) and reports frames played and underruns. Browsers start the
// context suspended until a user gesture: the first pointer or key press resumes it. Headless
// runs make no context (the stream stays in null mode).
"use strict";

(function () {
    const bmf = globalThis.bmf || (globalThis.bmf = {});
    bmf.state = "loading";
    bmf.exitCode = null;
    bmf.lines = [];

    // bmf_event_type and bmf_mouse_button numbers (pinned by BMF_STATIC_ASSERT in web_platform.c).
    const EVENT = {
        KEY_DOWN: 1, KEY_UP: 2, TEXT: 3, MOUSE_MOVE: 4, MOUSE_DELTA: 5, MOUSE_BUTTON_DOWN: 6, MOUSE_BUTTON_UP: 7,
        MOUSE_WHEEL: 8, POINTER_DOWN: 9, POINTER_MOVE: 10, POINTER_UP: 11, FOCUS_GAINED: 14, FOCUS_LOST: 15,
        SUSPENDED: 17, RESUMED: 18, MOUSE_LEAVE: 20, MOUSE_CAPTURED: 21, MOUSE_RELEASED: 22,
    };
    const DOM_TO_BMF_BUTTON = [0, 2, 1, 3, 4];   // DOM: left, middle, right, back, forward
    const POINTER_MAX = 10, GAMEPAD_MAX = 4;

    // KeyboardEvent.code -> the protocol's key name (src/platform/platform_common.c); numbers are
    // resolved through the module (bmf_web_key) at start, so this table holds names only.
    const KEY_NAMES = { Escape: "escape", Enter: "enter", Tab: "tab", Backspace: "backspace", Space: "space",
        Minus: "minus", Equal: "equal", BracketLeft: "left_bracket", BracketRight: "right_bracket", Backslash: "backslash",
        Semicolon: "semicolon", Quote: "apostrophe", Backquote: "grave", Comma: "comma", Period: "period", Slash: "slash",
        IntlBackslash: "intl_backslash", CapsLock: "caps_lock", ScrollLock: "scroll_lock", NumLock: "num_lock",
        PrintScreen: "print_screen", Pause: "pause", Insert: "insert", Delete: "delete", Home: "home", End: "end",
        PageUp: "page_up", PageDown: "page_down", ArrowLeft: "left", ArrowRight: "right", ArrowUp: "up", ArrowDown: "down",
        NumpadDecimal: "kp_decimal", NumpadDivide: "kp_divide", NumpadMultiply: "kp_multiply", NumpadSubtract: "kp_subtract",
        NumpadAdd: "kp_add", NumpadEnter: "kp_enter", ShiftLeft: "left_shift", ShiftRight: "right_shift",
        ControlLeft: "left_ctrl", ControlRight: "right_ctrl", AltLeft: "left_alt", AltRight: "right_alt",
        MetaLeft: "left_super", MetaRight: "right_super", ContextMenu: "menu" };
    for (let c = 65; c <= 90; c++) KEY_NAMES["Key" + String.fromCharCode(c)] = String.fromCharCode(c + 32);
    for (let d = 0; d <= 9; d++) { KEY_NAMES["Digit" + d] = String(d); KEY_NAMES["Numpad" + d] = "kp_" + d; }
    for (let f = 1; f <= 24; f++) KEY_NAMES["F" + f] = "f" + f;

    class BmfExit extends Error {
        constructor(code) { super("bmf exit " + code); this.code = code; }
    }

    let socket = null;   // the dev server's bridge, when there is one

    function output(stream, line) {
        bmf.lines.push({ stream: stream === 0 ? "stdout" : "stderr", text: line });
        (stream === 0 ? console.log : console.error)(line);
        if (socket) socket.send((stream === 0 ? "o" : "e") + line + "\n");
    }

    function finish(code, state) {
        if (bmf.state === "done" || bmf.state === "crashed" || bmf.state === "unsupported") return;
        bmf.state = state;
        bmf.exitCode = code;
        if (socket) socket.send("x" + code);
        if (typeof bmf.onExit === "function") bmf.onExit(code, bmf.lines);
    }

    // Connects to the dev server's /ws; resolves to null when there is none (a plain host).
    function connect() {
        return new Promise(resolve => {
            if (!/^https?:$/.test(location.protocol)) { resolve(null); return; }
            let ws;
            try { ws = new WebSocket((location.protocol === "https:" ? "wss://" : "ws://") + location.host + "/ws"); }
            catch (e) { resolve(null); return; }
            const timer = setTimeout(() => { ws.close(); resolve(null); }, 2000);
            ws.onopen = () => { clearTimeout(timer); ws.send("h"); resolve(ws); };
            ws.onerror = () => { clearTimeout(timer); resolve(null); };
        });
    }

    // The AudioWorklet processor: a queue of interleaved stereo chunks played into its two outputs;
    // an underrun is a render quantum it could not fill after the first chunk arrived.
    const AUDIO_PROCESSOR = `
class BmfOutput extends AudioWorkletProcessor {
    constructor() {
        super();
        this.queue = []; this.offset = 0; this.played = 0; this.underruns = 0; this.started = false; this.quanta = 0;
        this.port.onmessage = e => { this.queue.push(e.data); this.started = true; };
    }
    process(inputs, outputs) {
        const left = outputs[0][0], right = outputs[0][1] || outputs[0][0], n = left.length;
        let i = 0;
        while (i < n && this.queue.length) {
            const chunk = this.queue[0];
            const take = Math.min(chunk.length / 2 - this.offset, n - i);
            for (let k = 0; k < take; k++) { left[i + k] = chunk[(this.offset + k) * 2]; right[i + k] = chunk[(this.offset + k) * 2 + 1]; }
            i += take; this.offset += take;
            if (this.offset * 2 >= chunk.length) { this.queue.shift(); this.offset = 0; }
        }
        if (i < n) { left.fill(0, i); right.fill(0, i); if (this.started) this.underruns++; }
        this.played += i;
        if (++this.quanta % 4 === 0 || i < n) this.port.postMessage([this.played, this.underruns]);
        return true;
    }
}
registerProcessor("bmf-output", BmfOutput);`;

    async function openAudio() {
        const Context = globalThis.AudioContext || globalThis.webkitAudioContext;
        if (!Context || typeof AudioWorkletNode === "undefined") return null;
        try {
            const context = new Context({ sampleRate: 48000, latencyHint: "interactive" });
            const url = URL.createObjectURL(new Blob([AUDIO_PROCESSOR], { type: "text/javascript" }));
            await context.audioWorklet.addModule(url);
            URL.revokeObjectURL(url);
            const node = new AudioWorkletNode(context, "bmf-output", { numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2] });
            node.connect(context.destination);
            const audio = { context, node, sent: 0, played: 0, underruns: 0 };
            node.port.onmessage = e => { audio.played = e.data[0]; audio.underruns = e.data[1]; };
            const resume = () => { if (context.state !== "running") context.resume(); };
            for (const type of ["pointerdown", "keydown", "touchend"]) globalThis.addEventListener(type, resume, true);
            return audio;
        } catch (e) {
            console.error("bmf_web.js: no audio (" + e + ")");
            return null;
        }
    }

    function argsFromUrl() {
        const args = ["game"];
        for (const [key, value] of new URLSearchParams(location.search)) {
            args.push("--" + key);
            if (value !== "") args.push(value);
        }
        return args;
    }

    function unsupported(reason) {
        document.body.innerHTML = "";
        const box = document.createElement("div");
        box.style.cssText = "color:#e8e8e8;font:16px system-ui,sans-serif;max-width:32em;margin:15vh auto;padding:0 1em;line-height:1.5";
        box.innerHTML = "<h1 style='font-size:1.4em'>This game needs WebGPU</h1><p>Your browser does not provide WebGPU (" + reason +
                        "). Use a current version of Chrome, Edge or Safari, or a browser with WebGPU turned on.</p>";
        document.body.appendChild(box);
        output(0, JSON.stringify({ event: "error", error: "webgpu_unsupported", detail: reason }));
        finish(1, "unsupported");
    }

    // Anything that escapes the frame loop ends the run with a crash line instead of stopping silently.
    function crashed(detail) {
        if (bmf.state !== "running" && bmf.state !== "loading") return;
        output(1, JSON.stringify({ event: "crash", reason: "javascript", detail: String(detail) }));
        finish(1, "crashed");
    }
    globalThis.addEventListener("error", e => crashed(e.message || e.error));
    globalThis.addEventListener("unhandledrejection", e => crashed(e.reason && (e.reason.stack || e.reason.message) || e.reason));

    async function start(config) {
        const encoder = new TextEncoder();
        const decoder = new TextDecoder("utf-8");
        socket = await connect();
        // The handler goes in before any other await: messages that arrive without one are lost.
        let input = new Uint8Array(0);   // request bytes from the server not taken by the module yet
        let inputEnded = false;
        if (socket) {
            socket.onmessage = event => {
                const data = String(event.data);
                const kind = data[0];
                if (kind === "i") {
                    const bytes = encoder.encode(data.slice(1));
                    const joined = new Uint8Array(input.length + bytes.length);
                    joined.set(input);
                    joined.set(bytes, input.length);
                    input = joined;
                } else if (kind === "e") {
                    inputEnded = true;
                } else if (kind === "r") {
                    location.reload();
                }
            };
        }
        if (!navigator.gpu) { unsupported("navigator.gpu is missing"); return; }
        const adapter = await navigator.gpu.requestAdapter();
        if (!adapter) { unsupported("no WebGPU adapter"); return; }
        // timestamp-query (task 2-40) is requested when the adapter has it: GPU pass times for `profile`.
        const device = await adapter.requestDevice({ requiredFeatures: adapter.features.has("timestamp-query") ? ["timestamp-query"] : [] });
        device.lost.then(info => {
            if (bmf.state !== "running") return;
            output(1, JSON.stringify({ event: "error", error: "gpu_device_lost", detail: String(info.message || info.reason) }));
            finish(1, "crashed");
        });
        device.addEventListener("uncapturederror", e => output(1, JSON.stringify({ event: "error", error: "webgpu_validation", detail: String(e.error.message) })));

        const memory = new WebAssembly.Memory({ initial: config.initialPages, maximum: config.maximumPages });
        const pending = ["", ""];
        const files = new Map();   // name ("./game.pak") -> Uint8Array
        const canvas = document.getElementById(config.canvasId || "bmf-canvas");

        // Fetched before start: the module reads files synchronously. The pak, and the file of
        // `--replay F` (relative to the page: the dev server's determinism gate copies replays there).
        try {
            const response = await fetch(config.pak || "game.pak");
            if (response.ok) files.set("./game.pak", new Uint8Array(await response.arrayBuffer()));
        } catch (e) { /* no pak: a game without assets */ }
        const args = argsFromUrl();
        const replay = args.indexOf("--replay");
        if (replay >= 0 && replay + 1 < args.length) {
            try {
                const response = await fetch(args[replay + 1]);
                if (response.ok) files.set(args[replay + 1], new Uint8Array(await response.arrayBuffer()));
            } catch (e) { /* missing: the game reports it */ }
        }

        // ---- canvas size in physical pixels (ResizeObserver; device pixels where the browser reports them)
        const size = { width: 1, height: 1, scale: globalThis.devicePixelRatio || 1 };
        function resize(width, height) {
            size.scale = globalThis.devicePixelRatio || 1;
            size.width = Math.max(1, Math.round(width));
            size.height = Math.max(1, Math.round(height));
            if (canvas && (canvas.width !== size.width || canvas.height !== size.height)) { canvas.width = size.width; canvas.height = size.height; }
        }
        if (canvas) {
            const rect = canvas.getBoundingClientRect();
            resize(rect.width * size.scale, rect.height * size.scale);
            new ResizeObserver(entries => {
                const entry = entries[entries.length - 1];
                const device = entry.devicePixelContentBoxSize && entry.devicePixelContentBoxSize[0];
                if (device) resize(device.inlineSize, device.blockSize);
                else resize(entry.contentRect.width * (globalThis.devicePixelRatio || 1), entry.contentRect.height * (globalThis.devicePixelRatio || 1));
            }).observe(canvas);
        }

        const bytes = (ptr, len) => new Uint8Array(memory.buffer, ptr, len);
        const text = (ptr, len) => decoder.decode(bytes(ptr, len).slice());

        // ---- WebGPU objects by frontend slot (gpu_webgpu.c)
        const FORMATS = [null, "rgba8unorm", "rgba8unorm-srgb", "bgra8unorm", "r8unorm", "depth24plus-stencil8"];   // bmf_gpu_format
        const VERTEX_FORMATS = [null, "float32", "float32x2", "float32x3", "float32x4", "uint32", "unorm8x4"];     // bmf_gpu_vertex_format
        const TOPOLOGIES = ["triangle-list", "triangle-strip", "line-list"];
        const CULLS = ["none", "back", "front"];
        const BLEND_PREMULTIPLIED = { color: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" },
                                      alpha: { srcFactor: "one", dstFactor: "one-minus-src-alpha", operation: "add" } };
        const BLEND_ADDITIVE = { color: { srcFactor: "one", dstFactor: "one", operation: "add" }, alpha: { srcFactor: "one", dstFactor: "one", operation: "add" } };
        const gpu = { context: null, shaders: [], buffers: [], textures: [], samplers: [], pipelines: [], bindsets: [], read: null, timing: null };
        const pending_file = new Map();   // path -> parts of a file written in parts
        function wgslLayout(code) {
            const entries = [];
            const visibility = GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT;
            for (const m of code.matchAll(/@binding\((\d+)\)\s*var(<uniform>)?\s+\w+\s*:\s*(\w+)/g)) {
                const binding = Number(m[1]);
                if (m[2]) entries.push({ binding, visibility, buffer: { type: "uniform" } });
                else if (m[3].startsWith("texture")) entries.push({ binding, visibility, texture: { sampleType: "float", viewDimension: "2d" } });
                else if (m[3] === "sampler") entries.push({ binding, visibility, sampler: { type: "filtering" } });
            }
            return device.createBindGroupLayout({ entries });
        }
        const wgpu = {
            bmf_wgpu_init(withSurface) {
                const preferred = navigator.gpu.getPreferredCanvasFormat();
                if (withSurface && canvas) {
                    gpu.context = canvas.getContext("webgpu");
                    gpu.context.configure({ device, format: preferred, alphaMode: "premultiplied" });
                }
                return preferred === "rgba8unorm" ? 1 : 3;   // BMF_GPU_FORMAT_RGBA8_UNORM or _BGRA8_UNORM
            },
            bmf_wgpu_shader(id, ptr, len) {
                const code = text(ptr, len);
                const layout = wgslLayout(code);
                gpu.shaders[id] = { module: device.createShaderModule({ code }), layout,
                                    pipelineLayout: device.createPipelineLayout({ bindGroupLayouts: [layout] }) };
            },
            bmf_wgpu_buffer_create(slot, usage, size, data) {
                const flags = (usage & 2 ? GPUBufferUsage.UNIFORM : 0) | (usage & 1 ? GPUBufferUsage.VERTEX : 0) | GPUBufferUsage.COPY_DST;
                const buffer = device.createBuffer({ size, usage: flags });
                if (data) device.queue.writeBuffer(buffer, 0, memory.buffer, data, size);
                gpu.buffers[slot] = buffer;
            },
            bmf_wgpu_buffer_write(slot, offset, data, size) { device.queue.writeBuffer(gpu.buffers[slot], offset, memory.buffer, data, size); },
            bmf_wgpu_texture_create(slot, format, usage, width, height, data) {
                const flags = (usage & 1 ? GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST : 0) |
                              (usage & 2 ? GPUTextureUsage.RENDER_ATTACHMENT : 0) | (usage & 4 ? GPUTextureUsage.COPY_SRC : 0);
                const texture = device.createTexture({ size: { width, height }, format: FORMATS[format], usage: flags });
                if (data) device.queue.writeTexture({ texture }, memory.buffer, { offset: data, bytesPerRow: width * (format === 4 ? 1 : 4), rowsPerImage: height },
                                                    { width, height });
                gpu.textures[slot] = { texture, view: texture.createView(), format };
            },
            bmf_wgpu_sampler_create(slot, filter, address) {
                const f = filter ? "linear" : "nearest", a = address ? "repeat" : "clamp-to-edge";
                gpu.samplers[slot] = device.createSampler({ magFilter: f, minFilter: f, addressModeU: a, addressModeV: a });
            },
            bmf_wgpu_pipeline_create(slot, ptr, count) {
                const w = new Int32Array(memory.buffer, ptr, count);
                let n = 0;
                const shader = gpu.shaders[w[n++]];
                const bufferCount = w[n++];
                const buffers = [];
                for (let b = 0; b < 2; b++) {
                    const stride = w[n++], step = w[n++], attributeCount = w[n++];
                    const attributes = [];
                    for (let a = 0; a < 8; a++) {
                        const format = w[n++], offset = w[n++], location = w[n++];
                        if (a < attributeCount) attributes.push({ format: VERTEX_FORMATS[format], offset, shaderLocation: location });
                    }
                    if (b < bufferCount) buffers.push({ arrayStride: stride, stepMode: step ? "instance" : "vertex", attributes });
                }
                const topology = w[n++], blend = w[n++], cull = w[n++], colorFormat = w[n++], depthFormat = w[n++], depthTest = w[n++], depthWrite = w[n++];
                const desc = {
                    layout: shader.pipelineLayout,
                    vertex: { module: shader.module, entryPoint: "vs_main", buffers },
                    fragment: { module: shader.module, entryPoint: "ps_main",
                                targets: [{ format: FORMATS[colorFormat], blend: blend === 1 ? BLEND_PREMULTIPLIED : blend === 2 ? BLEND_ADDITIVE : undefined }] },
                    primitive: { topology: TOPOLOGIES[topology], cullMode: CULLS[cull], frontFace: "ccw" },
                };
                if (depthFormat) desc.depthStencil = { format: FORMATS[depthFormat], depthWriteEnabled: !!depthWrite, depthCompare: depthTest ? "less-equal" : "always" };
                gpu.pipelines[slot] = device.createRenderPipeline(desc);
            },
            bmf_wgpu_bindset_create(slot, ptr, count) {
                const w = new Int32Array(memory.buffer, ptr, count);
                const shader = gpu.shaders[w[0]];
                const entries = [];
                for (let i = 0; i < 4; i++) {
                    const b = w[1 + i * 3];
                    if (b >= 0) entries.push({ binding: i, resource: { buffer: gpu.buffers[b], offset: w[2 + i * 3], size: w[3 + i * 3] } });
                }
                for (let i = 0; i < 8; i++) if (w[13 + i] >= 0) entries.push({ binding: 8 + i, resource: gpu.textures[w[13 + i]].view });
                for (let i = 0; i < 4; i++) if (w[21 + i] >= 0) entries.push({ binding: 16 + i, resource: gpu.samplers[w[21 + i]] });
                gpu.bindsets[slot] = device.createBindGroup({ layout: shader.layout, entries });
            },
            // GPU pass times (task 2-40): one query set of frames x passes x 2 timestamps; ring slot s
            // resolves its stamps to offset s * 256 of the resolve buffer (resolveQuerySet needs
            // 256-byte offsets) and copies them to its own map buffer, mapped after the submit.
            // Returns bit 0: timestamp-query is on; bit 1: a fallback (software) adapter. Writes
            // the adapter's name (vendor/architecture/description) as a NUL-terminated string.
            bmf_wgpu_timing_init(frames, passes, adapterPtr, capacity) {
                const info = adapter.info || {};
                const name = encoder.encode([info.vendor, info.architecture, info.description].filter(Boolean).join("/")).subarray(0, Math.max(0, capacity - 1));
                bytes(adapterPtr, capacity).fill(0);
                bytes(adapterPtr, name.length).set(name);
                const flags = info.isFallbackAdapter || adapter.isFallbackAdapter ? 2 : 0;
                if (!device.features.has("timestamp-query")) return flags;
                gpu.timing = {
                    passes,
                    set: device.createQuerySet({ type: "timestamp", count: frames * passes * 2 }),
                    resolve: device.createBuffer({ size: frames * 256, usage: GPUBufferUsage.QUERY_RESOLVE | GPUBufferUsage.COPY_SRC }),
                    slots: Array.from({ length: frames }, () => ({ buffer: null, state: "free" })),
                };
                return flags | 1;
            },
            // 1 with `count` u64 stamps (ns) at `out` as u32 pairs, 0 while the map is not back, -1 when it failed.
            bmf_wgpu_timing_read(slot, count, out) {
                const entry = gpu.timing ? gpu.timing.slots[slot] : null;
                if (!entry || entry.state === "failed" || entry.state === "free") return -1;
                if (entry.state !== "ready") return 0;
                new Uint32Array(memory.buffer, out, count * 2).set(new Uint32Array(entry.buffer.getMappedRange(0, count * 8)));
                entry.buffer.unmap();
                entry.state = "free";
                return 1;
            },
            bmf_wgpu_destroy(kind, slot) {
                if (kind < 0) {
                    for (const b of gpu.buffers) if (b) b.destroy();
                    for (const t of gpu.textures) if (t) t.texture.destroy();
                    if (gpu.timing) {
                        gpu.timing.set.destroy();
                        gpu.timing.resolve.destroy();
                        for (const entry of gpu.timing.slots) if (entry.buffer) entry.buffer.destroy();
                        gpu.timing = null;
                    }
                    gpu.buffers = []; gpu.textures = []; gpu.samplers = []; gpu.pipelines = []; gpu.bindsets = [];
                    return;
                }
                const lists = [gpu.buffers, gpu.textures, gpu.samplers, gpu.pipelines, gpu.bindsets];
                const object = lists[kind][slot];
                if (kind === 0 && object) object.destroy();
                if (kind === 1 && object) object.texture.destroy();
                lists[kind][slot] = undefined;
            },
            bmf_wgpu_submit(ptr, count) {
                const w = new Uint32Array(memory.buffer, ptr, count);
                const f = new Float32Array(memory.buffer, ptr, count);
                const encoder = device.createCommandEncoder();
                let pass = null, surfaceView = null, lastPipeline = -1, lastBindset = -2, read = null;
                const timed = [];   // timing slots resolved in this submit: mapped after it
                for (let n = 0; n < count;) {
                    const op = w[n];
                    if (op === 1) {   // pass
                        const color = w[n + 1] | 0, depth = w[n + 2] | 0, toSurface = w[n + 10];
                        let view;
                        if (toSurface) { if (!surfaceView) surfaceView = gpu.context.getCurrentTexture().createView(); view = surfaceView; }
                        else view = gpu.textures[color].view;
                        const desc = { colorAttachments: [{ view, loadOp: w[n + 3] ? "load" : "clear", storeOp: "store",
                                                            clearValue: { r: f[n + 5], g: f[n + 6], b: f[n + 7], a: f[n + 8] } }] };
                        if (depth >= 0) desc.depthStencilAttachment = { view: gpu.textures[depth].view, depthLoadOp: w[n + 4] ? "load" : "clear",
                                                                       depthStoreOp: "store", depthClearValue: f[n + 9], stencilLoadOp: "clear", stencilStoreOp: "store" };
                        const query = w[n + 11] | 0;   // the pass's begin stamp (end = query + 1), -1 = untimed
                        if (query >= 0 && gpu.timing) desc.timestampWrites = { querySet: gpu.timing.set, beginningOfPassWriteIndex: query, endOfPassWriteIndex: query + 1 };
                        pass = encoder.beginRenderPass(desc);
                        lastPipeline = -1; lastBindset = -2;
                        n += 12;
                    } else if (op === 2) {   // draw
                        const pipeline = w[n + 1] | 0, bindset = w[n + 2] | 0;
                        if (pipeline !== lastPipeline) { pass.setPipeline(gpu.pipelines[pipeline]); lastPipeline = pipeline; }
                        if (bindset !== lastBindset && bindset >= 0) { pass.setBindGroup(0, gpu.bindsets[bindset]); lastBindset = bindset; }
                        if ((w[n + 3] | 0) >= 0) pass.setVertexBuffer(0, gpu.buffers[w[n + 3]], w[n + 4]);
                        if ((w[n + 5] | 0) >= 0) pass.setVertexBuffer(1, gpu.buffers[w[n + 5]], w[n + 6]);
                        pass.draw(w[n + 7], w[n + 8], w[n + 9], w[n + 10]);
                        n += 11;
                    } else if (op === 3) {   // pass end
                        pass.end();
                        pass = null;
                        n += 1;
                    } else if (op === 4) {   // readback copy
                        const slot = w[n + 1], width = w[n + 2], height = w[n + 3], format = w[n + 4];
                        const bytesPerRow = Math.ceil(width * 4 / 256) * 256;
                        const buffer = device.createBuffer({ size: bytesPerRow * height, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST });
                        encoder.copyTextureToBuffer({ texture: gpu.textures[slot].texture }, { buffer, bytesPerRow, rowsPerImage: height }, { width, height });
                        read = { buffer, width, height, bytesPerRow, bgra: format === 3, state: "pending" };
                        n += 5;
                    } else if (op === 6) {   // scissor (off arrives as the whole target)
                        pass.setScissorRect(w[n + 1], w[n + 2], w[n + 3], w[n + 4]);
                        n += 5;
                    } else if (op === 7) {   // timing: resolve a ring slot's stamps, copy them to its map buffer
                        const slot = w[n + 1], count = w[n + 2], timing = gpu.timing, entry = timing.slots[slot];
                        encoder.resolveQuerySet(timing.set, slot * timing.passes * 2, count, timing.resolve, slot * 256);
                        // The C side reuses a slot whose result never came back: a busy buffer is replaced.
                        if (entry.state === "ready") entry.buffer.unmap();
                        else if (entry.state !== "free") { if (entry.buffer) entry.buffer.destroy(); entry.buffer = null; }
                        if (!entry.buffer) entry.buffer = device.createBuffer({ size: timing.passes * 16, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST });
                        encoder.copyBufferToBuffer(timing.resolve, slot * 256, entry.buffer, 0, count * 8);
                        entry.state = "pending";
                        timed.push(entry);
                        n += 3;
                    } else {   // 5: present (the browser shows the canvas texture after this task)
                        n += 1;
                    }
                }
                device.queue.submit([encoder.finish()]);
                for (const entry of timed) {
                    const buffer = entry.buffer;
                    buffer.mapAsync(GPUMapMode.READ).then(() => { if (entry.buffer === buffer) entry.state = "ready"; },
                                                          () => { if (entry.buffer === buffer) entry.state = "failed"; });
                }
                if (read) {
                    gpu.read = read;
                    read.buffer.mapAsync(GPUMapMode.READ).then(() => { read.state = "ready"; }, () => { read.state = "failed"; });
                }
            },
            bmf_wgpu_read_end(out, capacity) {
                const read = gpu.read;
                if (!read || read.state === "failed") return -1;
                if (read.state !== "ready") return 0;
                const src = new Uint8Array(read.buffer.getMappedRange());
                const dst = bytes(out, Math.min(capacity, read.width * read.height * 4));
                const rowBytes = read.width * 4;
                for (let y = 0; y < read.height; y++) dst.set(src.subarray(y * read.bytesPerRow, y * read.bytesPerRow + rowBytes), y * rowBytes);
                if (read.bgra) for (let i = 0; i < dst.length; i += 4) { const t = dst[i]; dst[i] = dst[i + 2]; dst[i + 2] = t; }
                read.buffer.unmap();
                read.buffer.destroy();
                gpu.read = null;
                return 1;
            },
        };

        const env = {
            memory,
            bmf_js_write(stream, ptr, len) {
                pending[stream] += text(ptr, len);
                const parts = pending[stream].split("\n");
                pending[stream] = parts.pop();
                for (const line of parts) output(stream, line);
            },
            bmf_js_exit(code) { throw new BmfExit(code); },
            bmf_js_time_ms() { return performance.now(); },
            bmf_js_utc_ms() { return Date.now(); },
            bmf_js_args(ptr, capacity) {
                const encoded = encoder.encode(argsFromUrl().join("\0"));
                if (encoded.length <= capacity) bytes(ptr, encoded.length).set(encoded);
                return encoded.length;
            },
            bmf_js_file_size(ptr, len) {
                const file = files.get(text(ptr, len));
                return file ? file.length : -1;
            },
            bmf_js_file_read(ptr, len, out, capacity) {
                const file = files.get(text(ptr, len));
                if (!file) return -1;
                const n = Math.min(file.length, capacity);
                bytes(out, n).set(file.subarray(0, n));
                return n;
            },
            bmf_js_fullscreen() { fullscreenWanted = true; tryFullscreen(); },
            bmf_js_mouse_capture(on) { captureRequest(on !== 0); },
            bmf_js_mouse_cursor(show) { cursorHidden = show === 0; applyCursor(); },
            bmf_js_vibrate(ms) { try { if (navigator.vibrate) navigator.vibrate(ms); } catch (e) { /* not allowed: ignored */ } },
            // The save store (task 1B-51): localStorage "bmf-save:<game>", base64 of the bytes.
            bmf_js_store_read(key_ptr, key_len, out, capacity) {
                let encoded = null;
                try { encoded = localStorage.getItem("bmf-save:" + text(key_ptr, key_len)); } catch (e) { return 0; }
                if (!encoded) return 0;
                const raw = atob(encoded);
                if (raw.length > capacity) return -1;
                const target = bytes(out, raw.length);
                for (let i = 0; i < raw.length; i++) target[i] = raw.charCodeAt(i);
                return raw.length;
            },
            bmf_js_store_write(key_ptr, key_len, data, size) {
                const source = bytes(data, size);
                let raw = "";
                for (let i = 0; i < size; i += 8192) raw += String.fromCharCode.apply(null, source.subarray(i, Math.min(size, i + 8192)));
                try { localStorage.setItem("bmf-save:" + text(key_ptr, key_len), btoa(raw)); return 1; } catch (e) { return 0; }
            },
            bmf_js_file_write(path_ptr, path_len, data, size, flags) {
                if (!socket) return -1;
                const path = text(path_ptr, path_len);
                const parts = flags & 1 ? [] : (pending_file.get(path) || []);
                parts.push(bytes(data, size).slice());
                if (!(flags & 2)) { pending_file.set(path, parts); return 0; }
                pending_file.delete(path);
                const name = encoder.encode(path);
                let total = 5 + name.length;
                for (const part of parts) total += part.length;
                const message = new Uint8Array(total);
                message[0] = 102;   // 'f'
                new DataView(message.buffer).setUint32(1, name.length, true);
                message.set(name, 5);
                let at = 5 + name.length;
                for (const part of parts) { message.set(part, at); at += part.length; }
                socket.send(message);
                return 0;
            },
            bmf_js_canvas_size(width_ptr, height_ptr, dpi_ptr) {
                const view = new DataView(memory.buffer);
                view.setInt32(width_ptr, size.width, true);
                view.setInt32(height_ptr, size.height, true);
                view.setFloat32(dpi_ptr, size.scale, true);
            },
        };

        // ---- audio (web_audio.c): the main thread renders ahead, the worklet plays
        const audio = argsFromUrl().includes("--headless") ? null : await openAudio();
        env.bmf_js_audio_status = out => {
            const view = new Int32Array(memory.buffer, out, 4);
            const running = audio && audio.context.state === "running";
            view[0] = running ? 1 : 0;
            view[1] = running ? Math.max(0, audio.sent - audio.played) : 0;
            view[2] = audio ? audio.underruns : 0;
            view[3] = audio ? audio.context.sampleRate : 0;
        };
        env.bmf_js_audio_push = (ptr, frames) => {
            if (!audio) return;
            const chunk = new Float32Array(memory.buffer, ptr, frames * 2).slice();
            audio.node.port.postMessage(chunk, [chunk.buffer]);
            audio.sent += frames;
        };
        bmf.audio = audio;
        Object.assign(env, wgpu);
        const { instance } = await WebAssembly.instantiateStreaming(fetch(config.wasm || "game.wasm"), { env });
        const exports = instance.exports;

        // ---- key table: names resolved to bmf_key numbers by the module
        const keyByCode = new Map();
        for (const code in KEY_NAMES) {
            const name = encoder.encode(KEY_NAMES[code]);
            bytes(exports.bmf_web_input_buffer(), name.length).set(name);
            const key = exports.bmf_web_key(exports.bmf_web_input_buffer(), name.length);
            if (key > 0) keyByCode.set(code, key);
            else console.error("bmf_web.js: no bmf key named " + KEY_NAMES[code]);
        }

        // ---- the event ring (web_platform.c: {i32 count, dropped; 32-byte records})
        const ring = exports.bmf_web_events();
        const ringCapacity = exports.bmf_web_event_capacity();
        function push(type, a, b, x, y, z) {
            const view = new DataView(memory.buffer);
            const count = view.getInt32(ring, true);
            if (count >= ringCapacity) { view.setInt32(ring + 4, view.getInt32(ring + 4, true) + 1, true); return; }
            const at = ring + 8 + count * 32;
            view.setInt32(at, type, true);
            view.setInt32(at + 4, a | 0, true);
            view.setInt32(at + 8, b | 0, true);
            view.setFloat32(at + 16, x || 0, true);
            view.setFloat32(at + 20, y || 0, true);
            view.setFloat32(at + 24, z || 0, true);
            view.setInt32(ring, count + 1, true);
        }

        // ---- fullscreen (bmf_request_fullscreen, task 1B-44): browsers need a recent user gesture,
        // so a refused request is tried again at the next pointer or key event.
        let fullscreenWanted = false;
        function tryFullscreen() {
            if (!fullscreenWanted) return;
            if (document.fullscreenElement || document.webkitFullscreenElement) { fullscreenWanted = false; return; }
            const root = document.documentElement;
            const request = root.requestFullscreen ? root.requestFullscreen({ navigationUI: "hide" })
                          : root.webkitRequestFullscreen ? root.webkitRequestFullscreen() : null;
            if (request && request.then) request.then(() => { fullscreenWanted = false; }, () => { /* no gesture yet: retried */ });
            else if (!request) fullscreenWanted = false;   // not supported (iPhone Safari): give up
        }
        globalThis.addEventListener("pointerup", tryFullscreen);
        globalThis.addEventListener("keyup", tryFullscreen);

        // ---- mouse capture (bmf_mouse_capture, task B-21a): Pointer Lock on the canvas. Browsers
        // grant it only shortly after a user gesture, so a request is tried at once (the click that
        // asked for it usually still counts) and again at the next pointer or key event until the
        // lock comes or the game withdraws it. Raw (unaccelerated) motion where the browser offers
        // it. The lock's start and end reach the game as MOUSE_CAPTURED / MOUSE_RELEASED; Escape and
        // focus loss end it (the browser's rule).
        let captureWanted = false, captureHeld = false, cursorHidden = false;
        function applyCursor() { if (canvas) canvas.style.cursor = cursorHidden ? "none" : ""; }
        function tryCapture() {
            if (!captureWanted || captureHeld || !canvas || !canvas.requestPointerLock) return;
            let request;
            try { request = canvas.requestPointerLock({ unadjustedMovement: true }); } catch (e) { request = null; }
            if (request && request.catch) {
                request.catch(error => {
                    // Raw motion not supported here: the plain lock; any other refusal waits for a gesture.
                    if (error && error.name === "NotSupportedError" && captureWanted && !captureHeld) {
                        try { const plain = canvas.requestPointerLock(); if (plain && plain.catch) plain.catch(() => {}); } catch (e) { /* retried */ }
                    }
                });
            }
        }
        function captureRequest(on) {
            captureWanted = on;
            if (on) tryCapture();
            else if (captureHeld && document.exitPointerLock) document.exitPointerLock();
        }
        document.addEventListener("pointerlockchange", () => {
            const held = !!canvas && document.pointerLockElement === canvas;
            if (held === captureHeld) return;
            captureHeld = held;
            if (held) captureWanted = false;   // answered; a new request is needed after it ends
            push(held ? EVENT.MOUSE_CAPTURED : EVENT.MOUSE_RELEASED);
        });
        for (const type of ["pointerdown", "pointerup", "keydown", "keyup"]) globalThis.addEventListener(type, tryCapture);

        // ---- keyboard and text
        function keyEvent(e, down) {
            const key = keyByCode.get(e.code);
            if (key) push(down ? EVENT.KEY_DOWN : EVENT.KEY_UP, key, down && e.repeat ? 1 : 0);
            if (down && !e.ctrlKey && !e.metaKey && e.key && [...e.key].length === 1) push(EVENT.TEXT, e.key.codePointAt(0));
            // Keep the browser's own keys (reload, fullscreen, dev tools, shortcuts); the game gets the rest.
            const browserKey = e.code === "F5" || e.code === "F11" || e.code === "F12" || e.ctrlKey || e.metaKey;
            if (!browserKey && e.target === document.body) e.preventDefault();
        }
        globalThis.addEventListener("keydown", e => keyEvent(e, true));
        globalThis.addEventListener("keyup", e => keyEvent(e, false));
        const textField = document.createElement("input");
        textField.setAttribute("autocapitalize", "off");
        textField.style.cssText = "position:fixed;left:-1000px;top:0;width:10px;opacity:0";
        textField.addEventListener("input", e => {
            for (const ch of String(e.data || "")) push(EVENT.TEXT, ch.codePointAt(0));
            textField.value = "";
        });
        document.body.appendChild(textField);
        bmf.textInput = on => { if (on) textField.focus(); else textField.blur(); };

        // ---- mouse, touch and pen (pointer events; touch and pen contacts get slots 0..9)
        const slots = new Map();   // pointerId -> slot
        function canvasPoint(e) {
            const rect = canvas.getBoundingClientRect();
            const sx = rect.width > 0 ? size.width / rect.width : 1, sy = rect.height > 0 ? size.height / rect.height : 1;
            return [(e.clientX - rect.left) * sx, (e.clientY - rect.top) * sy];
        }
        function pointer(e, phase) {
            const [x, y] = canvasPoint(e);
            if (e.pointerType === "mouse") {
                if (phase === "move") {
                    push(EVENT.MOUSE_MOVE, 0, 0, x, y);
                    if (e.movementX || e.movementY) push(EVENT.MOUSE_DELTA, 0, 0, e.movementX, e.movementY);
                } else {
                    push(EVENT.MOUSE_MOVE, 0, 0, x, y);
                    const button = DOM_TO_BMF_BUTTON[e.button];
                    if (button !== undefined) push(phase === "down" ? EVENT.MOUSE_BUTTON_DOWN : EVENT.MOUSE_BUTTON_UP, button);
                }
                return;
            }
            let slot = slots.get(e.pointerId);
            if (phase === "down" && slot === undefined) {
                const used = new Set(slots.values());
                for (let s = 0; s < POINTER_MAX; s++) if (!used.has(s)) { slot = s; break; }
                if (slot === undefined) return;   // more contacts than slots: ignored
                slots.set(e.pointerId, slot);
            }
            if (slot === undefined) return;
            const type = phase === "down" ? EVENT.POINTER_DOWN : phase === "move" ? EVENT.POINTER_MOVE : EVENT.POINTER_UP;
            push(type, slot, e.pointerType === "pen" ? 1 : 0, x, y, phase === "up" ? 0 : e.pressure);
            if (phase === "up") slots.delete(e.pointerId);
        }
        if (canvas) {
            canvas.addEventListener("pointerdown", e => { try { canvas.setPointerCapture(e.pointerId); } catch (x) { /* synthetic */ } pointer(e, "down"); e.preventDefault(); });
            canvas.addEventListener("pointermove", e => pointer(e, "move"));
            canvas.addEventListener("pointerup", e => pointer(e, "up"));
            canvas.addEventListener("pointercancel", e => pointer(e, "up"));
            // The mouse left the canvas (task B-07); while a button holds it (pointer capture) this
            // comes after the release.
            canvas.addEventListener("pointerleave", e => { if (e.pointerType === "mouse") push(EVENT.MOUSE_LEAVE); });
            canvas.addEventListener("wheel", e => {
                const unit = e.deltaMode === 1 ? 3 : e.deltaMode === 2 ? 1 : 100;   // pixels, lines or pages per notch
                push(EVENT.MOUSE_WHEEL, 0, 0, e.deltaX / unit, -e.deltaY / unit);
                e.preventDefault();
            }, { passive: false });
            canvas.addEventListener("contextmenu", e => e.preventDefault());
            // Browser gestures stay out of the game (task 1B-44): CSS touch-action covers pan, pinch
            // and double-tap zoom in Chrome; Safari needs its gesture events and touchmove refused.
            canvas.addEventListener("touchmove", e => e.preventDefault(), { passive: false });
            canvas.addEventListener("dblclick", e => e.preventDefault());
            document.addEventListener("gesturestart", e => e.preventDefault());
        }
        globalThis.addEventListener("focus", () => push(EVENT.FOCUS_GAINED));
        globalThis.addEventListener("blur", () => push(EVENT.FOCUS_LOST));
        function visibility(hidden) { push(hidden ? EVENT.SUSPENDED : EVENT.RESUMED); }
        document.addEventListener("visibilitychange", () => visibility(document.visibilityState === "hidden"));

        // ---- gamepads: the Standard Gamepad mapping into the module's pad records, every frame
        const pads = exports.bmf_web_pads();
        function pollGamepads() {
            const view = new DataView(memory.buffer);
            const list = navigator.getGamepads ? navigator.getGamepads() : [];
            for (let p = 0; p < GAMEPAD_MAX; p++) {
                const pad = list[p];
                const at = pads + p * 32;
                const connected = pad && pad.connected ? 1 : 0;
                let buttons = 0;
                if (connected) for (let b = 0; b < 17 && b < pad.buttons.length; b++) if (pad.buttons[b].pressed) buttons |= 1 << b;
                view.setInt32(at, connected, true);
                view.setInt32(at + 4, buttons, true);
                for (let a = 0; a < 4; a++) view.setFloat32(at + 8 + a * 4, connected && a < pad.axes.length ? pad.axes[a] : 0, true);
                view.setFloat32(at + 24, connected && pad.buttons.length > 6 ? pad.buttons[6].value : 0, true);
                view.setFloat32(at + 28, connected && pad.buttons.length > 7 ? pad.buttons[7].value : 0, true);
            }
        }

        // ---- `web` request lines (serve --control): DOM input for testing the browser path
        function web(line) {
            const t = line.trim().split(/\s+/);
            const ok = () => output(0, '{"ok":1}');
            const bad = detail => output(0, JSON.stringify({ ok: 0, error: "bad_web_command", detail }));
            const rect = canvas ? canvas.getBoundingClientRect() : { left: 0, top: 0 };
            if (t[1] === "key" && t.length >= 4 && (t[3] === "down" || t[3] === "up")) {
                const key = t[4] || (t[2] === "Space" ? " " : t[2].startsWith("Key") ? t[2].slice(3).toLowerCase() : "");
                document.body.dispatchEvent(new KeyboardEvent(t[3] === "down" ? "keydown" : "keyup", { code: t[2], key, bubbles: true, cancelable: true }));
                ok();
            } else if (t[1] === "pointer" && t.length >= 5 && ["down", "move", "up", "leave"].includes(t[2])) {
                const type = t[5] || "mouse";
                canvas.dispatchEvent(new PointerEvent("pointer" + t[2], { pointerId: Number(t[6] || 1), pointerType: type, isPrimary: true,
                    clientX: rect.left + Number(t[3]), clientY: rect.top + Number(t[4]), button: t[2] === "move" ? -1 : 0,
                    buttons: t[2] === "up" || t[2] === "leave" ? 0 : 1, pressure: t[2] === "up" || t[2] === "leave" ? 0 : 0.5, bubbles: true, cancelable: true }));
                ok();
            } else if (t[1] === "wheel" && t.length === 4) {
                canvas.dispatchEvent(new WheelEvent("wheel", { deltaX: Number(t[2]), deltaY: Number(t[3]), deltaMode: 0, bubbles: true, cancelable: true }));
                ok();
            } else if (t[1] === "motion" && t.length === 4) {
                // Relative motion as a locked mouse reports it (task B-21a): a pointermove with movementX/Y.
                canvas.dispatchEvent(new PointerEvent("pointermove", { pointerId: 1, pointerType: "mouse", isPrimary: true,
                    clientX: rect.left, clientY: rect.top, movementX: Number(t[2]), movementY: Number(t[3]), button: -1, buttons: 0, bubbles: true }));
                ok();
            } else if (t[1] === "capture" && t.length === 2) {
                output(0, JSON.stringify({ ok: 1, wanted: captureWanted, held: captureHeld, cursor: canvas ? canvas.style.cursor || "auto" : null,
                                           lock_element: document.pointerLockElement === canvas ? "canvas" : document.pointerLockElement ? "other" : null }));
            } else if (t[1] === "focus" && (t[2] === "in" || t[2] === "out")) {
                globalThis.dispatchEvent(new FocusEvent(t[2] === "in" ? "focus" : "blur"));
                ok();
            } else if (t[1] === "visibility" && (t[2] === "hidden" || t[2] === "visible")) {
                visibility(t[2] === "hidden");
                ok();
            } else if (t[1] === "gpu" && t.length === 2) {
                const info = adapter.info || {};
                output(0, JSON.stringify({ ok: 1, adapter: [info.vendor || "", info.architecture || "", info.description || ""].join("/"),
                                           fallback: !!(info.isFallbackAdapter || adapter.isFallbackAdapter), timestamp_query: adapter.features.has("timestamp-query"),
                                           timestamp_device: device.features.has("timestamp-query"), read: gpu.read ? gpu.read.state : null, buffers: gpu.buffers.filter(Boolean).length,
                                           textures: gpu.textures.filter(Boolean).length, pipelines: gpu.pipelines.filter(Boolean).length }));
            } else if (t[1] === "audio" && t.length === 2) {
                output(0, JSON.stringify({ ok: 1, context: audio ? audio.context.state : null, rate: audio ? audio.context.sampleRate : 0,
                                           sent: audio ? audio.sent : 0, played: audio ? audio.played : 0, underruns: audio ? audio.underruns : 0,
                                           frames: gaps.frames, max_gap_ms: Math.round(gaps.max), gaps_over_40ms: gaps.over40 }));
            } else if (t[1] === "size" && t.length === 2) {
                output(0, JSON.stringify({ ok: 1, canvas: [size.width, size.height], css: [rect.width, rect.height], scale: size.scale }));
            } else if (t[1] === "resize" && t.length === 4) {
                canvas.style.width = Number(t[2]) + "px";
                canvas.style.height = Number(t[3]) + "px";
                ok();
            } else {
                bad("usage: web key CODE down|up [KEY] | web pointer down|move|up X Y [mouse|touch|pen] [ID] | web wheel DX DY | " +
                    "web motion DX DY | web capture | web focus in|out | web visibility hidden|visible | web resize W H (CSS pixels) | web size | web gpu | web audio");
            }
        }

        // Runs one export call; returns the exit code, or -1 while the run goes on.
        function call(fn) {
            try {
                return fn();
            } catch (e) {
                if (e instanceof BmfExit) return e.code;
                output(1, JSON.stringify({ event: "crash", reason: "trap", detail: String(e && e.message || e) }));
                finish(1, "crashed");
                return null;
            }
        }

        // Request bytes go in between frames, as many as the module's queue takes. A `web` line runs
        // first in a frame, alone: the game lines before it were executed in earlier frames, and the
        // events it makes reach the game's input in this frame, before the next request line.
        function feed() {
            const newline = input.indexOf(10);
            if (newline >= 0 && input.length >= 4 && input[0] === 119 && input[1] === 101 && input[2] === 98 && input[3] === 32) {   // "web "
                web(decoder.decode(input.subarray(0, newline)));
                input = input.subarray(newline + 1);
                return true;
            }
            let end = input.length;   // game bytes up to the next `web ` line
            for (let i = 0; i + 4 < input.length; i++)
                if (input[i] === 10 && input[i + 1] === 119 && input[i + 2] === 101 && input[i + 3] === 98 && input[i + 4] === 32) { end = i + 1; break; }
            if (end > 0) {
                const n = Math.min(end, exports.bmf_web_input_capacity());
                bytes(exports.bmf_web_input_buffer(), n).set(input.subarray(0, n));
                const taken = call(() => exports.bmf_web_input(n));
                if (taken === null) return false;
                input = input.subarray(taken);
            }
            if (inputEnded && input.length === 0 && call(() => exports.bmf_web_input_end()) === 1) inputEnded = false;
            return true;
        }

        // Headless runs draw nothing to the canvas, and browsers may stop calling requestAnimationFrame
        // for a page that never paints: those runs schedule frames with setTimeout instead.
        const headless = argsFromUrl().includes("--headless");
        const schedule = headless ? callback => setTimeout(callback, 0) : callback => requestAnimationFrame(callback);
        bmf.state = "running";
        const first = call(exports.bmf_web_start);
        if (audio && first !== null && first < 0) {
            const timer = setInterval(() => { if (bmf.state !== "running" || call(exports.bmf_web_audio_pump) === null) clearInterval(timer); }, 10);
        }
        if (first === null) return;
        if (first >= 0) { finish(first, "done"); return; }
        const gaps = { last: 0, max: 0, over40: 0, frames: 0 };   // frame pacing, for `web audio`
        function frame() {
            const now = performance.now();
            if (gaps.last) { const g = now - gaps.last; if (g > gaps.max) gaps.max = g; if (g > 40) gaps.over40++; }
            gaps.last = now; gaps.frames++;
            if (!feed()) return;
            pollGamepads();
            const code = call(exports.bmf_web_frame);
            if (code === null) return;
            if (code >= 0) { finish(code, "done"); return; }
            schedule(frame);
        }
        schedule(frame);
    }

    bmf.start = start;
})();
