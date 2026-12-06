// shader_wgsl.c: the WGSL back end (task 3-02). Writes WGSL for WebGPU (compiled by the browser,
// out/gen/shaders_web.h) from a checked module. Included after shader_hlsl.c, whose shared part
// (target names, float literals, the header) it uses.
//
// The output mirrors the source one to one like the HLSL: declarations in source order, every
// binary expression parenthesized (except a whole statement-level expression or argument), entry
// points `vs_main` / `ps_main`. Every literal is concrete (`1i`, `1u`, `0.5f`), so nothing is
// evaluated as an abstract number at another precision than the other targets'.
//
// Mapping (shaders/README.md slot table): `uniform(N)` = a struct named as the block and
// `@group(0) @binding(N) var<uniform> _bmf_uniform<N>`, whose members are read as
// `_bmf_uniform<N>.member`; texture2d(N) = `@binding(8+N)` texture_2d<f32>; sampler(N) =
// `@binding(16+N)` sampler; attr(N) = @location(N); vertex_index, position = @builtin; varying
// location L = @location(L) (`flat` = @interpolate(flat)); target(N) = @location(N); a local is a
// `let` when it is never assigned, else a `var` (zero without a value); a parameter assigned in
// its function arrives as `_bmf_param_<name>` and is copied into a `var` of its own name; `?:` =
// select(false, true, condition) (both evaluated, as the language says); lerp = mix; unpack_half2 =
// unpack2x16float; sample_level = textureSampleLevel; a shift of an int by an int converts the
// amount to u32 (WGSL shifts take u32 amounts; constants are written as u32 literals).

static void wgsl_type(shader_dump* d, bmf_shader_type t) {
    static const char* const scalars[] = { "<unmapped>", "<unmapped>", "bool", "i32", "u32", "f32" };
    static const char* const letters[] = { "<unmapped>", "<unmapped>", "<unmapped>", "i", "u", "f" };
    if (t.base == BMF_SHADER_BASE_STRUCT) { shader_emit_name(d, d->m->structs[t.struct_index]->name); return; }
    if (t.width == 1) shader_dump_text(d, "%s", scalars[t.base]);
    else if (t.base == BMF_SHADER_BASE_BOOL) shader_dump_text(d, "vec%i<bool>", (i32)t.width);
    else shader_dump_text(d, "vec%i%s", (i32)t.width, letters[t.base]);
}

static void wgsl_expr(shader_dump* d, const bmf_shader_expr* e, b32 top);

static void wgsl_args(shader_dump* d, const bmf_shader_expr* e) {
    for (i32 i = 0; i < e->arg_count; i++) {
        if (i) shader_dump_text(d, ", ");
        wgsl_expr(d, e->args[i], 1);
    }
}

// A shift amount: u32 as it is; an int amount is a u32 literal when constant, else converted.
static void wgsl_shift_amount(shader_dump* d, const bmf_shader_expr* amount) {
    if (amount->type.base == BMF_SHADER_BASE_UINT) { wgsl_expr(d, amount, 0); return; }
    if (amount->has_value && amount->type.width == 1) { shader_dump_text(d, "%liu", amount->value); return; }
    if (amount->type.width == 1) shader_dump_text(d, "u32(");
    else shader_dump_text(d, "vec%iu(", (i32)amount->type.width);
    wgsl_expr(d, amount, 1);
    shader_dump_text(d, ")");
}

// `top` as in hlsl_expr.
static void wgsl_expr(shader_dump* d, const bmf_shader_expr* e, b32 top) {
    switch (e->kind) {
    case BMF_SHADER_EXPR_INT:
        if (e->type.base == BMF_SHADER_BASE_UINT) shader_dump_text(d, "%luu", (u64)e->value);
        else if (e->value == -2147483648ll) shader_dump_text(d, "(-2147483647i - 1i)");
        else shader_dump_text(d, e->value < 0 ? "(%lii)" : "%lii", e->value);
        return;
    case BMF_SHADER_EXPR_FLOAT: shader_emit_float(d, e->float_value); return;
    case BMF_SHADER_EXPR_BOOL: shader_dump_text(d, e->int_value ? "true" : "false"); return;
    case BMF_SHADER_EXPR_NAME:
        if (e->var && e->var->kind == BMF_SHADER_VAR_UNIFORM) shader_dump_text(d, "_bmf_uniform%i.", e->var->slot);
        shader_emit_name(d, e->name);
        return;
    case BMF_SHADER_EXPR_MEMBER:
        wgsl_expr(d, e->operand, 0);
        shader_dump_text(d, ".");
        shader_emit_name(d, e->name);
        return;
    case BMF_SHADER_EXPR_SWIZZLE: {
        char sw[5];
        for (i32 i = 0; i < e->swizzle_count; i++) sw[i] = "xyzw"[e->swizzle[i] & 3];
        sw[e->swizzle_count] = 0;
        wgsl_expr(d, e->operand, 0);
        shader_dump_text(d, ".%s", sw);
        return;
    }
    case BMF_SHADER_EXPR_UNARY:
        shader_dump_text(d, top ? "%s" : "(%s", e->op == BMF_SHADER_OP_NEG ? "-" : e->op == BMF_SHADER_OP_NOT ? "!" : "~");
        wgsl_expr(d, e->operand, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_BINARY:
        if (!top) shader_dump_text(d, "(");
        wgsl_expr(d, e->operand, 0);
        shader_dump_text(d, " %s ", BMF_SHADER_OP_TEXT[e->op]);
        if (e->op == BMF_SHADER_OP_SHL || e->op == BMF_SHADER_OP_SHR) wgsl_shift_amount(d, e->operand2);
        else wgsl_expr(d, e->operand2, 0);
        if (!top) shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_SELECT:   // select(false value, true value, condition)
        shader_dump_text(d, "select(");
        wgsl_expr(d, e->operand3, 1);
        shader_dump_text(d, ", ");
        wgsl_expr(d, e->operand2, 1);
        shader_dump_text(d, ", ");
        wgsl_expr(d, e->operand, 1);
        shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_CALL:
        shader_emit_function_name(d, e->function);
        shader_dump_text(d, "(");
        wgsl_args(d, e);
        shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_INTRINSIC: {
        const char* name = e->intrinsic == BMF_SHADER_INTRINSIC_LERP ? "mix"
                         : e->intrinsic == BMF_SHADER_INTRINSIC_UNPACK_HALF2 ? "unpack2x16float"
                         : e->intrinsic == BMF_SHADER_INTRINSIC_SAMPLE_LEVEL ? "textureSampleLevel"
                         : BMF_SHADER_INTRINSIC_NAMES[e->intrinsic];
        shader_dump_text(d, "%s(", name);
        wgsl_args(d, e);
        shader_dump_text(d, ")");
        return;
    }
    case BMF_SHADER_EXPR_CONSTRUCT:   // vector construction, splat and conversion are all T(args)
        wgsl_type(d, e->type);
        shader_dump_text(d, "(");
        wgsl_args(d, e);
        shader_dump_text(d, ")");
        return;
    default: shader_dump_text(d, "<unmapped>"); return;
    }
}

static void wgsl_stmt(shader_dump* d, const bmf_shader_stmt* s, i32 depth);

static void wgsl_body(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    if (s->kind == BMF_SHADER_STMT_BLOCK) {
        for (const bmf_shader_stmt* x = s->first; x; x = x->next) wgsl_stmt(d, x, depth);
    } else {
        wgsl_stmt(d, s, depth);
    }
}

static void wgsl_if(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    shader_dump_text(d, "if (");
    wgsl_expr(d, s->condition, 1);
    shader_dump_text(d, ") {\n");
    wgsl_body(d, s->first, depth + 1);
    shader_emit_indent(d, depth);
    shader_dump_text(d, "}");
    if (s->second && s->second->kind == BMF_SHADER_STMT_IF) {
        shader_dump_text(d, " else ");
        wgsl_if(d, s->second, depth);
        return;
    }
    if (s->second) {
        shader_dump_text(d, " else {\n");
        wgsl_body(d, s->second, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}");
    }
}

static void wgsl_stmt(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    shader_emit_indent(d, depth);
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK:
        shader_dump_text(d, "{\n");
        wgsl_body(d, s, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}\n");
        return;
    case BMF_SHADER_STMT_VAR: {
        b32 is_let = s->var->init && (s->var->kind == BMF_SHADER_VAR_LOCAL_CONST || !s->var->assigned);
        shader_dump_text(d, is_let ? "let " : "var ");
        shader_emit_name(d, s->var->name);
        shader_dump_text(d, ": ");
        wgsl_type(d, s->var->type);
        if (s->var->init) {   // a var without a value is zero-initialized (the language rule)
            shader_dump_text(d, " = ");
            wgsl_expr(d, s->var->init, 1);
        }
        shader_dump_text(d, ";\n");
        return;
    }
    case BMF_SHADER_STMT_ASSIGN:
        wgsl_expr(d, s->target, 1);
        shader_dump_text(d, " %s= ", s->op == BMF_SHADER_OP_NONE ? "" : BMF_SHADER_OP_TEXT[s->op]);
        if (s->op == BMF_SHADER_OP_SHL || s->op == BMF_SHADER_OP_SHR) wgsl_shift_amount(d, s->value);
        else wgsl_expr(d, s->value, 1);
        shader_dump_text(d, ";\n");
        return;
    case BMF_SHADER_STMT_IF:
        wgsl_if(d, s, depth);
        shader_dump_text(d, "\n");
        return;
    case BMF_SHADER_STMT_FOR:
        shader_dump_text(d, "for (var ");
        shader_emit_name(d, s->var->name);
        shader_dump_text(d, ": ");
        wgsl_type(d, s->var->type);
        shader_dump_text(d, " = ");
        wgsl_expr(d, s->var->init, 1);
        shader_dump_text(d, "; ");
        wgsl_expr(d, s->condition, 1);
        shader_dump_text(d, "; ");
        shader_emit_name(d, s->var->name);
        shader_dump_text(d, " %s= ", BMF_SHADER_OP_TEXT[s->step->op]);
        wgsl_expr(d, s->step->value, 1);
        shader_dump_text(d, ") {\n");
        wgsl_body(d, s->first, depth + 1);
        shader_emit_indent(d, depth);
        shader_dump_text(d, "}\n");
        return;
    case BMF_SHADER_STMT_RETURN:
        shader_dump_text(d, "return ");
        wgsl_expr(d, s->value, 1);
        shader_dump_text(d, ";\n");
        return;
    default: shader_dump_text(d, "<unmapped>\n"); return;
    }
}

i32 bmf_shader_wgsl(const bmf_shader_module* module, char* buf, i32 capacity) {
    shader_dump dump = { module, buf, capacity, 0 };
    shader_dump* d = &dump;
    if (capacity > 0) buf[0] = 0;
    shader_emit_header(d, "WGSL");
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
                shader_dump_text(d, "    ");
                if (x->semantic == BMF_SHADER_SEMANTIC_ATTR || x->semantic == BMF_SHADER_SEMANTIC_TARGET) shader_dump_text(d, "@location(%i) ", x->semantic_index);
                else if (x->semantic == BMF_SHADER_SEMANTIC_POSITION) shader_dump_text(d, "@builtin(position) ");
                else if (x->semantic == BMF_SHADER_SEMANTIC_VERTEX_INDEX) shader_dump_text(d, "@builtin(vertex_index) ");
                else if (st->role == BMF_SHADER_ROLE_VARYINGS) shader_dump_text(d, "@location(%i) ", x->location);
                if (x->flat) shader_dump_text(d, "@interpolate(flat) ");
                shader_emit_name(d, x->name);
                shader_dump_text(d, ": ");
                wgsl_type(d, x->type);
                shader_dump_text(d, ",\n");
            }
            shader_dump_text(d, "};\n");
            break;
        }
        case BMF_SHADER_DECL_CONST:
            shader_dump_text(d, "const ");
            shader_emit_name(d, decl->var->name);
            shader_dump_text(d, ": ");
            wgsl_type(d, decl->var->type);
            shader_dump_text(d, " = ");
            wgsl_expr(d, decl->var->init, 1);
            shader_dump_text(d, ";\n");
            break;
        case BMF_SHADER_DECL_UNIFORM: {
            const bmf_shader_uniform_block* b = decl->uniform;
            shader_dump_text(d, "struct ");
            shader_emit_name(d, b->name);
            shader_dump_text(d, " {\n");
            for (i32 i = 0; i < b->member_count; i++) {
                const bmf_shader_var* v = b->members[i];
                shader_dump_text(d, "    ");
                shader_emit_name(d, v->name);
                shader_dump_text(d, ": ");
                wgsl_type(d, v->type);
                shader_dump_text(d, ",   // offset %i\n", v->offset);
            }
            shader_dump_text(d, "};\n@group(0) @binding(%i) var<uniform> _bmf_uniform%i: ", b->slot, b->slot);
            shader_emit_name(d, b->name);
            shader_dump_text(d, ";\n");
            break;
        }
        case BMF_SHADER_DECL_TEXTURE:
            shader_dump_text(d, "@group(0) @binding(%i) var ", 8 + decl->var->slot);
            shader_emit_name(d, decl->var->name);
            shader_dump_text(d, ": texture_2d<f32>;\n");
            break;
        case BMF_SHADER_DECL_SAMPLER:
            shader_dump_text(d, "@group(0) @binding(%i) var ", 16 + decl->var->slot);
            shader_emit_name(d, decl->var->name);
            shader_dump_text(d, ": sampler;\n");
            break;
        case BMF_SHADER_DECL_FUNCTION: {
            const bmf_shader_function* f = decl->function;
            if (f->stage == BMF_SHADER_STAGE_VERTEX) shader_dump_text(d, "@vertex\n");
            else if (f->stage == BMF_SHADER_STAGE_FRAGMENT) shader_dump_text(d, "@fragment\n");
            shader_dump_text(d, "fn ");
            shader_emit_function_name(d, f);
            shader_dump_text(d, "(");
            for (i32 i = 0; i < f->param_count; i++) {
                if (i) shader_dump_text(d, ", ");
                if (f->params[i]->assigned) shader_dump_text(d, "_bmf_param_%S", f->params[i]->name);
                else shader_emit_name(d, f->params[i]->name);
                shader_dump_text(d, ": ");
                wgsl_type(d, f->params[i]->type);
            }
            shader_dump_text(d, ") -> ");
            wgsl_type(d, f->return_type);
            shader_dump_text(d, " {\n");
            for (i32 i = 0; i < f->param_count; i++) {   // WGSL parameters are immutable: assigned ones get a var
                if (!f->params[i]->assigned) continue;
                shader_dump_text(d, "    var ");
                shader_emit_name(d, f->params[i]->name);
                shader_dump_text(d, ": ");
                wgsl_type(d, f->params[i]->type);
                shader_dump_text(d, " = _bmf_param_%S;\n", f->params[i]->name);
            }
            wgsl_body(d, f->body, 1);
            shader_dump_text(d, "}\n");
            break;
        }
        default: break;
        }
    }
    return dump.length;
}
