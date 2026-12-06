// shader_msl.c: the MSL back end (task 3-05). Writes Metal Shading Language 2.3 for the Metal
// backend (task 3-43; compiled at run time by MTLDevice newLibraryWithSource, or offline by
// Apple's `metal` tool) from a checked module. Included after shader_hlsl.c, whose shared part
// (target names, float literals, the header) it uses.
//
// The output mirrors the source like the HLSL and WGSL: declarations in source order, every binary
// expression parenthesized (except a whole statement-level expression or argument), entry points
// `vs_main` / `ps_main`. Differences forced by MSL, which has no global resources:
//   - uniform(N) is a struct named as the block; the entry point takes it as
//     `constant <block>& _bmf_uniform<N> [[buffer(N)]]` and members are read as
//     `_bmf_uniform<N>.member`. A 3-component member is a packed_<T>3 (12 bytes, so a scalar can
//     follow it in its 16 bytes, as the language's layout says) and is read as `<T>3(...)`.
//   - texture2d(N) and sampler(N) are entry point parameters `texture2d<float> name [[texture(N)]]`
//     and `sampler name [[sampler(N)]]`; the top level keeps a comment where they were declared.
//   - A function that reads a uniform block or samples (itself or through a function it calls)
//     takes those resources as extra parameters after its own (uniforms, then textures, then
//     samplers, by slot), and every call passes them on.
//   - Vertex buffer i is [[buffer(16 + i)]] in the pipeline's MTLVertexDescriptor
//     (BMF_SHADER_MSL_VERTEX_BUFFER_BASE): Metal has one buffer index space for uniforms and
//     vertex buffers, and the uniforms take 0..3. The header's `// bmf_resources` line states it.
//   - The vertex input struct is a plain struct; its attr(N) members are repeated with
//     [[attribute(N)]] in `_bmf_vertex_in`, the [[stage_in]] parameter (omitted when there is no
//     attr member), and vertex_index arrives as a `uint _bmf_vertex_id [[vertex_id]]` parameter
//     (MSL allows [[vertex_id]] on parameters only). vs_main fills the source's input struct from
//     both first, then runs the source's body.
//   - The varyings struct is the vertex function's return type and the fragment function's
//     [[stage_in]] parameter: position = [[position]], varying L = [[user(locnL)]] (`flat` adds
//     [[flat]]); target(N) = [[color(N)]].
// Expressions: `lerp` = mix; `length` of a scalar = abs (MSL's length takes vectors only);
// unpack_half2(x) = float2(as_type<half2>(x)) (the low half is .x); sample_level(t, s, uv, l) =
// t.sample(s, uv, level(l)); a shift by a non-constant amount masks it with 31 (C++ leaves 32 and
// more undefined; HLSL and WGSL use the low 5 bits, SPIR-V masks the same way); a local without a
// value is zero (`T(0.0f)`, `{}` for a struct); conversions and splats are constructors `T(x)`.
// Global consts are `constant T NAME = ...;`. Names that are words of HLSL, WGSL or MSL (C++
// keywords, MSL address spaces and types, the metal namespace's functions) are written `_` + name,
// as the other back ends do with theirs (shared target words plus SHADER_MSL_WORDS).
//
// Math precision: Metal compiles with fast math unless the library is built without it; the
// Metal backend (3-43) must create its libraries with fast math off (MTLCompileOptions
// fastMathEnabled = NO / mathMode safe), as the parity tolerance assumes IEEE results.

// MSL words a source name must not take: C++14 keywords and alternative tokens, MSL keywords,
// address spaces, attributes and types, and the metal namespace's functions and sampler
// arguments (`using namespace metal` brings them in, so a source function or variable of the same
// name would be ambiguous or would hide one the emitter writes, such as `level` or `as_type`).
static const char* const SHADER_MSL_WORDS[] = {
    // C++ keywords and alternative tokens
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "break", "case", "catch", "char", "char16_t",
    "char32_t", "class", "compl", "const_cast", "constexpr", "continue", "decltype", "default", "delete", "do", "double",
    "dynamic_cast", "enum", "explicit", "export", "extern", "final", "friend", "goto", "inline", "long", "mutable",
    "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "override", "private",
    "protected", "public", "register", "reinterpret_cast", "short", "signed", "sizeof", "static", "static_assert",
    "static_cast", "switch", "template", "this", "thread_local", "throw", "try", "typedef", "typeid", "typename", "union",
    "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq", "main",
    // MSL keywords, address spaces, function kinds (attribute names inside [[...]] such as
    // `position` or `vertex_id` are not identifiers and may be used as names)
    "metal", "std", "device", "constant", "thread", "threadgroup", "threadgroup_imageblock", "ray_data", "object_data",
    "kernel", "vertex", "fragment", "visible", "stitchable", "intersection", "mesh", "object", "sampler",
    // MSL scalar, vector, packed, matrix and other types
    "half", "bfloat", "uchar", "ushort", "uint8_t", "int8_t", "uint16_t", "int16_t", "uint32_t", "int32_t", "uint64_t",
    "int64_t", "ulong", "size_t", "ptrdiff_t", "half2", "half3", "half4", "char2", "char3", "char4", "uchar2", "uchar3",
    "uchar4", "short2", "short3", "short4", "ushort2", "ushort3", "ushort4", "long2", "long3", "long4", "ulong2", "ulong3",
    "ulong4", "packed_float2", "packed_float3", "packed_float4", "packed_int2", "packed_int3", "packed_int4",
    "packed_uint2", "packed_uint3", "packed_uint4", "packed_half2", "packed_half3", "packed_half4", "packed_bool2",
    "packed_bool3", "packed_bool4", "half2x2", "half3x3", "half4x4", "float2x2", "float3x3", "float4x4", "vec", "array",
    "array_ref", "atomic", "atomic_int", "atomic_uint", "atomic_bool", "atomic_float", "texture1d", "texture1d_array",
    "texture2d", "texture2d_array", "texture2d_ms", "texture2d_ms_array", "texture3d", "texturecube",
    "texturecube_array", "texture_buffer", "depth2d", "depth2d_array", "depth2d_ms", "depthcube", "depthcube_array",
    "imageblock", "simd", "quad",
    // sampling and texture arguments the emitter writes or the namespace defines
    "access", "address", "coord", "filter", "mag_filter", "min_filter", "mip_filter", "s_address", "t_address",
    "r_address", "compare_func", "border_color", "max_anisotropy", "lod_clamp", "level", "bias", "gradient2d",
    "gradient3d", "gradientcube", "min_lod_clamp", "as_type", "sample", "read", "write", "gather", "fence",
    // metal namespace functions (math, common, geometric, integer, relational, packing, derivatives)
    "abs", "acos", "acosh", "asin", "asinh", "atan", "atan2", "atanh", "ceil", "copysign", "cos", "cosh", "cospi",
    "divide", "exp", "exp2", "exp10", "fabs", "fdim", "floor", "fma", "fmax", "fmax3", "fmedian3", "fmin", "fmin3",
    "fmod", "fract", "frexp", "ilogb", "ldexp", "log", "log2", "log10", "modf", "nextafter", "pow", "powr", "rint",
    "round", "rsqrt", "sin", "sincos", "sinh", "sinpi", "sqrt", "tan", "tanh", "tanpi", "trunc", "isfinite", "isinf",
    "isnan", "isnormal", "isordered", "isunordered", "signbit", "all", "any", "select", "cross", "distance",
    "distance_squared", "dot", "faceforward", "length", "length_squared", "normalize", "reflect", "refract", "clamp",
    "mix", "saturate", "sign", "smoothstep", "step", "absdiff", "addsat", "clz", "ctz", "extract_bits", "hadd",
    "insert_bits", "mad24", "madhi", "madsat", "max", "max3", "median3", "min", "min3", "mul24", "mulhi", "popcount",
    "reverse_bits", "rhadd", "rotate", "subsat", "determinant", "transpose", "dfdx", "dfdy", "fwidth",
    "discard_fragment", "threadgroup_barrier", "simdgroup_barrier", "precise", "fast", "pack_float_to_unorm4x8",
    "pack_float_to_snorm4x8", "pack_float_to_unorm2x16", "pack_float_to_snorm2x16", "unpack_unorm4x8_to_float",
    "unpack_snorm4x8_to_float", "unpack_unorm2x16_to_float", "unpack_snorm2x16_to_float",
};

// SHADER_MSL_WORDS in a 1024-slot open-addressing table (FNV-1a), built on first use, like
// shader_target_table.
static i16 shader_msl_table[SHADER_TARGET_SLOTS];
static b32 shader_msl_table_ready;

static b32 shader_msl_word(bmf_str name) {
    i32 count = (i32)(sizeof SHADER_MSL_WORDS / sizeof SHADER_MSL_WORDS[0]);
    if (!shader_msl_table_ready) {
        for (i32 i = 0; i < SHADER_TARGET_SLOTS; i++) shader_msl_table[i] = -1;
        for (i32 w = 0; w < count; w++) {
            u32 slot = shader_target_hash((const u8*)SHADER_MSL_WORDS[w], bmf_cstr_len(SHADER_MSL_WORDS[w])) & (SHADER_TARGET_SLOTS - 1);
            while (shader_msl_table[slot] >= 0) slot = (slot + 1) & (SHADER_TARGET_SLOTS - 1);
            shader_msl_table[slot] = (i16)w;
        }
        shader_msl_table_ready = 1;
    }
    u32 slot = shader_target_hash(name.ptr, name.len) & (SHADER_TARGET_SLOTS - 1);
    while (shader_msl_table[slot] >= 0) {
        if (bmf_str_eq_cstr(name, SHADER_MSL_WORDS[shader_msl_table[slot]])) return 1;
        slot = (slot + 1) & (SHADER_TARGET_SLOTS - 1);
    }
    return 0;
}

// The emitter's state: the text and, per function, the resources it needs through its calls.
typedef struct msl_emitter {
    shader_dump d;
    u32 uniform_mask[BMF_SHADER_MAX_FUNCTIONS];   // bit N: reads uniform(N), itself or through a callee
    u32 texture_mask[BMF_SHADER_MAX_FUNCTIONS];
    u32 sampler_mask[BMF_SHADER_MAX_FUNCTIONS];
} msl_emitter;

// A source identifier as MSL spells it: `_` + name for a word of any target (one spelling of a
// renamed name in all three text back ends' sense: the HLSL/WGSL words plus the MSL ones).
static void msl_name(shader_dump* d, bmf_str name) {
    shader_dump_text(d, (shader_target_word(name) || shader_msl_word(name)) ? "_%S" : "%S", name);
}

static void msl_function_name(shader_dump* d, const bmf_shader_function* f) {
    if (f->stage == BMF_SHADER_STAGE_VERTEX) shader_dump_text(d, "vs_main");
    else if (f->stage == BMF_SHADER_STAGE_FRAGMENT) shader_dump_text(d, "ps_main");
    else msl_name(d, f->name);
}

static void msl_type(shader_dump* d, bmf_shader_type t) {
    static const char* const bases[] = { "<unmapped>", "<unmapped>", "bool", "int", "uint", "float" };
    if (t.base == BMF_SHADER_BASE_STRUCT) { msl_name(d, d->m->structs[t.struct_index]->name); return; }
    if (t.width == 1) shader_dump_text(d, "%s", bases[t.base]);
    else shader_dump_text(d, "%s%i", bases[t.base], (i32)t.width);
}

// The extra resource parameters of a function (declare = 1: with their types) or the arguments a
// call passes (declare = 0), for the masks given; `first` = nothing written before them.
static void msl_resources(msl_emitter* x, u32 uniforms, u32 textures, u32 samplers, b32 declare, b32 first) {
    shader_dump* d = &x->d;
    const bmf_shader_module* m = d->m;
    for (i32 n = 0; n < BMF_SHADER_UNIFORM_SLOTS; n++) {
        if (!((uniforms >> n) & 1) || !m->uniforms[n]) continue;
        shader_dump_text(d, first ? "" : ", ");
        first = 0;
        if (declare) {
            shader_dump_text(d, "constant ");
            msl_name(d, m->uniforms[n]->name);
            shader_dump_text(d, "& ");
        }
        shader_dump_text(d, "_bmf_uniform%i", n);
    }
    for (i32 n = 0; n < BMF_SHADER_TEXTURE_SLOTS; n++) {
        if (!((textures >> n) & 1) || !m->textures[n]) continue;
        shader_dump_text(d, first ? "" : ", ");
        first = 0;
        if (declare) shader_dump_text(d, "texture2d<float> ");
        msl_name(d, m->textures[n]->name);
    }
    for (i32 n = 0; n < BMF_SHADER_SAMPLER_SLOTS; n++) {
        if (!((samplers >> n) & 1) || !m->samplers[n]) continue;
        shader_dump_text(d, first ? "" : ", ");
        first = 0;
        if (declare) shader_dump_text(d, "sampler ");
        msl_name(d, m->samplers[n]->name);
    }
}

static void msl_expr(msl_emitter* x, const bmf_shader_expr* e, b32 top);

static void msl_args(msl_emitter* x, const bmf_shader_expr* e, i32 first) {
    for (i32 i = first; i < e->arg_count; i++) {
        if (i > first) shader_dump_text(&x->d, ", ");
        msl_expr(x, e->args[i], 1);
    }
}

// A shift amount: constants as written (0..31 by the language), others masked with 31.
static void msl_shift_amount(msl_emitter* x, const bmf_shader_expr* amount, b32 top) {
    if (amount->has_value) { msl_expr(x, amount, top); return; }
    shader_dump_text(&x->d, "(");
    msl_expr(x, amount, 0);
    shader_dump_text(&x->d, amount->type.base == BMF_SHADER_BASE_UINT ? " & 31u)" : " & 31)");
}

// `top` as in hlsl_expr.
static void msl_expr(msl_emitter* x, const bmf_shader_expr* e, b32 top) {
    shader_dump* d = &x->d;
    switch (e->kind) {
    case BMF_SHADER_EXPR_INT:
        if (e->type.base == BMF_SHADER_BASE_UINT) shader_dump_text(d, "%luu", (u64)e->value);
        else if (e->value == -2147483648ll) shader_dump_text(d, "(-2147483647 - 1)");
        else shader_dump_text(d, e->value < 0 ? "(%li)" : "%li", e->value);
        return;
    case BMF_SHADER_EXPR_FLOAT: shader_emit_float(d, e->float_value); return;
    case BMF_SHADER_EXPR_BOOL: shader_dump_text(d, e->int_value ? "true" : "false"); return;
    case BMF_SHADER_EXPR_NAME:
        if (e->var && e->var->kind == BMF_SHADER_VAR_UNIFORM) {
            // A packed 3-vector member is read as its aligned type.
            b32 packed = e->type.width == 3;
            if (packed) { msl_type(d, e->type); shader_dump_text(d, "("); }
            shader_dump_text(d, "_bmf_uniform%i.", e->var->slot);
            msl_name(d, e->name);
            if (packed) shader_dump_text(d, ")");
            return;
        }
        msl_name(d, e->name);
        return;
    case BMF_SHADER_EXPR_MEMBER:
        msl_expr(x, e->operand, 0);
        shader_dump_text(d, ".");
        msl_name(d, e->name);
        return;
    case BMF_SHADER_EXPR_SWIZZLE: {
        char sw[5];
        for (i32 i = 0; i < e->swizzle_count; i++) sw[i] = "xyzw"[e->swizzle[i] & 3];
        sw[e->swizzle_count] = 0;
        msl_expr(x, e->operand, 0);
        shader_dump_text(d, ".%s", sw);
        return;
    }
    case BMF_SHADER_EXPR_UNARY:
        shader_dump_text(d, top ? "%s" : "(%s", e->op == BMF_SHADER_OP_NEG ? "-" : e->op == BMF_SHADER_OP_NOT ? "!" : "~");
        msl_expr(x, e->operand, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_BINARY:
        if (!top) shader_dump_text(d, "(");
        msl_expr(x, e->operand, 0);
        shader_dump_text(d, " %s ", BMF_SHADER_OP_TEXT[e->op]);
        if (e->op == BMF_SHADER_OP_SHL || e->op == BMF_SHADER_OP_SHR) msl_shift_amount(x, e->operand2, 0);
        else msl_expr(x, e->operand2, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_SELECT:
        if (!top) shader_dump_text(d, "(");
        msl_expr(x, e->operand, 0);
        shader_dump_text(d, " ? ");
        msl_expr(x, e->operand2, 0);
        shader_dump_text(d, " : ");
        msl_expr(x, e->operand3, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_CALL: {
        const bmf_shader_function* f = e->function;
        msl_function_name(d, f);
        shader_dump_text(d, "(");
        msl_args(x, e, 0);
        msl_resources(x, x->uniform_mask[f->index], x->texture_mask[f->index], x->sampler_mask[f->index], 0, e->arg_count == 0);
        shader_dump_text(d, ")");
        return;
    }
    case BMF_SHADER_EXPR_INTRINSIC:
        switch (e->intrinsic) {
        case BMF_SHADER_INTRINSIC_UNPACK_HALF2:   // the low 16 bits are the first half
            shader_dump_text(d, "float2(as_type<half2>(");
            msl_args(x, e, 0);
            shader_dump_text(d, "))");
            return;
        case BMF_SHADER_INTRINSIC_SAMPLE_LEVEL:
            msl_expr(x, e->args[0], 0);
            shader_dump_text(d, ".sample(");
            msl_expr(x, e->args[1], 1);
            shader_dump_text(d, ", ");
            msl_expr(x, e->args[2], 1);
            shader_dump_text(d, ", level(");
            msl_expr(x, e->args[3], 1);
            shader_dump_text(d, "))");
            return;
        default: {
            const char* name = e->intrinsic == BMF_SHADER_INTRINSIC_LERP ? "mix"
                             : e->intrinsic == BMF_SHADER_INTRINSIC_LENGTH && e->args[0]->type.width == 1 ? "abs"   // MSL's length takes vectors
                             : BMF_SHADER_INTRINSIC_NAMES[e->intrinsic];
            shader_dump_text(d, "%s(", name);
            msl_args(x, e, 0);
            shader_dump_text(d, ")");
            return;
        }
        }
    case BMF_SHADER_EXPR_CONSTRUCT:   // vector construction, splat and conversion are all T(args)
        msl_type(d, e->type);
        shader_dump_text(d, "(");
        msl_args(x, e, 0);
        shader_dump_text(d, ")");
        return;
    default: shader_dump_text(d, "<unmapped>"); return;
    }
}

static void msl_stmt(msl_emitter* x, const bmf_shader_stmt* s, i32 depth);

static void msl_body(msl_emitter* x, const bmf_shader_stmt* s, i32 depth) {
    if (s->kind == BMF_SHADER_STMT_BLOCK) {
        for (const bmf_shader_stmt* c = s->first; c; c = c->next) msl_stmt(x, c, depth);
    } else {
        msl_stmt(x, s, depth);
    }
}

static void msl_if(msl_emitter* x, const bmf_shader_stmt* s, i32 depth) {
    shader_dump* d = &x->d;
    shader_dump_text(d, "if (");
    msl_expr(x, s->condition, 1);
    shader_dump_text(d, ") {\n");
    msl_body(x, s->first, depth + 1);
    shader_emit_indent(d, depth);
    shader_dump_text(d, "}");
    if (s->second && s->second->kind == BMF_SHADER_STMT_IF) {
        shader_dump_text(d, " else ");
        msl_if(x, s->second, depth);
        return;
    }
    if (s->second) {
        shader_dump_text(d, " else {\n");
        msl_body(x, s->second, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}");
    }
}

static void msl_stmt(msl_emitter* x, const bmf_shader_stmt* s, i32 depth) {
    shader_dump* d = &x->d;
    shader_emit_indent(d, depth);
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK:
        shader_dump_text(d, "{\n");
        msl_body(x, s, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}\n");
        return;
    case BMF_SHADER_STMT_VAR: {
        bmf_shader_type t = s->var->type;
        if (s->var->kind == BMF_SHADER_VAR_LOCAL_CONST) shader_dump_text(d, "const ");
        msl_type(d, t);
        shader_dump_text(d, " ");
        msl_name(d, s->var->name);
        shader_dump_text(d, " = ");
        if (s->var->init) {
            msl_expr(x, s->var->init, 1);
        } else if (t.base == BMF_SHADER_BASE_STRUCT) {   // a local without a value is zero (the language rule)
            shader_dump_text(d, "{}");
        } else {
            static const char* const zeros[] = { "<unmapped>", "<unmapped>", "false", "0", "0u", "0.0f" };
            if (t.width > 1) { msl_type(d, t); shader_dump_text(d, "(%s)", zeros[t.base]); }
            else shader_dump_text(d, "%s", zeros[t.base]);
        }
        shader_dump_text(d, ";\n");
        return;
    }
    case BMF_SHADER_STMT_ASSIGN:
        msl_expr(x, s->target, 1);
        shader_dump_text(d, " %s= ", s->op == BMF_SHADER_OP_NONE ? "" : BMF_SHADER_OP_TEXT[s->op]);
        if (s->op == BMF_SHADER_OP_SHL || s->op == BMF_SHADER_OP_SHR) msl_shift_amount(x, s->value, 1);
        else msl_expr(x, s->value, 1);
        shader_dump_text(d, ";\n");
        return;
    case BMF_SHADER_STMT_IF:
        msl_if(x, s, depth);
        shader_dump_text(d, "\n");
        return;
    case BMF_SHADER_STMT_FOR:
        shader_dump_text(d, "for (");
        msl_type(d, s->var->type);
        shader_dump_text(d, " ");
        msl_name(d, s->var->name);
        shader_dump_text(d, " = ");
        msl_expr(x, s->var->init, 1);
        shader_dump_text(d, "; ");
        msl_expr(x, s->condition, 1);
        shader_dump_text(d, "; ");
        msl_name(d, s->var->name);
        shader_dump_text(d, " %s= ", BMF_SHADER_OP_TEXT[s->step->op]);
        msl_expr(x, s->step->value, 1);
        shader_dump_text(d, ") {\n");
        msl_body(x, s->first, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}\n");
        return;
    case BMF_SHADER_STMT_RETURN:
        shader_dump_text(d, "return ");
        msl_expr(x, s->value, 1);
        shader_dump_text(d, ";\n");
        return;
    default: shader_dump_text(d, "<unmapped>\n"); return;
    }
}

// The entry point's resource parameters with their [[buffer/texture/sampler(N)]] attributes, for
// what the stage uses (stage 0 vertex, 1 fragment).
static void msl_entry_resources(msl_emitter* x, i32 stage) {
    shader_dump* d = &x->d;
    const bmf_shader_module* m = d->m;
    for (i32 n = 0; n < BMF_SHADER_UNIFORM_SLOTS; n++) {
        if (!((m->uniform_mask[stage] >> n) & 1) || !m->uniforms[n]) continue;
        shader_dump_text(d, ",\n    constant ");
        msl_name(d, m->uniforms[n]->name);
        shader_dump_text(d, "& _bmf_uniform%i [[buffer(%i)]]", n, n);
    }
    for (i32 n = 0; n < BMF_SHADER_TEXTURE_SLOTS; n++) {
        if (!((m->texture_mask[stage] >> n) & 1) || !m->textures[n]) continue;
        shader_dump_text(d, ",\n    texture2d<float> ");
        msl_name(d, m->textures[n]->name);
        shader_dump_text(d, " [[texture(%i)]]", n);
    }
    for (i32 n = 0; n < BMF_SHADER_SAMPLER_SLOTS; n++) {
        if (!((m->sampler_mask[stage] >> n) & 1) || !m->samplers[n]) continue;
        shader_dump_text(d, ",\n    sampler ");
        msl_name(d, m->samplers[n]->name);
        shader_dump_text(d, " [[sampler(%i)]]", n);
    }
}

i32 bmf_shader_msl(const bmf_shader_module* module, char* buf, i32 capacity) {
    msl_emitter emitter;
    bmf_memset(&emitter, 0, sizeof emitter);
    emitter.d.m = module;
    emitter.d.buf = buf;
    emitter.d.capacity = capacity;
    msl_emitter* x = &emitter;
    shader_dump* d = &emitter.d;
    if (capacity > 0) buf[0] = 0;
    // Resources per function through its calls: a callee is always defined above its caller.
    for (i32 f = 0; f < module->function_count; f++) {
        const bmf_shader_function* fn = module->functions[f];
        u32 uniforms = fn->uniform_mask, textures = fn->texture_mask, samplers = fn->sampler_mask;
        for (i32 g = 0; g < f; g++) {
            if (!((fn->calls >> g) & 1)) continue;
            uniforms |= x->uniform_mask[g];
            textures |= x->texture_mask[g];
            samplers |= x->sampler_mask[g];
        }
        x->uniform_mask[f] = uniforms;
        x->texture_mask[f] = textures;
        x->sampler_mask[f] = samplers;
    }
    shader_emit_header(d, "MSL 2.3");
    shader_dump_text(d, "// bmf_resources uniform_mask=0x%08x texture_mask=0x%08x sampler_mask=0x%08x vertex_buffer_base=%i\n",
                     module->uniform_mask[0] | module->uniform_mask[1], module->texture_mask[0] | module->texture_mask[1],
                     module->sampler_mask[0] | module->sampler_mask[1], (i32)BMF_SHADER_MSL_VERTEX_BUFFER_BASE);
    shader_dump_text(d, "// Metal indices: uniform(N) = buffer N, vertex buffer i = buffer %i + i (MTLVertexDescriptor), texture2d(N) = texture N, sampler(N) = sampler N\n",
                     (i32)BMF_SHADER_MSL_VERTEX_BUFFER_BASE);
    shader_dump_text(d, "#include <metal_stdlib>\nusing namespace metal;\n");
    u8 previous = 0;
    for (const bmf_shader_decl* decl = module->first; decl; decl = decl->next) {
        if (!shader_decl_grouped(previous, decl->kind)) shader_dump_text(d, "\n");
        previous = decl->kind;
        switch (decl->kind) {
        case BMF_SHADER_DECL_STRUCT: {
            const bmf_shader_struct* st = decl->structure;
            shader_dump_text(d, "struct ");
            msl_name(d, st->name);
            shader_dump_text(d, " {\n");
            for (i32 i = 0; i < st->member_count; i++) {
                const bmf_shader_member* mb = &st->members[i];
                shader_dump_text(d, "    ");
                msl_type(d, mb->type);
                shader_dump_text(d, " ");
                msl_name(d, mb->name);
                if (mb->semantic == BMF_SHADER_SEMANTIC_POSITION) shader_dump_text(d, " [[position]]");
                else if (mb->semantic == BMF_SHADER_SEMANTIC_TARGET) shader_dump_text(d, " [[color(%i)]]", mb->semantic_index);
                else if (st->role == BMF_SHADER_ROLE_VARYINGS) shader_dump_text(d, mb->flat ? " [[user(locn%i), flat]]" : " [[user(locn%i)]]", mb->location);
                shader_dump_text(d, ";");
                if (mb->semantic == BMF_SHADER_SEMANTIC_ATTR) shader_dump_text(d, "   // attr(%i)", mb->semantic_index);
                else if (mb->semantic == BMF_SHADER_SEMANTIC_VERTEX_INDEX) shader_dump_text(d, "   // [[vertex_id]]");
                shader_dump_text(d, "\n");
            }
            shader_dump_text(d, "};\n");
            if (st->role != BMF_SHADER_ROLE_VERTEX_INPUT) break;
            // The [[stage_in]] struct: the attr(N) members with their attributes.
            b32 any = 0;
            for (i32 i = 0; i < st->member_count; i++) any |= st->members[i].semantic == BMF_SHADER_SEMANTIC_ATTR;
            if (!any) break;
            shader_dump_text(d, "struct _bmf_vertex_in {\n");
            for (i32 i = 0; i < st->member_count; i++) {
                const bmf_shader_member* mb = &st->members[i];
                if (mb->semantic != BMF_SHADER_SEMANTIC_ATTR) continue;
                shader_dump_text(d, "    ");
                msl_type(d, mb->type);
                shader_dump_text(d, " ");
                msl_name(d, mb->name);
                shader_dump_text(d, " [[attribute(%i)]];\n", mb->semantic_index);
            }
            shader_dump_text(d, "};\n");
            break;
        }
        case BMF_SHADER_DECL_CONST:
            shader_dump_text(d, "constant ");
            msl_type(d, decl->var->type);
            shader_dump_text(d, " ");
            msl_name(d, decl->var->name);
            shader_dump_text(d, " = ");
            msl_expr(x, decl->var->init, 1);
            shader_dump_text(d, ";\n");
            break;
        case BMF_SHADER_DECL_UNIFORM: {
            const bmf_shader_uniform_block* b = decl->uniform;
            shader_dump_text(d, "struct ");
            msl_name(d, b->name);
            shader_dump_text(d, " {   // uniform(%i), %i bytes\n", b->slot, b->size);
            for (i32 i = 0; i < b->member_count; i++) {
                const bmf_shader_var* v = b->members[i];
                shader_dump_text(d, "    ");
                if (v->type.width == 3) shader_dump_text(d, "packed_");
                msl_type(d, v->type);
                shader_dump_text(d, " ");
                msl_name(d, v->name);
                shader_dump_text(d, ";   // offset %i\n", v->offset);
            }
            shader_dump_text(d, "};\n");
            break;
        }
        case BMF_SHADER_DECL_TEXTURE:
            shader_dump_text(d, "// texture2d<float> ");
            msl_name(d, decl->var->name);
            shader_dump_text(d, " [[texture(%i)]]: an entry point parameter\n", decl->var->slot);
            break;
        case BMF_SHADER_DECL_SAMPLER:
            shader_dump_text(d, "// sampler ");
            msl_name(d, decl->var->name);
            shader_dump_text(d, " [[sampler(%i)]]: an entry point parameter\n", decl->var->slot);
            break;
        case BMF_SHADER_DECL_FUNCTION: {
            const bmf_shader_function* f = decl->function;
            if (f->stage == BMF_SHADER_STAGE_VERTEX) {
                // vertex vs_out vs_main(_bmf_vertex_in _bmf_in [[stage_in]], uint _bmf_vertex_id
                // [[vertex_id]], resources...): fills the source's input struct, then its body.
                const bmf_shader_struct* in = module->structs[f->params[0]->type.struct_index];
                b32 any_attr = 0, any_index = 0;
                for (i32 i = 0; i < in->member_count; i++) {
                    any_attr |= in->members[i].semantic == BMF_SHADER_SEMANTIC_ATTR;
                    any_index |= in->members[i].semantic == BMF_SHADER_SEMANTIC_VERTEX_INDEX;
                }
                shader_dump_text(d, "vertex ");
                msl_type(d, f->return_type);
                shader_dump_text(d, " vs_main(");
                // The checker guarantees at least one of the two (an input struct is never empty
                // and every member has attr(N) or vertex_index), so the resources follow a comma.
                if (any_attr) shader_dump_text(d, "\n    _bmf_vertex_in _bmf_in [[stage_in]]");
                if (any_index) shader_dump_text(d, any_attr ? ",\n    uint _bmf_vertex_id [[vertex_id]]" : "\n    uint _bmf_vertex_id [[vertex_id]]");
                msl_entry_resources(x, 0);
                shader_dump_text(d, ") {\n    ");
                msl_type(d, f->params[0]->type);
                shader_dump_text(d, " ");
                msl_name(d, f->params[0]->name);
                shader_dump_text(d, ";\n");
                for (i32 i = 0; i < in->member_count; i++) {
                    const bmf_shader_member* mb = &in->members[i];
                    shader_dump_text(d, "    ");
                    msl_name(d, f->params[0]->name);
                    shader_dump_text(d, ".");
                    msl_name(d, mb->name);
                    if (mb->semantic == BMF_SHADER_SEMANTIC_ATTR) {
                        shader_dump_text(d, " = _bmf_in.");
                        msl_name(d, mb->name);
                        shader_dump_text(d, ";\n");
                    } else {
                        shader_dump_text(d, " = _bmf_vertex_id;\n");
                    }
                }
                msl_body(x, f->body, 1);
                shader_dump_text(d, "}\n");
                break;
            }
            if (f->stage == BMF_SHADER_STAGE_FRAGMENT) {
                shader_dump_text(d, "fragment ");
                msl_type(d, f->return_type);
                shader_dump_text(d, " ps_main(\n    ");
                msl_type(d, f->params[0]->type);
                shader_dump_text(d, " ");
                msl_name(d, f->params[0]->name);
                shader_dump_text(d, " [[stage_in]]");
                msl_entry_resources(x, 1);
                shader_dump_text(d, ") {\n");
                msl_body(x, f->body, 1);
                shader_dump_text(d, "}\n");
                break;
            }
            msl_type(d, f->return_type);
            shader_dump_text(d, " ");
            msl_function_name(d, f);
            shader_dump_text(d, "(");
            for (i32 i = 0; i < f->param_count; i++) {
                if (i) shader_dump_text(d, ", ");
                msl_type(d, f->params[i]->type);
                shader_dump_text(d, " ");
                msl_name(d, f->params[i]->name);
            }
            msl_resources(x, x->uniform_mask[f->index], x->texture_mask[f->index], x->sampler_mask[f->index], 1, f->param_count == 0);
            shader_dump_text(d, ") {\n");
            msl_body(x, f->body, 1);
            shader_dump_text(d, "}\n");
            break;
        }
        default: break;
        }
    }
    return emitter.d.length;
}
