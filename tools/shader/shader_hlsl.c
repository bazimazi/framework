// shader_hlsl.c: the HLSL back end (task 3-02). Writes HLSL for D3D11 (vs_5_0 / ps_5_0 through
// d3dcompiler_47 at build time, D-14) from a checked module. shader_wgsl.c (included after this
// file) shares the target names and the literal text below.
//
// The output is readable and mirrors the source one to one: declarations in source order, every
// binary expression parenthesized (except a whole statement-level expression or argument), so the
// target compiler sees exactly the source's evaluation tree. Entry points are always `vs_main`
// and `ps_main` (what build.c compiles and bmf_web.js names). Resource slots, attribute locations
// and varying locations come from the checked module (shaders/README.md slot table).
//
// The first line after the header comment states the resources the shader uses, as the language
// sees them (both stages together):
//   // bmf_resources uniform_mask=0x00000001 texture_mask=0x00000001 sampler_mask=0x00000001
// build.c reads it into the shader table and cross-checks it with the bytecode's RDEF chunk.
//
// Mapping (shaders/README.md "From HLSL"): `uniform(N)` = cbuffer register bN with packoffset per
// member (the checker's offsets); texture2d(N) = Texture2D tN; sampler(N) = SamplerState sN;
// attr(N) = ATTR<N>; vertex_index = SV_VertexID; position = SV_Position; varying location L =
// TEXCOORD<L> (`flat` = nointerpolation); target(N) = SV_Target<N>; a local without a value =
// `(T)0`; fract = frac; sign = float(sign(x)) (HLSL's sign is int); unpack_half2(x) = a helper on
// f16tof32 (emitted only when used); sample_level(t, s, uv, l) = t.SampleLevel(s, uv, l); a scalar
// splat or a vector conversion = a cast `((T)(x))`; float literals carry `f` (no literal-float
// folding at higher precision), ints are plain and uints carry `u`.

// ---------------------------------------------------------------- shared by the back ends
// Words HLSL or WGSL reserve, plus every builtin name and generated name the back ends write (a
// source name equal to one would shadow it or fail to parse). A source identifier equal to one of
// these is written as "_" + name: the language reserves names starting with '_' for generated code,
// so the renamed name cannot meet another source name. Generated names start with "_bmf_".
static const char* const SHADER_TARGET_WORDS[] = {
    // HLSL keywords and reserved words (FXC)
    "AppendStructuredBuffer", "BlendState", "Buffer", "ByteAddressBuffer", "CompileShader", "ComputeShader",
    "ConsumeStructuredBuffer", "DepthStencilState", "DepthStencilView", "DomainShader", "GeometryShader", "Hullshader",
    "InputPatch", "LineStream", "NULL", "OutputPatch", "PixelShader", "PointStream", "RWBuffer", "RWByteAddressBuffer",
    "RWStructuredBuffer", "RWTexture1D", "RWTexture1DArray", "RWTexture2D", "RWTexture2DArray", "RWTexture3D",
    "RasterizerState", "RenderTargetView", "SamplerComparisonState", "SamplerState", "StructuredBuffer", "Texture1D",
    "Texture1DArray", "Texture2D", "Texture2DArray", "Texture2DMS", "Texture2DMSArray", "Texture3D", "TextureCube",
    "TextureCubeArray", "TriangleStream", "VertexShader", "asm", "asm_fragment", "auto", "break", "case", "catch",
    "cbuffer", "centroid", "char", "class", "column_major", "compile", "compile_fragment", "const_cast", "continue",
    "default", "delete", "discard", "do", "double", "dword", "dynamic_cast", "enum", "explicit", "export", "extern",
    "friend", "fxgroup", "goto", "groupshared", "half", "in", "inline", "inout", "interface", "line", "lineadj",
    "linear", "long", "matrix", "min10float", "min12int", "min16float", "min16int", "min16uint", "mutable",
    "namespace", "new", "nointerpolation", "noperspective", "operator", "out", "packoffset", "pass", "pixelfragment",
    "point", "precise", "private", "protected", "public", "register", "reinterpret_cast", "row_major", "sample",
    "shared", "short", "signed", "sizeof", "snorm", "stateblock", "stateblock_state", "static", "static_cast",
    "string", "switch", "tbuffer", "technique", "technique10", "technique11", "template", "texture", "this", "throw",
    "triangle", "triangleadj", "try", "typedef", "typename", "union", "unorm", "unsigned", "using", "vector",
    "vertexfragment", "virtual", "void", "volatile", "while",
    // HLSL builtins the back end writes
    "SampleLevel", "f16tof32", "frac", "lerp", "SV_Position", "SV_Target", "SV_VertexID",
    // WGSL keywords and reserved words
    "Self", "abstract", "active", "alias", "alignas", "alignof", "as", "async", "attribute", "await", "become",
    "binding_array", "cast", "co_await", "co_return", "co_yield", "coherent", "common", "concept", "const_assert",
    "consteval", "constexpr", "constinit", "continuing", "crate", "debugger", "decltype", "demote",
    "demote_to_helper", "diagnostic", "enable", "extends", "external", "fallthrough", "filter", "final", "finally", "fn",
    "from", "get", "highp", "impl", "implements", "import", "instanceof", "layout", "let", "loop", "lowp", "macro",
    "macro_rules", "match", "mediump", "meta", "mod", "module", "move", "mut", "nil", "noexcept", "noinline", "null",
    "nullptr", "of", "override", "package", "partition", "patch", "premerge", "priv", "ref", "regardless", "require",
    "requires", "resource", "restrict", "self", "set", "smooth", "static_assert", "std", "subroutine", "super",
    "target", "thread_local", "trait", "type", "typeid", "typeof", "unless", "unsafe", "unsized", "use", "var",
    "varying", "where", "with", "writeonly", "yield", "wgsl",
    // WGSL types and builtins the back end writes
    "array", "atomic", "bool", "f16", "f32", "i32", "u32", "ptr", "sampler_comparison", "texture_2d", "vec2", "vec3",
    "vec4", "vec2f", "vec3f", "vec4f", "vec2i", "vec3i", "vec4i", "vec2u", "vec3u", "vec4u", "mat2x2", "mat3x3",
    "mat4x4", "mix", "select", "textureSampleLevel", "unpack2x16float",
    // The entry point names (only the entry functions themselves are written with them)
    "vs_main", "ps_main",
};

// SHADER_TARGET_WORDS in a 1024-slot open-addressing table (FNV-1a), built on first use: one probe
// per identifier instead of a scan of the list (measured: the fuzz test's 2 074 emitted module
// pairs took 12 s with the scan at -O0).
enum { SHADER_TARGET_SLOTS = 1024 };
static i16 shader_target_table[SHADER_TARGET_SLOTS];
static b32 shader_target_table_ready;

static u32 shader_target_hash(const u8* s, i32 n) {
    u32 h = 2166136261u;
    for (i32 i = 0; i < n; i++) { h ^= s[i]; h *= 16777619u; }
    return h;
}

static b32 shader_target_word(bmf_str name) {
    i32 count = (i32)(sizeof SHADER_TARGET_WORDS / sizeof SHADER_TARGET_WORDS[0]);
    if (!shader_target_table_ready) {
        for (i32 i = 0; i < SHADER_TARGET_SLOTS; i++) shader_target_table[i] = -1;
        for (i32 w = 0; w < count; w++) {
            u32 slot = shader_target_hash((const u8*)SHADER_TARGET_WORDS[w], bmf_cstr_len(SHADER_TARGET_WORDS[w])) & (SHADER_TARGET_SLOTS - 1);
            while (shader_target_table[slot] >= 0) slot = (slot + 1) & (SHADER_TARGET_SLOTS - 1);
            shader_target_table[slot] = (i16)w;
        }
        shader_target_table_ready = 1;
    }
    u32 slot = shader_target_hash(name.ptr, name.len) & (SHADER_TARGET_SLOTS - 1);
    while (shader_target_table[slot] >= 0) {
        if (bmf_str_eq_cstr(name, SHADER_TARGET_WORDS[shader_target_table[slot]])) return 1;
        slot = (slot + 1) & (SHADER_TARGET_SLOTS - 1);
    }
    return 0;
}

// Writes a source identifier as the targets spell it (see SHADER_TARGET_WORDS).
static void shader_emit_name(shader_dump* d, bmf_str name) {
    shader_dump_text(d, shader_target_word(name) ? "_%S" : "%S", name);
}

// The float literal text both targets read back as exactly `value`: the shortest round-trip
// digits, with ".0" when they have no '.' or exponent, then the `f` suffix ("0.5f", "1e-12f",
// "2.0f"). Negative values are parenthesized: "(-1.0f)". A literal is never NaN or infinite (the
// front end's range check).
static void shader_emit_float(shader_dump* d, f32 value) {
    char f[40];
    i32 n = bmf_f32_to_text(value, f, 32);
    b32 plain = 1;
    for (i32 i = 0; i < n; i++) if (f[i] == '.' || f[i] == 'e') plain = 0;
    if (plain) { f[n++] = '.'; f[n++] = '0'; }
    f[n++] = 'f';
    f[n] = 0;
    shader_dump_text(d, f[0] == '-' ? "(%s)" : "%s", f);
}

// The function's source name, or the fixed entry point name.
static void shader_emit_function_name(shader_dump* d, const bmf_shader_function* f) {
    if (f->stage == BMF_SHADER_STAGE_VERTEX) shader_dump_text(d, "vs_main");
    else if (f->stage == BMF_SHADER_STAGE_FRAGMENT) shader_dump_text(d, "ps_main");
    else shader_emit_name(d, f->name);
}

static void shader_emit_indent(shader_dump* d, i32 depth) {
    for (i32 i = 0; i < depth; i++) shader_dump_text(d, "    ");
}

// 1 when an expression tree under `e` calls intrinsic `which`.
static b32 shader_expr_uses(const bmf_shader_expr* e, u8 which) {
    if (!e) return 0;
    if (e->kind == BMF_SHADER_EXPR_INTRINSIC && e->intrinsic == which) return 1;
    if (shader_expr_uses(e->operand, which) || shader_expr_uses(e->operand2, which) || shader_expr_uses(e->operand3, which)) return 1;
    for (i32 i = 0; i < e->arg_count; i++) if (shader_expr_uses(e->args[i], which)) return 1;
    return 0;
}

static b32 shader_stmt_uses(const bmf_shader_stmt* s, u8 which) {
    for (; s; s = s->next) {
        if (shader_expr_uses(s->target, which) || shader_expr_uses(s->value, which) || shader_expr_uses(s->condition, which)) return 1;
        if (s->var && shader_expr_uses(s->var->init, which)) return 1;
        if (shader_stmt_uses(s->first, which) || shader_stmt_uses(s->second, which) || shader_stmt_uses(s->step, which)) return 1;
    }
    return 0;
}

static b32 shader_module_uses(const bmf_shader_module* m, u8 which) {
    for (i32 i = 0; i < m->function_count; i++) if (shader_stmt_uses(m->functions[i]->body, which)) return 1;
    return 0;
}

// 1 when a declaration of kind `kind` follows one of kind `previous` without a blank line: runs
// of consts, and of textures and samplers.
static b32 shader_decl_grouped(u8 previous, u8 kind) {
    if (previous == BMF_SHADER_DECL_CONST && kind == BMF_SHADER_DECL_CONST) return 1;
    b32 resource = kind == BMF_SHADER_DECL_TEXTURE || kind == BMF_SHADER_DECL_SAMPLER;
    return resource && (previous == BMF_SHADER_DECL_TEXTURE || previous == BMF_SHADER_DECL_SAMPLER);
}

// The header comment: the source file name only (generated files are the same on every machine).
static void shader_emit_header(shader_dump* d, const char* target) {
    const char* path = d->m->path ? d->m->path : "";
    const char* name = path;
    for (const char* p = path; *p; p++) if (*p == '/' || *p == '\\') name = p + 1;
    shader_dump_text(d, "// Generated by shader.exe (tools/shader) from %s: %s. Do not edit; edit the .bsl file.\n", name, target);
}

// ---------------------------------------------------------------- HLSL
static void hlsl_type(shader_dump* d, bmf_shader_type t) {
    static const char* const bases[] = { "<unmapped>", "<unmapped>", "bool", "int", "uint", "float" };
    if (t.base == BMF_SHADER_BASE_STRUCT) { shader_emit_name(d, d->m->structs[t.struct_index]->name); return; }
    if (t.width == 1) shader_dump_text(d, "%s", bases[t.base]);
    else shader_dump_text(d, "%s%i", bases[t.base], (i32)t.width);
}

static void hlsl_expr(shader_dump* d, const bmf_shader_expr* e, b32 top);

static void hlsl_args(shader_dump* d, const bmf_shader_expr* e, i32 first) {
    for (i32 i = first; i < e->arg_count; i++) {
        if (i > first) shader_dump_text(d, ", ");
        hlsl_expr(d, e->args[i], 1);
    }
}

// `top`: the expression is a whole statement value, condition or argument, so a binary operator
// or ?: needs no parentheses of its own.
static void hlsl_expr(shader_dump* d, const bmf_shader_expr* e, b32 top) {
    switch (e->kind) {
    case BMF_SHADER_EXPR_INT:
        if (e->type.base == BMF_SHADER_BASE_UINT) shader_dump_text(d, "%luu", (u64)e->value);
        else if (e->value == -2147483648ll) shader_dump_text(d, "(-2147483647 - 1)");
        else shader_dump_text(d, e->value < 0 ? "(%li)" : "%li", e->value);
        return;
    case BMF_SHADER_EXPR_FLOAT: shader_emit_float(d, e->float_value); return;
    case BMF_SHADER_EXPR_BOOL: shader_dump_text(d, e->int_value ? "true" : "false"); return;
    case BMF_SHADER_EXPR_NAME: shader_emit_name(d, e->name); return;
    case BMF_SHADER_EXPR_MEMBER:
        hlsl_expr(d, e->operand, 0);
        shader_dump_text(d, ".");
        shader_emit_name(d, e->name);
        return;
    case BMF_SHADER_EXPR_SWIZZLE: {
        char sw[5];
        for (i32 i = 0; i < e->swizzle_count; i++) sw[i] = "xyzw"[e->swizzle[i] & 3];
        sw[e->swizzle_count] = 0;
        hlsl_expr(d, e->operand, 0);
        shader_dump_text(d, ".%s", sw);
        return;
    }
    case BMF_SHADER_EXPR_UNARY:
        shader_dump_text(d, top ? "%s" : "(%s", e->op == BMF_SHADER_OP_NEG ? "-" : e->op == BMF_SHADER_OP_NOT ? "!" : "~");
        hlsl_expr(d, e->operand, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_BINARY:
        if (!top) shader_dump_text(d, "(");
        hlsl_expr(d, e->operand, 0);
        shader_dump_text(d, " %s ", BMF_SHADER_OP_TEXT[e->op]);
        hlsl_expr(d, e->operand2, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_SELECT:
        if (!top) shader_dump_text(d, "(");
        hlsl_expr(d, e->operand, 0);
        shader_dump_text(d, " ? ");
        hlsl_expr(d, e->operand2, 0);
        shader_dump_text(d, " : ");
        hlsl_expr(d, e->operand3, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_CALL:
        shader_emit_function_name(d, e->function);
        shader_dump_text(d, "(");
        hlsl_args(d, e, 0);
        shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_INTRINSIC:
        switch (e->intrinsic) {
        case BMF_SHADER_INTRINSIC_SIGN:   // HLSL's sign returns int
            if (e->type.width == 1) shader_dump_text(d, "float(sign(");
            else { shader_dump_text(d, "((float%i)sign(", (i32)e->type.width); }
            hlsl_args(d, e, 0);
            shader_dump_text(d, "))");
            return;
        case BMF_SHADER_INTRINSIC_SAMPLE_LEVEL:
            hlsl_expr(d, e->args[0], 0);
            shader_dump_text(d, ".SampleLevel(");
            hlsl_args(d, e, 1);
            shader_dump_text(d, ")");
            return;
        default: {
            const char* name = e->intrinsic == BMF_SHADER_INTRINSIC_FRACT ? "frac"
                             : e->intrinsic == BMF_SHADER_INTRINSIC_UNPACK_HALF2 ? "_bmf_unpack_half2"
                             : BMF_SHADER_INTRINSIC_NAMES[e->intrinsic];
            shader_dump_text(d, "%s(", name);
            hlsl_args(d, e, 0);
            shader_dump_text(d, ")");
            return;
        }
        }
    case BMF_SHADER_EXPR_CONSTRUCT: {
        const bmf_shader_expr* a = e->args[0];
        if (e->arg_count == 1 && e->type.width > 1) {
            // A scalar splat or a vector conversion: a cast (HLSL constructors take whole components).
            shader_dump_text(d, "((");
            hlsl_type(d, e->type);
            shader_dump_text(d, ")");
            hlsl_expr(d, a, 0);
            shader_dump_text(d, ")");
            return;
        }
        hlsl_type(d, e->type);
        shader_dump_text(d, "(");
        hlsl_args(d, e, 0);
        shader_dump_text(d, ")");
        return;
    }
    default: shader_dump_text(d, "<unmapped>"); return;
    }
}

static void hlsl_stmt(shader_dump* d, const bmf_shader_stmt* s, i32 depth);

// The statements of a body (a block's statements, or one statement) at `depth`.
static void hlsl_body(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    if (s->kind == BMF_SHADER_STMT_BLOCK) {
        for (const bmf_shader_stmt* x = s->first; x; x = x->next) hlsl_stmt(d, x, depth);
    } else {
        hlsl_stmt(d, s, depth);
    }
}

static void hlsl_if(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    shader_dump_text(d, "if (");
    hlsl_expr(d, s->condition, 1);
    shader_dump_text(d, ") {\n");
    hlsl_body(d, s->first, depth + 1);
    shader_emit_indent(d, depth);
    shader_dump_text(d, "}");
    if (s->second && s->second->kind == BMF_SHADER_STMT_IF) {
        shader_dump_text(d, " else ");
        hlsl_if(d, s->second, depth);
        return;
    }
    if (s->second) {
        shader_dump_text(d, " else {\n");
        hlsl_body(d, s->second, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}");
    }
}

static void hlsl_stmt(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    shader_emit_indent(d, depth);
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK:
        shader_dump_text(d, "{\n");
        hlsl_body(d, s, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}\n");
        return;
    case BMF_SHADER_STMT_VAR:
        if (s->var->kind == BMF_SHADER_VAR_LOCAL_CONST) shader_dump_text(d, "const ");
        hlsl_type(d, s->var->type);
        shader_dump_text(d, " ");
        shader_emit_name(d, s->var->name);
        shader_dump_text(d, " = ");
        if (s->var->init) {
            hlsl_expr(d, s->var->init, 1);
        } else {   // a local without a value is zero (the language rule)
            shader_dump_text(d, "(");
            hlsl_type(d, s->var->type);
            shader_dump_text(d, ")0");
        }
        shader_dump_text(d, ";\n");
        return;
    case BMF_SHADER_STMT_ASSIGN:
        hlsl_expr(d, s->target, 1);
        shader_dump_text(d, " %s= ", s->op == BMF_SHADER_OP_NONE ? "" : BMF_SHADER_OP_TEXT[s->op]);
        hlsl_expr(d, s->value, 1);
        shader_dump_text(d, ";\n");
        return;
    case BMF_SHADER_STMT_IF:
        hlsl_if(d, s, depth);
        shader_dump_text(d, "\n");
        return;
    case BMF_SHADER_STMT_FOR:
        shader_dump_text(d, "for (");
        hlsl_type(d, s->var->type);
        shader_dump_text(d, " ");
        shader_emit_name(d, s->var->name);
        shader_dump_text(d, " = ");
        hlsl_expr(d, s->var->init, 1);
        shader_dump_text(d, "; ");
        hlsl_expr(d, s->condition, 1);
        shader_dump_text(d, "; ");
        shader_emit_name(d, s->var->name);
        shader_dump_text(d, " %s= ", BMF_SHADER_OP_TEXT[s->step->op]);
        hlsl_expr(d, s->step->value, 1);
        shader_dump_text(d, ") {\n");
        hlsl_body(d, s->first, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}\n");
        return;
    case BMF_SHADER_STMT_RETURN:
        shader_dump_text(d, "return ");
        hlsl_expr(d, s->value, 1);
        shader_dump_text(d, ";\n");
        return;
    default: shader_dump_text(d, "<unmapped>\n"); return;
    }
}

i32 bmf_shader_hlsl(const bmf_shader_module* module, char* buf, i32 capacity) {
    shader_dump dump = { module, buf, capacity, 0 };
    shader_dump* d = &dump;
    if (capacity > 0) buf[0] = 0;
    shader_emit_header(d, "HLSL for vs_5_0 / ps_5_0");
    shader_dump_text(d, "// bmf_resources uniform_mask=0x%08x texture_mask=0x%08x sampler_mask=0x%08x\n",
                     module->uniform_mask[0] | module->uniform_mask[1], module->texture_mask[0] | module->texture_mask[1],
                     module->sampler_mask[0] | module->sampler_mask[1]);
    if (shader_module_uses(module, BMF_SHADER_INTRINSIC_UNPACK_HALF2))
        shader_dump_text(d, "\n// unpack_half2: the low 16 bits as a half float in .x, the high 16 in .y.\n"
                            "float2 _bmf_unpack_half2(uint x) { return f16tof32(uint2(x & 0xFFFFu, x >> 16u)); }\n");
    static const char* const components = "xyzw";
    u8 previous = 0;
    for (const bmf_shader_decl* decl = module->first; decl; decl = decl->next) {
        if (!shader_decl_grouped(previous, decl->kind)) shader_dump_text(d, "\n");
        previous = decl->kind;
        switch (decl->kind) {
        case BMF_SHADER_DECL_STRUCT: {
            const bmf_shader_struct* st = decl->structure;
            shader_dump_text(d, "struct ");
            shader_emit_name(d, st->name);
            shader_dump_text(d, " {\n");
            for (i32 i = 0; i < st->member_count; i++) {
                const bmf_shader_member* x = &st->members[i];
                shader_dump_text(d, "    %s", x->flat ? "nointerpolation " : "");
                hlsl_type(d, x->type);
                shader_dump_text(d, " ");
                shader_emit_name(d, x->name);
                if (x->semantic == BMF_SHADER_SEMANTIC_ATTR) shader_dump_text(d, " : ATTR%i", x->semantic_index);
                else if (x->semantic == BMF_SHADER_SEMANTIC_POSITION) shader_dump_text(d, " : SV_Position");
                else if (x->semantic == BMF_SHADER_SEMANTIC_VERTEX_INDEX) shader_dump_text(d, " : SV_VertexID");
                else if (x->semantic == BMF_SHADER_SEMANTIC_TARGET) shader_dump_text(d, " : SV_Target%i", x->semantic_index);
                else if (st->role == BMF_SHADER_ROLE_VARYINGS) shader_dump_text(d, " : TEXCOORD%i", x->location);
                shader_dump_text(d, ";\n");
            }
            shader_dump_text(d, "};\n");
            break;
        }
        case BMF_SHADER_DECL_CONST:
            shader_dump_text(d, "static const ");
            hlsl_type(d, decl->var->type);
            shader_dump_text(d, " ");
            shader_emit_name(d, decl->var->name);
            shader_dump_text(d, " = ");
            hlsl_expr(d, decl->var->init, 1);
            shader_dump_text(d, ";\n");
            break;
        case BMF_SHADER_DECL_UNIFORM: {
            const bmf_shader_uniform_block* b = decl->uniform;
            shader_dump_text(d, "cbuffer ");
            shader_emit_name(d, b->name);
            shader_dump_text(d, " : register(b%i) {\n", b->slot);
            for (i32 i = 0; i < b->member_count; i++) {
                const bmf_shader_var* v = b->members[i];
                shader_dump_text(d, "    ");
                hlsl_type(d, v->type);
                shader_dump_text(d, " ");
                shader_emit_name(d, v->name);
                shader_dump_text(d, " : packoffset(c%i.%c);\n", v->offset / 16, components[(v->offset % 16) / 4]);
            }
            shader_dump_text(d, "};\n");
            break;
        }
        case BMF_SHADER_DECL_TEXTURE:
            shader_dump_text(d, "Texture2D ");
            shader_emit_name(d, decl->var->name);
            shader_dump_text(d, " : register(t%i);\n", decl->var->slot);
            break;
        case BMF_SHADER_DECL_SAMPLER:
            shader_dump_text(d, "SamplerState ");
            shader_emit_name(d, decl->var->name);
            shader_dump_text(d, " : register(s%i);\n", decl->var->slot);
            break;
        case BMF_SHADER_DECL_FUNCTION: {
            const bmf_shader_function* f = decl->function;
            hlsl_type(d, f->return_type);
            shader_dump_text(d, " ");
            shader_emit_function_name(d, f);
            shader_dump_text(d, "(");
            for (i32 i = 0; i < f->param_count; i++) {
                if (i) shader_dump_text(d, ", ");
                hlsl_type(d, f->params[i]->type);
                shader_dump_text(d, " ");
                shader_emit_name(d, f->params[i]->name);
            }
            shader_dump_text(d, ") {\n");
            hlsl_body(d, f->body, 1);
            shader_dump_text(d, "}\n");
            break;
        }
        default: break;
        }
    }
    return dump.length;
}
