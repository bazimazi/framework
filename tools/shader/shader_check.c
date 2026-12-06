// shader_check.c: name resolution, types and every rule of the bmf shader language (task 3-01),
// and the AST dump. Works in declaration order: a name is visible only after its declaration,
// so a function can call only functions defined above it (no recursion is possible) and the
// checked module needs no second pass except the entry-point interface and resource use.
// Rules and messages: shaders/README.md. The first error stops the check.

enum { SHADER_MAX_NAMES = 512, SHADER_MAX_LOCALS = 256 };

typedef struct shader_name {
    bmf_str name;
    i32 line, column;
} shader_name;

typedef struct shader_checker {
    bmf_shader_module* m;
    bmf_arena* arena;
    bmf_shader_diag* diag;
    i32 visible_structs;                         // m->structs[0..visible_structs) are declared so far
    i32 global_count;                            // consts, uniform members, textures, samplers so far
    bmf_shader_var* globals[SHADER_MAX_NAMES];
    i32 name_count;                              // every global name so far (for redefinitions)
    shader_name names[SHADER_MAX_NAMES];
    bmf_shader_function* function;               // being checked (0 at global scope)
    i32 local_count;
    bmf_shader_var* locals[SHADER_MAX_LOCALS];   // a stack; scopes pop back to a saved count
    i32 select_depth;                            // > 0 inside a branch of ?:
} shader_checker;

static b32 shader_check_failed(const shader_checker* c) { return c->diag->error != BMF_SHADER_OK; }

static bmf_shader_type shader_type_make(u8 base, u8 width) {
    bmf_shader_type t;
    t.base = base;
    t.width = width;
    t.struct_index = 0;
    return t;
}

static b32 shader_type_eq(bmf_shader_type a, bmf_shader_type b) {
    if (a.base != b.base) return 0;
    if (a.base == BMF_SHADER_BASE_STRUCT) return a.struct_index == b.struct_index;
    return a.width == b.width;
}

static b32 shader_is_value_base(u8 base) { return base >= BMF_SHADER_BASE_BOOL && base <= BMF_SHADER_BASE_FLOAT; }      // scalar or vector
static b32 shader_is_numeric_base(u8 base) { return base == BMF_SHADER_BASE_LITERAL_INT || (base >= BMF_SHADER_BASE_INT && base <= BMF_SHADER_BASE_FLOAT); }
static b32 shader_is_integer_base(u8 base) { return base == BMF_SHADER_BASE_LITERAL_INT || base == BMF_SHADER_BASE_INT || base == BMF_SHADER_BASE_UINT; }

const char* bmf_shader_type_name(const bmf_shader_module* module, bmf_shader_type type, char* buf, i32 capacity) {
    static const char* const bases[] = { "<error>", "integer literal", "bool", "int", "uint", "float" };
    if (type.base == BMF_SHADER_BASE_STRUCT) {
        if (module && type.struct_index < module->struct_count) bmf_fmt_buf(buf, capacity, "%S", module->structs[type.struct_index]->name);
        else bmf_fmt_buf(buf, capacity, "struct");
    } else if (type.base <= BMF_SHADER_BASE_FLOAT && type.width > 1) {
        bmf_fmt_buf(buf, capacity, "%s%i", bases[type.base], (i32)type.width);
    } else {
        bmf_fmt_buf(buf, capacity, "%s", type.base <= BMF_SHADER_BASE_FLOAT ? bases[type.base] : "<error>");
    }
    return buf;
}

// ---------------------------------------------------------------- suggestions
typedef struct shader_suggestion {
    bmf_str target;
    bmf_str best;
    i32 distance;
} shader_suggestion;

static void shader_suggest_init(shader_suggestion* s, bmf_str target) {
    s->target = target;
    s->best = bmf_str_make("", 0);
    s->distance = 1 + (target.len >= 6 ? target.len / 3 : 1);   // accepted: distance below this
}

static void shader_suggest(shader_suggestion* s, bmf_str candidate) {
    if (candidate.len == 0 || bmf_str_eq(candidate, s->target)) return;
    i32 d = bmf_str_edit_distance(s->target, candidate);
    if (d >= 0 && d < s->distance) { s->distance = d; s->best = candidate; }
}

// HLSL and WGSL spellings of the language's names.
static const char* shader_known_alias(bmf_str name) {
    static const struct { const char* other; const char* bsl; } aliases[] = {
        { "frac", "fract" }, { "mix", "lerp" }, { "f16tof32", "unpack_half2" }, { "unpack2x16float", "unpack_half2" },
        { "SampleLevel", "sample_level" }, { "Sample", "sample_level" }, { "textureSampleLevel", "sample_level" },
        { "textureSample", "sample_level" }, { "sincos", "sin' and 'cos" }, { "select", "?:" }, { "fmod", "%" },
        { "vec2f", "float2" }, { "vec3f", "float3" }, { "vec4f", "float4" }, { "f32", "float" }, { "u32", "uint" }, { "i32", "int" },
    };
    for (i32 i = 0; i < (i32)(sizeof aliases / sizeof aliases[0]); i++) if (bmf_str_eq_cstr(name, aliases[i].other)) return aliases[i].bsl;
    return 0;
}

// "; did you mean 'x'?" or "" into buf.
static const char* shader_suggestion_text(const shader_suggestion* s, char* buf, i32 capacity) {
    const char* alias = shader_known_alias(s->target);
    if (alias) bmf_fmt_buf(buf, capacity, "; did you mean '%s'?", alias);
    else if (s->best.len > 0) bmf_fmt_buf(buf, capacity, "; did you mean '%S'?", s->best);
    else if (capacity > 0) buf[0] = 0;
    return buf;
}

static bmf_shader_intrinsic shader_find_intrinsic(bmf_str name) {
    if (name.len == 0) return BMF_SHADER_INTRINSIC_NONE;
    for (i32 i = 1; i < BMF_SHADER_INTRINSIC_COUNT; i++)
        if (BMF_SHADER_INTRINSIC_NAMES[i][0] == name.ptr[0] && bmf_str_eq_cstr(name, BMF_SHADER_INTRINSIC_NAMES[i])) return (bmf_shader_intrinsic)i;
    return BMF_SHADER_INTRINSIC_NONE;
}

// ---------------------------------------------------------------- names
static bmf_shader_var* shader_lookup_value(shader_checker* c, bmf_str name) {
    for (i32 i = c->local_count - 1; i >= 0; i--) if (bmf_str_eq(c->locals[i]->name, name)) return c->locals[i];
    for (i32 i = 0; i < c->global_count; i++) if (bmf_str_eq(c->globals[i]->name, name)) return c->globals[i];
    return 0;
}

static i32 shader_lookup_struct(shader_checker* c, bmf_str name, i32 count) {
    for (i32 i = 0; i < count; i++) if (bmf_str_eq(c->m->structs[i]->name, name)) return i;
    return -1;
}

// Checks that a new name is free: not reserved, not an intrinsic, not declared before (globals),
// and for locals also not a local in an enclosing scope, a struct or a function anywhere.
static b32 shader_check_new_name(shader_checker* c, bmf_str name, i32 line, i32 column, b32 local) {
    if (name.len > 0 && (name.ptr[0] == '_' || bmf_str_find(name, bmf_str_from_cstr("__"), 0) >= 0)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_RESERVED, line, column, "'%S': names starting with '_' or containing '__' are reserved for generated code", name);
        return 0;
    }
    if (shader_find_intrinsic(name) != BMF_SHADER_INTRINSIC_NONE) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_REDEFINITION, line, column, "'%S' is an intrinsic", name);
        return 0;
    }
    for (i32 i = 0; i < c->local_count; i++) {
        bmf_shader_var* v = c->locals[i];
        if (!bmf_str_eq(v->name, name)) continue;
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_REDEFINITION, line, column, "'%S' is already declared at %i:%i (no redeclaration or shadowing)", name, v->line, v->column);
        return 0;
    }
    for (i32 i = 0; i < c->name_count; i++) {
        if (!bmf_str_eq(c->names[i].name, name)) continue;
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_REDEFINITION, line, column, "'%S' is already declared at %i:%i (no redeclaration or shadowing)", name, c->names[i].line, c->names[i].column);
        return 0;
    }
    if (local) {
        for (i32 i = 0; i < c->m->function_count; i++) {
            bmf_shader_function* f = c->m->functions[i];
            if (!bmf_str_eq(f->name, name)) continue;
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_REDEFINITION, line, column, "'%S' is the name of the function at %i:%i", name, f->line, f->column);
            return 0;
        }
        for (i32 i = 0; i < c->m->struct_count; i++) {
            bmf_shader_struct* st = c->m->structs[i];
            if (!bmf_str_eq(st->name, name)) continue;
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_REDEFINITION, line, column, "'%S' is the name of the struct at %i:%i", name, st->line, st->column);
            return 0;
        }
    }
    return 1;
}

static b32 shader_add_global_name(shader_checker* c, bmf_str name, i32 line, i32 column) {
    if (!shader_check_new_name(c, name, line, column, 0)) return 0;
    if (c->name_count == SHADER_MAX_NAMES) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LIMIT, line, column, "more than %i global names", (i32)SHADER_MAX_NAMES);
        return 0;
    }
    c->names[c->name_count].name = name;
    c->names[c->name_count].line = line;
    c->names[c->name_count].column = column;
    c->name_count++;
    return 1;
}

static b32 shader_add_global_var(shader_checker* c, bmf_shader_var* v) {
    if (!shader_add_global_name(c, v->name, v->line, v->column)) return 0;
    c->globals[c->global_count++] = v;   // never more than the names
    return 1;
}

static b32 shader_add_local(shader_checker* c, bmf_shader_var* v) {
    if (!shader_check_new_name(c, v->name, v->line, v->column, 1)) return 0;
    if (c->local_count == SHADER_MAX_LOCALS) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LIMIT, v->line, v->column, "more than %i variables visible at once", (i32)SHADER_MAX_LOCALS);
        return 0;
    }
    c->locals[c->local_count++] = v;
    return 1;
}

// Resolves a struct type name (scalars and vectors are resolved by the parser).
static b32 shader_resolve_type(shader_checker* c, bmf_shader_type* type, bmf_str name, i32 line, i32 column) {
    if (type->base != BMF_SHADER_BASE_STRUCT) return 1;
    i32 index = shader_lookup_struct(c, name, c->visible_structs);
    if (index >= 0) { type->struct_index = (u16)index; return 1; }
    i32 later = shader_lookup_struct(c, name, c->m->struct_count);
    if (later >= 0) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_UNKNOWN, line, column, "struct '%S' is used before its declaration at %i:%i", name, c->m->structs[later]->line, c->m->structs[later]->column);
        return 0;
    }
    shader_suggestion s;
    shader_suggest_init(&s, name);
    for (i32 i = 0; i < c->visible_structs; i++) shader_suggest(&s, c->m->structs[i]->name);
    static const char* const builtin[] = { "bool", "int", "uint", "float", "float2", "float3", "float4", "int2", "int3", "int4", "uint2", "uint3", "uint4" };
    for (i32 i = 0; i < (i32)(sizeof builtin / sizeof builtin[0]); i++) shader_suggest(&s, bmf_str_from_cstr(builtin[i]));
    char hint[96];
    bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_UNKNOWN, line, column, "unknown type '%S'%s", name, shader_suggestion_text(&s, hint, (i32)sizeof hint));
    return 0;
}

// ---------------------------------------------------------------- literals and constants
static b32 shader_is_literal(const bmf_shader_expr* e) {
    if (e->kind == BMF_SHADER_EXPR_INT || e->kind == BMF_SHADER_EXPR_FLOAT) return 1;
    return e->kind == BMF_SHADER_EXPR_UNARY && e->op == BMF_SHADER_OP_NEG && (e->operand->kind == BMF_SHADER_EXPR_INT || e->operand->kind == BMF_SHADER_EXPR_FLOAT);
}

// Range of a constant of an integer type: [-2^31, 2^31) for int, [0, 2^32) for uint, either for
// a literal not yet typed.
static b32 shader_value_fits(u8 base, i64 v) {
    if (base == BMF_SHADER_BASE_INT) return v >= -2147483648ll && v <= 2147483647ll;
    if (base == BMF_SHADER_BASE_UINT) return v >= 0 && v <= 4294967295ll;
    return v >= -2147483648ll && v <= 4294967295ll;
}

// Gives a literal-int expression (a literal or a constant expression of literals, or a ?: of
// them) the scalar type `base`: a constant one is folded into one literal node of that type.
static void shader_coerce(shader_checker* c, bmf_shader_expr* e, u8 base) {
    if (e->type.base != BMF_SHADER_BASE_LITERAL_INT || shader_check_failed(c)) return;
    if (e->kind == BMF_SHADER_EXPR_SELECT && !e->has_value) {
        shader_coerce(c, e->operand2, base);
        shader_coerce(c, e->operand3, base);
        e->type = shader_type_make(base, 1);
        return;
    }
    BMF_ASSERT(e->has_value);
    i64 v = e->value;
    if (base == BMF_SHADER_BASE_FLOAT) {
        f32 f = (f32)v;
        if ((i64)f != v) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "integer constant %li is not exactly a float", v);
            return;
        }
        e->float_value = f;
        e->has_value = 0;   // has_value is for int, uint and bool
        e->kind = BMF_SHADER_EXPR_FLOAT;
        e->operand = e->operand2 = e->operand3 = 0;
        e->type = shader_type_make(base, 1);
        e->is_constant = 1;
        return;
    } else if (!shader_value_fits(base, v)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "integer constant %li does not fit in %s", v, base == BMF_SHADER_BASE_INT ? "int" : "uint");
        return;
    }
    e->kind = BMF_SHADER_EXPR_INT;
    e->operand = e->operand2 = e->operand3 = 0;
    e->type = shader_type_make(base, 1);
    e->is_constant = 1;
}

// Folds an integer operation on two constants (types already unified) into e->value, with the
// result range-checked for e's type. Division by zero and shifts outside 0..31 are errors.
static void shader_fold_binary(shader_checker* c, bmf_shader_expr* e) {
    i64 a = e->operand->value, b = e->operand2->value, r = 0;
    u8 base = e->type.base;
    b32 ok = 1;
    switch (e->op) {
    case BMF_SHADER_OP_ADD: ok = !__builtin_add_overflow(a, b, &r); break;
    case BMF_SHADER_OP_SUB: ok = !__builtin_sub_overflow(a, b, &r); break;
    case BMF_SHADER_OP_MUL: ok = !__builtin_mul_overflow(a, b, &r); break;
    case BMF_SHADER_OP_DIV: case BMF_SHADER_OP_MOD:
        if (b == 0) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "%s by zero", e->op == BMF_SHADER_OP_DIV ? "division" : "remainder");
            return;
        }
        r = e->op == BMF_SHADER_OP_DIV ? a / b : a % b;   // truncating, as every target
        break;
    case BMF_SHADER_OP_SHL: case BMF_SHADER_OP_SHR:
        if (b < 0 || b > 31) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "shift by %li: shifts are 0..31", b);
            return;
        }
        if (e->op == BMF_SHADER_OP_SHL) ok = !__builtin_mul_overflow(a, (i64)1 << b, &r);
        else r = a >> b;   // arithmetic for negative ints, logical for uint (values >= 0)
        break;
    case BMF_SHADER_OP_BIT_AND: case BMF_SHADER_OP_BIT_OR: case BMF_SHADER_OP_BIT_XOR: {
        // On the 32-bit pattern; signed results for int and literals, unsigned for uint.
        u32 x = (u32)(u64)a, y = (u32)(u64)b;
        u32 z = e->op == BMF_SHADER_OP_BIT_AND ? x & y : e->op == BMF_SHADER_OP_BIT_OR ? x | y : x ^ y;
        r = base == BMF_SHADER_BASE_UINT ? (i64)z : (i64)(i32)z;
        break;
    }
    default: return;
    }
    if (!ok || !shader_value_fits(base, r)) {
        char type[72];
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "constant '%s' overflows %s", BMF_SHADER_OP_TEXT[e->op],
                            bmf_shader_type_name(c->m, e->type, type, (i32)sizeof type));
        return;
    }
    e->has_value = 1;
    e->value = r;
}

// ---------------------------------------------------------------- expressions
static bmf_shader_type shader_check_expr(shader_checker* c, bmf_shader_expr* e);

static bmf_shader_type shader_none(void) { return shader_type_make(BMF_SHADER_BASE_NONE, 0); }

// Checks that an already-checked expression has type `want`, making a literal int of a scalar
// `want` that type. `what` names the place in the message ("the initializer of 'x'").
static b32 shader_expect_type(shader_checker* c, bmf_shader_expr* e, bmf_shader_type want, const char* what) {
    if (shader_check_failed(c)) return 0;
    if (e->type.base == BMF_SHADER_BASE_LITERAL_INT && want.width == 1 && (want.base == BMF_SHADER_BASE_INT || want.base == BMF_SHADER_BASE_UINT || want.base == BMF_SHADER_BASE_FLOAT))
        shader_coerce(c, e, want.base);
    if (shader_check_failed(c)) return 0;
    if (shader_type_eq(e->type, want)) return 1;
    char got[72], expected[72];
    bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "%s is %s, expected %s (no implicit conversions)", what,
                        bmf_shader_type_name(c->m, e->type, got, (i32)sizeof got), bmf_shader_type_name(c->m, want, expected, (i32)sizeof expected));
    return 0;
}

// Unifies the types of a binary operation's operands where a literal int meets a typed scalar or
// vector (the literal takes its scalar base).
static void shader_unify_literals(shader_checker* c, bmf_shader_expr* a, bmf_shader_expr* b) {
    if (a->type.base == BMF_SHADER_BASE_LITERAL_INT && b->type.base >= BMF_SHADER_BASE_INT && b->type.base <= BMF_SHADER_BASE_FLOAT) shader_coerce(c, a, b->type.base);
    else if (b->type.base == BMF_SHADER_BASE_LITERAL_INT && a->type.base >= BMF_SHADER_BASE_INT && a->type.base <= BMF_SHADER_BASE_FLOAT) shader_coerce(c, b, a->type.base);
}

// The result type of e = operand op operand2 (both checked); folds integer constants.
static bmf_shader_type shader_binary_result(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_expr* a = e->operand;
    bmf_shader_expr* b = e->operand2;
    const char* op = BMF_SHADER_OP_TEXT[e->op];
    char ta[72], tb[72];
    if (a->type.base == BMF_SHADER_BASE_STRUCT || b->type.base == BMF_SHADER_BASE_STRUCT) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%s' on a struct (%s, %s)", op,
                            bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
        return shader_none();
    }
    shader_unify_literals(c, a, b);
    if (shader_check_failed(c)) return shader_none();
    bmf_shader_type t = a->type;
    switch (e->op) {
    case BMF_SHADER_OP_ADD: case BMF_SHADER_OP_SUB: case BMF_SHADER_OP_MUL: case BMF_SHADER_OP_DIV: case BMF_SHADER_OP_MOD:
        if (!shader_is_numeric_base(a->type.base) || !shader_is_numeric_base(b->type.base)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%s' needs numbers, got %s and %s", op,
                                bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        if (e->op == BMF_SHADER_OP_MOD && (a->type.base == BMF_SHADER_BASE_FLOAT || b->type.base == BMF_SHADER_BASE_FLOAT)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%%' needs int or uint operands (no float remainder)");
            return shader_none();
        }
        // Same type, or a vector and a scalar of its base (the scalar applies to every component).
        if (shader_type_eq(a->type, b->type)) t = a->type;
        else if (a->type.base == b->type.base && b->type.width == 1) t = a->type;
        else if (a->type.base == b->type.base && a->type.width == 1) t = b->type;
        else {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "operands of '%s' have different types: %s and %s", op,
                                bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        break;
    case BMF_SHADER_OP_SHL: case BMF_SHADER_OP_SHR: case BMF_SHADER_OP_BIT_AND: case BMF_SHADER_OP_BIT_OR: case BMF_SHADER_OP_BIT_XOR:
        if (!shader_is_integer_base(a->type.base) || !shader_is_integer_base(b->type.base)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%s' needs int or uint operands, got %s and %s", op,
                                bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        if (!shader_type_eq(a->type, b->type)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "operands of '%s' have different types: %s and %s", op,
                                bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        if ((e->op == BMF_SHADER_OP_SHL || e->op == BMF_SHADER_OP_SHR) && b->has_value && (b->value < 0 || b->value > 31)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "shift by %li: shifts are 0..31", b->value);
            return shader_none();
        }
        break;
    case BMF_SHADER_OP_AND: case BMF_SHADER_OP_OR:
        if (!shader_type_eq(a->type, shader_type_make(BMF_SHADER_BASE_BOOL, 1)) || !shader_type_eq(b->type, shader_type_make(BMF_SHADER_BASE_BOOL, 1))) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%s' needs bool operands, got %s and %s", op,
                                bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        t = shader_type_make(BMF_SHADER_BASE_BOOL, 1);
        break;
    default: {   // comparisons
        if (a->type.base == BMF_SHADER_BASE_LITERAL_INT && b->type.base == BMF_SHADER_BASE_LITERAL_INT) {
            shader_coerce(c, a, BMF_SHADER_BASE_INT);
            shader_coerce(c, b, BMF_SHADER_BASE_INT);
            if (shader_check_failed(c)) return shader_none();
        }
        b32 ordered = e->op != BMF_SHADER_OP_EQ && e->op != BMF_SHADER_OP_NE;
        if (a->type.width != 1 || b->type.width != 1 || !shader_is_value_base(a->type.base) || (ordered && a->type.base == BMF_SHADER_BASE_BOOL)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%s' compares two %sscalars, got %s and %s (compare vectors component by component)", op,
                                ordered ? "int, uint or float " : "", bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        if (!shader_type_eq(a->type, b->type)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "operands of '%s' have different types: %s and %s", op,
                                bmf_shader_type_name(c->m, a->type, ta, (i32)sizeof ta), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
            return shader_none();
        }
        e->type = shader_type_make(BMF_SHADER_BASE_BOOL, 1);
        e->is_constant = (u8)(a->is_constant && b->is_constant);
        if (a->has_value && b->has_value) {
            i64 x = a->value, y = b->value;
            b32 r = e->op == BMF_SHADER_OP_EQ ? x == y : e->op == BMF_SHADER_OP_NE ? x != y : e->op == BMF_SHADER_OP_LT ? x < y
                  : e->op == BMF_SHADER_OP_LE ? x <= y : e->op == BMF_SHADER_OP_GT ? x > y : x >= y;
            e->has_value = 1;
            e->value = r;
        }
        return e->type;
    }
    }
    e->type = t;
    e->is_constant = (u8)(a->is_constant && b->is_constant);
    if (a->has_value && b->has_value && shader_is_integer_base(t.base) && t.width == 1) shader_fold_binary(c, e);
    if (e->op == BMF_SHADER_OP_AND || e->op == BMF_SHADER_OP_OR) {
        if (a->has_value && b->has_value) {
            e->has_value = 1;
            e->value = e->op == BMF_SHADER_OP_AND ? (a->value && b->value) : (a->value || b->value);
        }
    }
    if ((e->op == BMF_SHADER_OP_DIV || e->op == BMF_SHADER_OP_MOD) && shader_is_integer_base(t.base) && b->has_value && b->value == 0 && !shader_check_failed(c))
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "%s by zero", e->op == BMF_SHADER_OP_DIV ? "division" : "remainder");
    return shader_check_failed(c) ? shader_none() : t;
}

// Records a read of a global for the current function's resource masks.
static void shader_note_use(shader_checker* c, bmf_shader_var* v) {
    v->used = 1;
    bmf_shader_function* f = c->function;
    if (!f) return;
    if (v->kind == BMF_SHADER_VAR_UNIFORM) f->uniform_mask |= 1u << v->slot;
    else if (v->kind == BMF_SHADER_VAR_TEXTURE) f->texture_mask |= 1u << v->slot;
    else if (v->kind == BMF_SHADER_VAR_SAMPLER) f->sampler_mask |= 1u << v->slot;
}

static void shader_error_unknown_identifier(shader_checker* c, bmf_shader_expr* e) {
    shader_suggestion s;
    shader_suggest_init(&s, e->name);
    for (i32 i = 0; i < c->local_count; i++) shader_suggest(&s, c->locals[i]->name);
    for (i32 i = 0; i < c->global_count; i++) shader_suggest(&s, c->globals[i]->name);
    char hint[96];
    bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_UNKNOWN, e->line, e->column, "unknown identifier '%S'%s", e->name, shader_suggestion_text(&s, hint, (i32)sizeof hint));
}

static bmf_shader_type shader_check_name(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_var* v = shader_lookup_value(c, e->name);
    if (!v) {
        for (i32 i = 0; i < c->m->function_count; i++)
            if (bmf_str_eq(c->m->functions[i]->name, e->name)) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%S' is a function: call it", e->name);
                return shader_none();
            }
        if (shader_find_intrinsic(e->name) != BMF_SHADER_INTRINSIC_NONE) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%S' is an intrinsic: call it", e->name);
            return shader_none();
        }
        if (shader_lookup_struct(c, e->name, c->m->struct_count) >= 0) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%S' is a struct type, not a value", e->name);
            return shader_none();
        }
        shader_error_unknown_identifier(c, e);
        return shader_none();
    }
    if (v->kind == BMF_SHADER_VAR_TEXTURE || v->kind == BMF_SHADER_VAR_SAMPLER) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "%s '%S' can only be an argument of sample_level",
                            v->kind == BMF_SHADER_VAR_TEXTURE ? "texture2d" : "sampler", e->name);
        return shader_none();
    }
    e->var = v;
    shader_note_use(c, v);
    e->type = v->type;
    if (v->kind == BMF_SHADER_VAR_CONST) {
        e->is_constant = 1;
        e->has_value = v->has_const_value;
        e->value = v->const_value;
    }
    return e->type;
}

// operand.name: a struct member or a swizzle of a vector.
static bmf_shader_type shader_check_member(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_type base = shader_check_expr(c, e->operand);
    if (shader_check_failed(c)) return shader_none();
    char tn[72];
    if (base.base == BMF_SHADER_BASE_STRUCT) {
        bmf_shader_struct* st = c->m->structs[base.struct_index];
        for (i32 i = 0; i < st->member_count; i++) {
            if (!bmf_str_eq(st->members[i].name, e->name)) continue;
            e->member_index = i;
            e->type = st->members[i].type;
            return e->type;
        }
        shader_suggestion s;
        shader_suggest_init(&s, e->name);
        for (i32 i = 0; i < st->member_count; i++) shader_suggest(&s, st->members[i].name);
        char hint[96];
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_UNKNOWN, e->line, e->column, "no member '%S' in struct '%S'%s", e->name, st->name, shader_suggestion_text(&s, hint, (i32)sizeof hint));
        return shader_none();
    }
    if (base.width < 2 || !shader_is_value_base(base.base)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "%s has no members or components ('.%S')", bmf_shader_type_name(c->m, base, tn, (i32)sizeof tn), e->name);
        return shader_none();
    }
    // Swizzle: 1..4 of x y z w, or of r g b a, each below the vector's width.
    i32 set = -1;
    b32 ok = e->name.len >= 1 && e->name.len <= 4;
    for (i32 i = 0; i < e->name.len && ok; i++) {
        u8 ch = e->name.ptr[i];
        i32 component = ch == 'x' ? 0 : ch == 'y' ? 1 : ch == 'z' ? 2 : ch == 'w' ? 3 : ch == 'r' ? 0 : ch == 'g' ? 1 : ch == 'b' ? 2 : ch == 'a' ? 3 : -1;
        i32 this_set = (ch == 'x' || ch == 'y' || ch == 'z' || ch == 'w') ? 0 : 1;
        if (component < 0 || component >= base.width || (set >= 0 && set != this_set)) { ok = 0; break; }
        set = this_set;
        e->swizzle[i] = (u8)component;
    }
    if (!ok) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_UNKNOWN, e->line, e->column,
                            "invalid swizzle '.%S' of %s (1 to 4 of x y z w or of r g b a, within the vector)", e->name, bmf_shader_type_name(c->m, base, tn, (i32)sizeof tn));
        return shader_none();
    }
    e->kind = BMF_SHADER_EXPR_SWIZZLE;
    e->swizzle_count = (u8)e->name.len;
    e->type = shader_type_make(base.base, e->swizzle_count);
    e->is_constant = e->operand->is_constant;
    return e->type;
}

static bmf_shader_type shader_check_unary(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_type t = shader_check_expr(c, e->operand);
    if (shader_check_failed(c)) return shader_none();
    char tn[72];
    bmf_shader_expr* x = e->operand;
    if (e->op == BMF_SHADER_OP_NEG) {
        if (!(t.base == BMF_SHADER_BASE_LITERAL_INT || t.base == BMF_SHADER_BASE_INT || t.base == BMF_SHADER_BASE_FLOAT)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "unary '-' needs int or float, got %s", bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn));
            return shader_none();
        }
        if (x->has_value) {
            e->has_value = 1;
            e->value = -x->value;
            if (!shader_value_fits(t.base, e->value)) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "constant '-' overflows %s", bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn));
                return shader_none();
            }
        }
    } else if (e->op == BMF_SHADER_OP_NOT) {
        if (!shader_type_eq(t, shader_type_make(BMF_SHADER_BASE_BOOL, 1))) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'!' needs a bool, got %s", bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn));
            return shader_none();
        }
        if (x->has_value) { e->has_value = 1; e->value = !x->value; }
    } else {
        if (!shader_is_integer_base(t.base)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'~' needs int or uint, got %s", bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn));
            return shader_none();
        }
        if (x->has_value) {
            e->has_value = 1;
            e->value = t.base == BMF_SHADER_BASE_UINT ? (i64)(u32)~(u32)(u64)x->value : (i64)(i32)~(u32)(u64)x->value;
        }
    }
    e->type = t;
    e->is_constant = x->is_constant;
    return t;
}

static bmf_shader_type shader_check_select(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_type condition = shader_check_expr(c, e->operand);
    if (shader_check_failed(c)) return shader_none();
    char tn[72], tb[72];
    if (!shader_type_eq(condition, shader_type_make(BMF_SHADER_BASE_BOOL, 1))) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->operand->line, e->operand->column, "the condition of '?:' is %s, expected bool",
                            bmf_shader_type_name(c->m, condition, tn, (i32)sizeof tn));
        return shader_none();
    }
    c->select_depth++;
    shader_check_expr(c, e->operand2);
    if (!shader_check_failed(c)) shader_check_expr(c, e->operand3);
    c->select_depth--;
    if (shader_check_failed(c)) return shader_none();
    bmf_shader_expr* a = e->operand2;
    bmf_shader_expr* b = e->operand3;
    shader_unify_literals(c, a, b);
    if (shader_check_failed(c)) return shader_none();
    if (!shader_type_eq(a->type, b->type)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "the branches of '?:' have different types: %s and %s",
                            bmf_shader_type_name(c->m, a->type, tn, (i32)sizeof tn), bmf_shader_type_name(c->m, b->type, tb, (i32)sizeof tb));
        return shader_none();
    }
    if (!shader_is_value_base(a->type.base) && a->type.base != BMF_SHADER_BASE_LITERAL_INT) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'?:' selects scalars or vectors, not %s", bmf_shader_type_name(c->m, a->type, tn, (i32)sizeof tn));
        return shader_none();
    }
    e->type = a->type;
    e->is_constant = (u8)(e->operand->is_constant && a->is_constant && b->is_constant);
    if (e->operand->has_value && a->has_value && b->has_value) {
        e->has_value = 1;
        e->value = e->operand->value ? a->value : b->value;
    }
    return e->type;
}

static bmf_shader_type shader_check_call(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_module* m = c->m;
    if (shader_lookup_struct(c, e->name, m->struct_count) >= 0) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%S' is a struct: structs have no constructors (declare a variable and assign its members)", e->name);
        return shader_none();
    }
    bmf_shader_function* f = 0;
    for (i32 i = 0; i < m->function_count; i++) if (bmf_str_eq(m->functions[i]->name, e->name)) { f = m->functions[i]; break; }
    if (!f) {
        if (shader_lookup_value(c, e->name)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%S' is not a function", e->name);
            return shader_none();
        }
        shader_suggestion s;
        shader_suggest_init(&s, e->name);
        for (i32 i = 0; i < m->function_count; i++) shader_suggest(&s, m->functions[i]->name);
        for (i32 i = 1; i < BMF_SHADER_INTRINSIC_COUNT; i++) shader_suggest(&s, bmf_str_from_cstr(BMF_SHADER_INTRINSIC_NAMES[i]));
        char hint[96];
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_UNKNOWN, e->line, e->column, "unknown function '%S'%s", e->name, shader_suggestion_text(&s, hint, (i32)sizeof hint));
        return shader_none();
    }
    if (!c->function) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, e->line, e->column, "a const value cannot call '%S' (constants are literals, consts, operators, constructors, swizzles)", e->name);
        return shader_none();
    }
    if (f == c->function) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_RECURSION, e->line, e->column, "'%S' calls itself: recursion is not allowed", e->name);
        return shader_none();
    }
    if (f->index > c->function->index) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_RECURSION, e->line, e->column,
                            "'%S' is defined below, at %i:%i: define functions before their callers (this rules out recursion)", e->name, f->line, f->column);
        return shader_none();
    }
    if (f->stage != BMF_SHADER_STAGE_NONE) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->line, e->column, "'%S' is an entry point: it cannot be called", e->name);
        return shader_none();
    }
    if (c->select_depth > 0) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TERNARY, e->line, e->column, "a branch of '?:' calls '%S': both branches are evaluated (WGSL select), so call it before the '?:'", e->name);
        return shader_none();
    }
    if (e->arg_count != f->param_count) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ARITY, e->line, e->column, "'%S' takes %i argument%s, got %i", e->name, f->param_count, f->param_count == 1 ? "" : "s", e->arg_count);
        return shader_none();
    }
    for (i32 i = 0; i < e->arg_count; i++) {
        shader_check_expr(c, e->args[i]);
        char what[120];
        bmf_fmt_buf(what, (i32)sizeof what, "argument %i of '%S'", i + 1, e->name);
        if (!shader_expect_type(c, e->args[i], f->params[i]->type, what)) return shader_none();
    }
    e->function = f;
    if (c->function) c->function->calls |= 1ull << f->index;
    e->type = f->return_type;
    return e->type;
}

// The intrinsic table: argument count, allowed bases of T (bit per base) and the result.
enum { SHADER_K_FLOAT = 1, SHADER_K_INT = 2, SHADER_K_UINT = 4 };
enum { SHADER_R_SAME = 0, SHADER_R_FLOAT = 1 };
static const struct { u8 args; u8 kinds; u8 result; u8 vectors_only; } SHADER_INTRINSICS[BMF_SHADER_INTRINSIC_COUNT] = {
    { 0, 0, 0, 0 },
    { 1, SHADER_K_FLOAT | SHADER_K_INT, SHADER_R_SAME, 0 },                     // abs
    { 2, SHADER_K_FLOAT | SHADER_K_INT | SHADER_K_UINT, SHADER_R_SAME, 0 },     // min
    { 2, SHADER_K_FLOAT | SHADER_K_INT | SHADER_K_UINT, SHADER_R_SAME, 0 },     // max
    { 3, SHADER_K_FLOAT | SHADER_K_INT | SHADER_K_UINT, SHADER_R_SAME, 0 },     // clamp
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // saturate
    { 3, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // lerp
    { 1, SHADER_K_FLOAT, SHADER_R_FLOAT, 0 },                                   // length
    { 2, SHADER_K_FLOAT, SHADER_R_FLOAT, 1 },                                   // dot
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // sqrt
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // sin
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // cos
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // floor
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // ceil
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // fract
    { 1, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // sign
    { 2, SHADER_K_FLOAT, SHADER_R_SAME, 0 },                                    // step
    { 1, 0, 0, 0 },                                                             // unpack_half2 (own rule)
    { 4, 0, 0, 0 },                                                             // sample_level (own rule)
};

// Argument `index` of sample_level must name a resource of `kind`.
static bmf_shader_var* shader_resource_arg(shader_checker* c, bmf_shader_expr* e, i32 index, u8 kind) {
    bmf_shader_expr* arg = e->args[index];
    bmf_shader_var* v = arg->kind == BMF_SHADER_EXPR_NAME ? shader_lookup_value(c, arg->name) : 0;
    if (!v && arg->kind == BMF_SHADER_EXPR_NAME) {
        shader_error_unknown_identifier(c, arg);
        return 0;
    }
    if (!v || v->kind != kind) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, arg->line, arg->column, "argument %i of 'sample_level' must be a %s", index + 1, kind == BMF_SHADER_VAR_TEXTURE ? "texture2d" : "sampler");
        return 0;
    }
    arg->var = v;
    arg->type = shader_type_make(BMF_SHADER_BASE_NONE, 0);   // resources have no value type
    shader_note_use(c, v);
    return v;
}

static bmf_shader_type shader_check_intrinsic(shader_checker* c, bmf_shader_expr* e, bmf_shader_intrinsic which) {
    e->kind = BMF_SHADER_EXPR_INTRINSIC;
    e->intrinsic = (u8)which;
    const char* name = BMF_SHADER_INTRINSIC_NAMES[which];
    i32 want_args = SHADER_INTRINSICS[which].args;
    if (e->arg_count != want_args) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ARITY, e->line, e->column, "'%s' takes %i argument%s, got %i", name, want_args, want_args == 1 ? "" : "s", e->arg_count);
        return shader_none();
    }
    char what[96];
    if (which == BMF_SHADER_INTRINSIC_SAMPLE_LEVEL) {
        if (c->select_depth > 0) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TERNARY, e->line, e->column, "a branch of '?:' samples a texture: both branches are evaluated (WGSL select), so sample before the '?:'");
            return shader_none();
        }
        if (!shader_resource_arg(c, e, 0, BMF_SHADER_VAR_TEXTURE) || !shader_resource_arg(c, e, 1, BMF_SHADER_VAR_SAMPLER)) return shader_none();
        shader_check_expr(c, e->args[2]);
        if (!shader_expect_type(c, e->args[2], shader_type_make(BMF_SHADER_BASE_FLOAT, 2), "argument 3 of 'sample_level' (the uv)")) return shader_none();
        shader_check_expr(c, e->args[3]);
        if (!shader_expect_type(c, e->args[3], shader_type_make(BMF_SHADER_BASE_FLOAT, 1), "argument 4 of 'sample_level' (the level)")) return shader_none();
        e->type = shader_type_make(BMF_SHADER_BASE_FLOAT, 4);
        return e->type;
    }
    if (which == BMF_SHADER_INTRINSIC_UNPACK_HALF2) {
        shader_check_expr(c, e->args[0]);
        if (!shader_expect_type(c, e->args[0], shader_type_make(BMF_SHADER_BASE_UINT, 1), "argument 1 of 'unpack_half2'")) return shader_none();
        e->type = shader_type_make(BMF_SHADER_BASE_FLOAT, 2);
        e->is_constant = e->args[0]->is_constant;
        return e->type;
    }
    // Generic T: the type of the first argument that is not a literal (else the first one's).
    for (i32 i = 0; i < e->arg_count; i++) {
        shader_check_expr(c, e->args[i]);
        if (shader_check_failed(c)) return shader_none();
    }
    i32 lead = 0;
    while (lead < e->arg_count && shader_is_literal(e->args[lead])) lead++;
    if (lead == e->arg_count) lead = 0;
    bmf_shader_expr* first = e->args[lead];
    if (first->type.base == BMF_SHADER_BASE_LITERAL_INT) shader_coerce(c, first, (SHADER_INTRINSICS[which].kinds & SHADER_K_INT) ? BMF_SHADER_BASE_INT : BMF_SHADER_BASE_FLOAT);
    if (shader_check_failed(c)) return shader_none();
    bmf_shader_type t = first->type;
    u8 kinds = SHADER_INTRINSICS[which].kinds;
    u8 kind = t.base == BMF_SHADER_BASE_FLOAT ? SHADER_K_FLOAT : t.base == BMF_SHADER_BASE_INT ? SHADER_K_INT : t.base == BMF_SHADER_BASE_UINT ? SHADER_K_UINT : 0;
    char tn[72];
    if (!(kinds & kind) || (SHADER_INTRINSICS[which].vectors_only && t.width < 2)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, first->line, first->column, "'%s' takes %s%s%s%s, got %s", name,
                            SHADER_INTRINSICS[which].vectors_only ? "vectors of " : "", (kinds & SHADER_K_FLOAT) ? "float" : "",
                            (kinds & SHADER_K_INT) ? ", int" : "", (kinds & SHADER_K_UINT) ? " or uint" : "", bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn));
        return shader_none();
    }
    for (i32 i = 0; i < e->arg_count; i++) {
        bmf_shader_expr* arg = e->args[i];
        bmf_fmt_buf(what, (i32)sizeof what, "argument %i of '%s'", i + 1, name);
        if (t.width > 1 && shader_is_literal(arg) && arg->type.width == 1) {
            // A scalar literal where T is a vector: becomes T(literal), explicitly in the AST.
            if (!shader_expect_type(c, arg, shader_type_make(t.base, 1), what)) return shader_none();
            bmf_shader_expr* splat = (bmf_shader_expr*)bmf_arena_push_zero(c->arena, (i64)sizeof *splat, 8);
            splat->kind = BMF_SHADER_EXPR_CONSTRUCT;
            splat->line = arg->line;
            splat->column = arg->column;
            splat->construct_type = t;
            splat->type = t;
            splat->is_constant = 1;
            splat->args = (bmf_shader_expr**)bmf_arena_push_aligned(c->arena, (i64)sizeof(bmf_shader_expr*), 8);
            splat->args[0] = arg;
            splat->arg_count = 1;
            e->args[i] = splat;
            continue;
        }
        if (!shader_expect_type(c, arg, t, what)) return shader_none();
    }
    e->type = SHADER_INTRINSICS[which].result == SHADER_R_FLOAT ? shader_type_make(BMF_SHADER_BASE_FLOAT, 1) : t;
    return e->type;
}

// type(args): a conversion (one scalar or vector of another base), a splat (one scalar) or the
// components in order (their widths sum to the type's width).
static bmf_shader_type shader_check_construct(shader_checker* c, bmf_shader_expr* e) {
    bmf_shader_type t = e->construct_type;
    char tn[72], an[72];
    bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn);
    if (e->arg_count == 0) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ARITY, e->line, e->column, "'%s(...)' needs arguments", tn);
        return shader_none();
    }
    b32 constant = 1;
    for (i32 i = 0; i < e->arg_count; i++) {
        shader_check_expr(c, e->args[i]);
        if (shader_check_failed(c)) return shader_none();
        if (e->args[i]->type.base == BMF_SHADER_BASE_STRUCT) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, e->args[i]->line, e->args[i]->column, "argument %i of '%s(...)' is the struct %s", i + 1, tn,
                                bmf_shader_type_name(c->m, e->args[i]->type, an, (i32)sizeof an));
            return shader_none();
        }
        constant = constant && e->args[i]->is_constant;
    }
    e->type = t;
    e->is_constant = (u8)constant;
    if (e->arg_count == 1) {
        bmf_shader_expr* a = e->args[0];
        if (a->type.base == BMF_SHADER_BASE_LITERAL_INT) {
            if (t.base == BMF_SHADER_BASE_BOOL) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, a->line, a->column, "no conversion from an integer literal to %s: write true or false", tn);
                return shader_none();
            }
            shader_coerce(c, a, t.base);
            if (shader_check_failed(c)) return shader_none();
        }
        if (a->type.width == 1 || a->type.width == t.width) {
            if (a->type.base != t.base && (a->type.base == BMF_SHADER_BASE_BOOL || t.base == BMF_SHADER_BASE_BOOL)) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, a->line, a->column, "no conversion between %s and %s: use a comparison or '?:'",
                                    bmf_shader_type_name(c->m, a->type, an, (i32)sizeof an), tn);
                return shader_none();
            }
            if (a->type.width == 1 && a->type.base != t.base && t.width > 1) {
                char sn[72];
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, a->line, a->column, "'%s(x)' splats a %s scalar, got %s: convert it first", tn,
                                    bmf_shader_type_name(c->m, shader_type_make(t.base, 1), sn, (i32)sizeof sn), bmf_shader_type_name(c->m, a->type, an, (i32)sizeof an));
                return shader_none();
            }
            if (t.width == 1 && a->has_value && t.base != BMF_SHADER_BASE_FLOAT && a->type.base != BMF_SHADER_BASE_FLOAT) {
                if (!shader_value_fits(t.base, a->value) && t.base != BMF_SHADER_BASE_BOOL) {
                    // int(-1u)-style conversions of constants wrap like the GPU does.
                    e->value = t.base == BMF_SHADER_BASE_UINT ? (i64)(u32)(u64)a->value : (i64)(i32)(u32)(u64)a->value;
                } else {
                    e->value = a->value;
                }
                e->has_value = 1;
            }
            return t;
        }
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, a->line, a->column, "'%s(...)' cannot be made from one %s", tn, bmf_shader_type_name(c->m, a->type, an, (i32)sizeof an));
        return shader_none();
    }
    i32 components = 0;
    for (i32 i = 0; i < e->arg_count; i++) {
        bmf_shader_expr* a = e->args[i];
        char what[96];
        bmf_fmt_buf(what, (i32)sizeof what, "argument %i of '%s(...)'", i + 1, tn);
        if (a->type.base == BMF_SHADER_BASE_LITERAL_INT) {
            if (!shader_expect_type(c, a, shader_type_make(t.base, 1), what)) return shader_none();
        }
        if (a->type.base != t.base) {
            char sn[72];
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, a->line, a->column, "%s is %s, expected %s components (convert it first)", what,
                                bmf_shader_type_name(c->m, a->type, an, (i32)sizeof an), bmf_shader_type_name(c->m, shader_type_make(t.base, 1), sn, (i32)sizeof sn));
            return shader_none();
        }
        components += a->type.width;
    }
    if (components != t.width) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ARITY, e->line, e->column, "'%s(...)' needs %i components, got %i", tn, (i32)t.width, components);
        return shader_none();
    }
    return t;
}

static bmf_shader_type shader_check_expr(shader_checker* c, bmf_shader_expr* e) {
    if (shader_check_failed(c)) return shader_none();
    switch (e->kind) {
    case BMF_SHADER_EXPR_INT:
        if (e->type.base != BMF_SHADER_BASE_UINT) e->type = shader_type_make(BMF_SHADER_BASE_LITERAL_INT, 1);   // a `u` literal is uint already
        e->type.width = 1;
        e->is_constant = 1;
        e->has_value = 1;
        e->value = (i64)e->int_value;
        return e->type;
    case BMF_SHADER_EXPR_FLOAT:
        e->type = shader_type_make(BMF_SHADER_BASE_FLOAT, 1);
        e->is_constant = 1;
        return e->type;
    case BMF_SHADER_EXPR_BOOL:
        e->type = shader_type_make(BMF_SHADER_BASE_BOOL, 1);
        e->is_constant = 1;
        e->has_value = 1;
        e->value = (i64)e->int_value;
        return e->type;
    case BMF_SHADER_EXPR_NAME: return shader_check_name(c, e);
    case BMF_SHADER_EXPR_MEMBER: return shader_check_member(c, e);
    case BMF_SHADER_EXPR_UNARY: return shader_check_unary(c, e);
    case BMF_SHADER_EXPR_BINARY:
        shader_check_expr(c, e->operand);
        shader_check_expr(c, e->operand2);
        if (shader_check_failed(c)) return shader_none();
        return shader_binary_result(c, e);
    case BMF_SHADER_EXPR_SELECT: return shader_check_select(c, e);
    case BMF_SHADER_EXPR_CALL: {
        bmf_shader_intrinsic which = shader_find_intrinsic(e->name);
        return which != BMF_SHADER_INTRINSIC_NONE ? shader_check_intrinsic(c, e, which) : shader_check_call(c, e);
    }
    case BMF_SHADER_EXPR_CONSTRUCT: return shader_check_construct(c, e);
    default:
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SYNTAX, e->line, e->column, "unexpected expression");
        return shader_none();
    }
}

// Every expression that reaches a declaration, assignment or return must end up typed: a literal
// int left alone (`1 < 2` is typed int by the comparison) becomes int.
static void shader_default_literal(shader_checker* c, bmf_shader_expr* e) {
    if (e->type.base == BMF_SHADER_BASE_LITERAL_INT) shader_coerce(c, e, BMF_SHADER_BASE_INT);
}

// ---------------------------------------------------------------- statements
static void shader_check_stmt(shader_checker* c, bmf_shader_stmt* s);

static b32 shader_stmt_returns(const bmf_shader_stmt* s) {
    if (!s) return 0;
    if (s->kind == BMF_SHADER_STMT_RETURN) return 1;
    if (s->kind == BMF_SHADER_STMT_IF) return s->second && shader_stmt_returns(s->first) && shader_stmt_returns(s->second);
    if (s->kind == BMF_SHADER_STMT_BLOCK) {
        for (const bmf_shader_stmt* x = s->first; x; x = x->next) if (shader_stmt_returns(x)) return 1;
    }
    return 0;
}

static void shader_check_var_stmt(shader_checker* c, bmf_shader_var* v) {
    if (!shader_resolve_type(c, &v->type, v->type_name, v->type_line, v->type_column)) return;
    if (v->kind == BMF_SHADER_VAR_LOCAL_CONST && !v->init) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SYNTAX, v->line, v->column, "const '%S' needs a value", v->name);
        return;
    }
    if (v->init) {
        shader_check_expr(c, v->init);
        char what[120];
        bmf_fmt_buf(what, (i32)sizeof what, "the value of '%S'", v->name);
        if (!shader_expect_type(c, v->init, v->type, what)) return;
    }
    shader_add_local(c, v);
}

// Checks that `target` (checked) can be assigned and marks parameters assigned.
static void shader_check_lvalue(shader_checker* c, bmf_shader_expr* target) {
    bmf_shader_expr* e = target;
    for (;;) {
        if (e->kind == BMF_SHADER_EXPR_SWIZZLE) {
            if (e->swizzle_count != 1) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ASSIGN, e->line, e->column, "assign one component or the whole vector, not '.%S' (WGSL has no swizzle assignment)", e->name);
                return;
            }
            e = e->operand;
            continue;
        }
        if (e->kind == BMF_SHADER_EXPR_MEMBER) { e = e->operand; continue; }
        break;
    }
    if (e->kind != BMF_SHADER_EXPR_NAME || !e->var) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ASSIGN, e->line, e->column, "cannot assign to this expression (assign a variable, a member or one component)");
        return;
    }
    bmf_shader_var* v = e->var;
    switch (v->kind) {
    case BMF_SHADER_VAR_LOCAL: break;
    case BMF_SHADER_VAR_PARAM: v->assigned = 1; break;
    case BMF_SHADER_VAR_CONST: case BMF_SHADER_VAR_LOCAL_CONST:
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ASSIGN, e->line, e->column, "cannot assign to const '%S'", v->name);
        return;
    case BMF_SHADER_VAR_UNIFORM:
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ASSIGN, e->line, e->column, "cannot assign to uniform member '%S'", v->name);
        return;
    case BMF_SHADER_VAR_COUNTER:
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ASSIGN, e->line, e->column, "cannot assign to the loop counter '%S'", v->name);
        return;
    default:
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_ASSIGN, e->line, e->column, "cannot assign to '%S'", v->name);
        return;
    }
    v->assigned = 1;
}

static void shader_check_assign(shader_checker* c, bmf_shader_stmt* s) {
    shader_check_expr(c, s->target);
    if (shader_check_failed(c)) return;
    shader_check_lvalue(c, s->target);
    if (shader_check_failed(c)) return;
    shader_check_expr(c, s->value);
    if (shader_check_failed(c)) return;
    if (s->op == BMF_SHADER_OP_NONE) {
        shader_expect_type(c, s->value, s->target->type, "the assigned value");
        return;
    }
    // x op= v: x op v must have x's type. The operation is checked on a scratch node; folding does
    // not apply (x is a variable).
    bmf_shader_expr scratch;
    bmf_memset(&scratch, 0, sizeof scratch);
    scratch.kind = BMF_SHADER_EXPR_BINARY;
    scratch.op = s->op;
    scratch.line = s->line;
    scratch.column = s->column;
    scratch.operand = s->target;
    scratch.operand2 = s->value;
    bmf_shader_type result = shader_binary_result(c, &scratch);
    if (shader_check_failed(c)) return;
    if (!shader_type_eq(result, s->target->type)) {
        char rn[72], tn[72];
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, s->line, s->column, "'%s=' gives %s, but the target is %s", BMF_SHADER_OP_TEXT[s->op],
                            bmf_shader_type_name(c->m, result, rn, (i32)sizeof rn), bmf_shader_type_name(c->m, s->target->type, tn, (i32)sizeof tn));
    }
}

// for (int|uint i = start; i <op> bound; i++ | i-- | i += step | i -= step): every part constant;
// the trip count is computed here (at most BMF_SHADER_MAX_LOOP_ITERATIONS).
static void shader_check_for(shader_checker* c, bmf_shader_stmt* s) {
    i32 scope = c->local_count;
    bmf_shader_var* counter = s->var;
    char tn[72];
    if (counter->type.width != 1 || (counter->type.base != BMF_SHADER_BASE_INT && counter->type.base != BMF_SHADER_BASE_UINT)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, counter->type_line, counter->type_column, "the loop counter is int or uint, not %s",
                            bmf_shader_type_name(c->m, counter->type, tn, (i32)sizeof tn));
        return;
    }
    shader_check_expr(c, counter->init);
    if (!shader_expect_type(c, counter->init, counter->type, "the loop start")) return;
    if (!counter->init->has_value) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, counter->init->line, counter->init->column, "the loop start must be a constant: loops have compile-time bounds");
        return;
    }
    if (!shader_add_local(c, counter)) return;
    // Condition: counter <op> constant.
    bmf_shader_expr* condition = s->condition;
    shader_check_expr(c, condition);
    if (shader_check_failed(c)) return;
    b32 shape = condition->kind == BMF_SHADER_EXPR_BINARY && condition->op >= BMF_SHADER_OP_NE && condition->op <= BMF_SHADER_OP_GE &&
                condition->operand->kind == BMF_SHADER_EXPR_NAME && condition->operand->var == counter;
    if (!shape) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, condition->line, condition->column, "the loop condition compares the counter with a bound: '%S < N' (<, <=, >, >= or !=)", counter->name);
        return;
    }
    if (!condition->operand2->has_value) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, condition->operand2->line, condition->operand2->column, "the loop bound must be a constant: loops have compile-time bounds");
        return;
    }
    // Step: counter += constant (i++ is i += 1).
    bmf_shader_stmt* step = s->step;
    b32 step_shape = step->target->kind == BMF_SHADER_EXPR_NAME && bmf_str_eq(step->target->name, counter->name) &&
                     (step->op == BMF_SHADER_OP_ADD || step->op == BMF_SHADER_OP_SUB);
    if (!step_shape) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, step->line, step->column, "the loop step is '%S++', '%S--', '%S += C' or '%S -= C'", counter->name, counter->name, counter->name, counter->name);
        return;
    }
    shader_check_expr(c, step->target);
    shader_check_expr(c, step->value);
    if (!shader_expect_type(c, step->value, counter->type, "the loop step")) return;
    if (!step->value->has_value || step->value->value == 0) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, step->value->line, step->value->column, "the loop step must be a nonzero constant");
        return;
    }
    i64 value = counter->init->value;
    i64 bound = condition->operand2->value;
    i64 delta = step->op == BMF_SHADER_OP_ADD ? step->value->value : -step->value->value;
    i32 trips = 0;
    for (;;) {
        u8 op = condition->op;
        b32 go = op == BMF_SHADER_OP_LT ? value < bound : op == BMF_SHADER_OP_LE ? value <= bound : op == BMF_SHADER_OP_GT ? value > bound
               : op == BMF_SHADER_OP_GE ? value >= bound : value != bound;
        if (!go) break;
        if (++trips > BMF_SHADER_MAX_LOOP_ITERATIONS) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, s->line, s->column, "the loop runs more than %i times (or never ends)", (i32)BMF_SHADER_MAX_LOOP_ITERATIONS);
            return;
        }
        value += delta;
        if (!shader_value_fits(counter->type.base, value)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LOOP, s->line, s->column, "the loop counter leaves the %s range", counter->type.base == BMF_SHADER_BASE_INT ? "int" : "uint");
            return;
        }
    }
    s->trip_count = trips;
    shader_check_stmt(c, s->first);
    c->local_count = scope;
}

static void shader_check_stmt(shader_checker* c, bmf_shader_stmt* s) {
    if (shader_check_failed(c) || !s) return;
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK: {
        i32 scope = c->local_count;
        for (bmf_shader_stmt* x = s->first; x && !shader_check_failed(c); x = x->next) {
            shader_check_stmt(c, x);
            if (!shader_check_failed(c) && x->next && shader_stmt_returns(x))
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_RETURN, x->next->line, x->next->column, "code after a return is unreachable");
        }
        c->local_count = scope;
        break;
    }
    case BMF_SHADER_STMT_VAR: shader_check_var_stmt(c, s->var); break;
    case BMF_SHADER_STMT_ASSIGN: shader_check_assign(c, s); break;
    case BMF_SHADER_STMT_IF: {
        bmf_shader_type t = shader_check_expr(c, s->condition);
        if (shader_check_failed(c)) return;
        if (!shader_type_eq(t, shader_type_make(BMF_SHADER_BASE_BOOL, 1))) {
            char tn[72];
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, s->condition->line, s->condition->column, "the condition of 'if' is %s, expected bool (compare with 0)",
                                bmf_shader_type_name(c->m, t, tn, (i32)sizeof tn));
            return;
        }
        i32 scope = c->local_count;
        shader_check_stmt(c, s->first);
        c->local_count = scope;
        shader_check_stmt(c, s->second);
        c->local_count = scope;
        break;
    }
    case BMF_SHADER_STMT_FOR: shader_check_for(c, s); break;
    case BMF_SHADER_STMT_RETURN: {
        shader_check_expr(c, s->value);
        char what[120];
        bmf_fmt_buf(what, (i32)sizeof what, "the return value of '%S'", c->function->name);
        if (shader_check_failed(c)) return;
        bmf_shader_type return_type = c->function->return_type;
        if (s->value->type.base == BMF_SHADER_BASE_LITERAL_INT && return_type.width == 1 && return_type.base >= BMF_SHADER_BASE_INT && return_type.base <= BMF_SHADER_BASE_FLOAT)
            shader_coerce(c, s->value, return_type.base);
        shader_default_literal(c, s->value);
        if (!shader_check_failed(c) && !shader_type_eq(s->value->type, c->function->return_type)) {
            char got[72], want[72];
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_RETURN, s->value->line, s->value->column, "%s is %s, expected %s", what,
                                bmf_shader_type_name(c->m, s->value->type, got, (i32)sizeof got), bmf_shader_type_name(c->m, c->function->return_type, want, (i32)sizeof want));
        }
        break;
    }
    default: break;
    }
}

// ---------------------------------------------------------------- declarations
static void shader_check_struct(shader_checker* c, bmf_shader_struct* st) {
    if (!shader_add_global_name(c, st->name, st->line, st->column)) return;
    for (i32 i = 0; i < st->member_count; i++) {
        bmf_shader_member* member = &st->members[i];
        for (i32 j = 0; j < i; j++) {
            if (!bmf_str_eq(st->members[j].name, member->name)) continue;
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_REDEFINITION, member->line, member->column, "member '%S' is already declared at %i:%i", member->name, st->members[j].line, st->members[j].column);
            return;
        }
        if (!shader_resolve_type(c, &member->type, member->type_name, member->type_line, member->type_column)) return;
    }
    c->visible_structs++;
}

static void shader_check_const(shader_checker* c, bmf_shader_var* v) {
    char tn[72];
    if (v->type.base == BMF_SHADER_BASE_STRUCT) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, v->type_line, v->type_column, "a const is a scalar or a vector, not a struct");
        return;
    }
    shader_check_expr(c, v->init);
    char what[120];
    bmf_fmt_buf(what, (i32)sizeof what, "the value of '%S'", v->name);
    if (!shader_expect_type(c, v->init, v->type, what)) return;
    if (!v->init->is_constant) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_CONSTANT, v->init->line, v->init->column,
                            "the value of const '%S' must be a constant expression (literals, consts, operators, constructors, swizzles)", v->name);
        return;
    }
    if (v->init->has_value && v->type.width == 1 && v->type.base != BMF_SHADER_BASE_FLOAT) {
        v->has_const_value = 1;
        v->const_value = v->init->value;
    }
    (void)tn;
    shader_add_global_var(c, v);
}

// Members in order with natural alignment (scalars 4, 2-vectors 8, 3- and 4-vectors 16 bytes),
// which HLSL cbuffers, WGSL uniforms, std140 and MSL all lay out the same way when no padding is
// needed: a member that would need padding is an error, so the C struct is written explicitly.
static void shader_check_uniform(shader_checker* c, bmf_shader_uniform_block* block) {
    bmf_shader_module* m = c->m;
    if (block->slot < 0 || block->slot >= BMF_SHADER_UNIFORM_SLOTS) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, block->line, block->column, "uniform(%i) is out of range: slots 0..%i", block->slot, (i32)BMF_SHADER_UNIFORM_SLOTS - 1);
        return;
    }
    if (m->uniforms[block->slot]) {
        bmf_shader_uniform_block* other = m->uniforms[block->slot];
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, block->line, block->column, "uniform(%i) is already used by '%S' at %i:%i", block->slot, other->name, other->line, other->column);
        return;
    }
    if (!shader_add_global_name(c, block->name, block->line, block->column)) return;
    m->uniforms[block->slot] = block;
    i32 offset = 0;
    for (i32 i = 0; i < block->member_count; i++) {
        bmf_shader_var* v = block->members[i];
        char tn[72];
        if (v->type.base == BMF_SHADER_BASE_STRUCT || v->type.base == BMF_SHADER_BASE_BOOL) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, v->type_line, v->type_column, "uniform member '%S' is %S: uniform members are float, int or uint scalars or vectors",
                                v->name, v->type_name);
            return;
        }
        i32 align = v->type.width == 1 ? 4 : v->type.width == 2 ? 8 : 16;
        if (offset % align != 0) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_TYPE, v->line, v->column,
                                "uniform member '%S' (%s) would start at byte %i, but it aligns to %i: reorder the members or add explicit padding members",
                                v->name, bmf_shader_type_name(m, v->type, tn, (i32)sizeof tn), offset, align);
            return;
        }
        v->offset = offset;
        offset += 4 * v->type.width;
        if (!shader_add_global_var(c, v)) return;
    }
    block->size = (offset + 15) / 16 * 16;
}

static void shader_check_resource(shader_checker* c, bmf_shader_var* v) {
    b32 texture = v->kind == BMF_SHADER_VAR_TEXTURE;
    i32 slots = texture ? BMF_SHADER_TEXTURE_SLOTS : BMF_SHADER_SAMPLER_SLOTS;
    const char* kind = texture ? "texture2d" : "sampler";
    if (v->slot < 0 || v->slot >= slots) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, v->line, v->column, "%s(%i) is out of range: slots 0..%i", kind, v->slot, slots - 1);
        return;
    }
    bmf_shader_var** table = texture ? c->m->textures : c->m->samplers;
    if (table[v->slot]) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, v->line, v->column, "%s(%i) is already used by '%S' at %i:%i", kind, v->slot, table[v->slot]->name, table[v->slot]->line,
                            table[v->slot]->column);
        return;
    }
    table[v->slot] = v;
    shader_add_global_var(c, v);
}

// The fragment position's `.w` differs by target (D3D's SV_Position.w is the clip-space w,
// Vulkan's FragCoord.w and Metal's [[position]].w are 1 / w), so the language defines only `.xy`
// (the pixel center) and `.z` (the depth) of it (docs/decisions.md, follow-ups from 3-04). Outside
// the vertex function, a `position` member (only the varyings struct has one) may therefore be
// read only through a swizzle of x, y and z; a write is fine, a compound assignment reads. Run
// on each non-vertex function after its body checked. Stops at the first error.
static b32 shader_is_position_member(shader_checker* c, const bmf_shader_expr* e) {
    if (e->kind != BMF_SHADER_EXPR_MEMBER || e->operand->type.base != BMF_SHADER_BASE_STRUCT) return 0;
    const bmf_shader_struct* st = c->m->structs[e->operand->type.struct_index];
    return e->member_index >= 0 && e->member_index < st->member_count && st->members[e->member_index].semantic == BMF_SHADER_SEMANTIC_POSITION;
}

static void shader_check_position_reads(shader_checker* c, const bmf_shader_expr* e) {
    if (!e || shader_check_failed(c)) return;
    if (e->kind == BMF_SHADER_EXPR_SWIZZLE && shader_is_position_member(c, e->operand)) {
        for (i32 i = 0; i < e->swizzle_count; i++) {
            if (e->swizzle[i] != 3) continue;
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, e->line, e->column,
                                "'.%S' reads the fragment position's w, which differs by target (D3D: clip w; Vulkan and Metal: 1 / w): read '.xy' (the pixel center) and '.z' (the depth) only",
                                e->name);
            return;
        }
        shader_check_position_reads(c, e->operand->operand);
        return;
    }
    if (shader_is_position_member(c, e)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, e->line, e->column,
                            "the whole fragment position '%S' is read, and its w differs by target (D3D: clip w; Vulkan and Metal: 1 / w): read '.xy' (the pixel center) and '.z' (the depth) only",
                            e->name);
        return;
    }
    shader_check_position_reads(c, e->operand);
    shader_check_position_reads(c, e->operand2);
    shader_check_position_reads(c, e->operand3);
    for (i32 i = 0; i < e->arg_count; i++) shader_check_position_reads(c, e->args[i]);
}

static void shader_check_position_stmt(shader_checker* c, const bmf_shader_stmt* s) {
    for (; s && !shader_check_failed(c); s = s->next) {
        if (s->kind == BMF_SHADER_STMT_ASSIGN && s->op != BMF_SHADER_OP_NONE) shader_check_position_reads(c, s->target);   // `t op= v` reads t
        shader_check_position_reads(c, s->value);
        shader_check_position_reads(c, s->condition);
        if (s->var) shader_check_position_reads(c, s->var->init);
        if (s->step) shader_check_position_reads(c, s->step->value);
        shader_check_position_stmt(c, s->first);
        shader_check_position_stmt(c, s->second);
    }
}

static void shader_check_function(shader_checker* c, bmf_shader_function* f) {
    bmf_shader_module* m = c->m;
    if (!shader_add_global_name(c, f->name, f->line, f->column)) return;
    if (!shader_resolve_type(c, &f->return_type, f->return_type_name, f->return_type_line, f->return_type_column)) return;
    if (f->stage == BMF_SHADER_STAGE_VERTEX || f->stage == BMF_SHADER_STAGE_FRAGMENT) {
        bmf_shader_function** slot = f->stage == BMF_SHADER_STAGE_VERTEX ? &m->vertex : &m->fragment;
        const char* stage = f->stage == BMF_SHADER_STAGE_VERTEX ? "vertex" : "fragment";
        if (*slot) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, f->line, f->column, "a second %s function (the first is '%S' at %i:%i): one per file", stage, (*slot)->name, (*slot)->line,
                                (*slot)->column);
            return;
        }
        *slot = f;
        if (f->param_count != 1) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, f->line, f->column, "a %s function takes one parameter, its input struct (got %i)", stage, f->param_count);
            return;
        }
        if (f->return_type.base != BMF_SHADER_BASE_STRUCT) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, f->return_type_line, f->return_type_column, "a %s function returns a struct (%s)", stage,
                                f->stage == BMF_SHADER_STAGE_VERTEX ? "with a 'float4 ... : position' member" : "with a 'float4 ... : target(0)' member");
            return;
        }
    }
    c->function = f;
    for (i32 i = 0; i < f->param_count && !shader_check_failed(c); i++) {
        bmf_shader_var* p = f->params[i];
        if (!shader_resolve_type(c, &p->type, p->type_name, p->type_line, p->type_column)) break;
        if (f->stage != BMF_SHADER_STAGE_NONE && p->type.base != BMF_SHADER_BASE_STRUCT) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, p->type_line, p->type_column, "the input of an entry point is a struct whose members have semantics");
            break;
        }
        shader_add_local(c, p);
    }
    if (!shader_check_failed(c)) {
        shader_check_stmt(c, f->body);
        if (!shader_check_failed(c) && !shader_stmt_returns(f->body))
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_RETURN, f->body->end_line, f->body->end_column, "'%S' can reach its end without returning a value", f->name);
        if (!shader_check_failed(c) && f->stage != BMF_SHADER_STAGE_VERTEX) shader_check_position_stmt(c, f->body);
    }
    c->local_count = 0;
    c->function = 0;
}

// Gives a struct its entry-point role; a struct has at most one.
static b32 shader_set_role(shader_checker* c, bmf_shader_struct* st, u8 role, i32 line, i32 column) {
    static const char* const roles[4] = { "", "the vertex input", "the vertex output (varyings)", "the fragment output" };
    if (st->role != BMF_SHADER_ROLE_NONE && st->role != role) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, line, column, "struct '%S' is already %s; it cannot also be %s", st->name, roles[st->role], roles[role]);
        return 0;
    }
    st->role = role;
    return 1;
}

static void shader_check_interface(shader_checker* c) {
    bmf_shader_module* m = c->m;
    if (!m->vertex || !m->fragment) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, m->end_line, m->end_column, "no %s function: a shader file has one 'vertex' and one 'fragment' function",
                            m->vertex ? "fragment" : "vertex");
        return;
    }
    bmf_shader_function* vs = m->vertex;
    bmf_shader_function* fs = m->fragment;
    bmf_shader_struct* vertex_input = m->structs[vs->params[0]->type.struct_index];
    bmf_shader_struct* varyings = m->structs[vs->return_type.struct_index];
    bmf_shader_struct* output = m->structs[fs->return_type.struct_index];
    if (!shader_type_eq(fs->params[0]->type, vs->return_type)) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, fs->params[0]->type_line, fs->params[0]->type_column,
                            "the fragment input must be the vertex output struct '%S', not '%S'", varyings->name, fs->params[0]->type_name);
        return;
    }
    if (!shader_set_role(c, vertex_input, BMF_SHADER_ROLE_VERTEX_INPUT, vs->params[0]->type_line, vs->params[0]->type_column)) return;
    if (!shader_set_role(c, varyings, BMF_SHADER_ROLE_VARYINGS, vs->return_type_line, vs->return_type_column)) return;
    if (!shader_set_role(c, output, BMF_SHADER_ROLE_FRAGMENT_OUTPUT, fs->return_type_line, fs->return_type_column)) return;
    char tn[72];

    // Vertex vertex_input: attr(N) (gpu.h vertex formats) or one vertex_index.
    u32 attrs = 0;
    b32 vertex_index = 0;
    for (i32 i = 0; i < vertex_input->member_count; i++) {
        bmf_shader_member* x = &vertex_input->members[i];
        bmf_shader_type_name(m, x->type, tn, (i32)sizeof tn);
        if (x->flat) { bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->line, x->column, "'flat' applies to varyings (vertex outputs), not to vertex input '%S'", x->name); return; }
        if (x->semantic == BMF_SHADER_SEMANTIC_ATTR) {
            if (x->semantic_index < 0 || x->semantic_index >= BMF_SHADER_ATTR_SLOTS) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, x->semantic_line, x->semantic_column, "attr(%i) is out of range: locations 0..%i", x->semantic_index, (i32)BMF_SHADER_ATTR_SLOTS - 1);
                return;
            }
            if (attrs & (1u << x->semantic_index)) {
                for (i32 j = 0; j < i; j++)
                    if (vertex_input->members[j].semantic == BMF_SHADER_SEMANTIC_ATTR && vertex_input->members[j].semantic_index == x->semantic_index) {
                        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, x->semantic_line, x->semantic_column, "attr(%i) is already used by '%S' at %i:%i", x->semantic_index,
                                            vertex_input->members[j].name, vertex_input->members[j].line, vertex_input->members[j].column);
                        return;
                    }
            }
            attrs |= 1u << x->semantic_index;
            b32 format = (x->type.base == BMF_SHADER_BASE_FLOAT) || (x->type.base == BMF_SHADER_BASE_UINT && x->type.width == 1);
            if (!format) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->type_line, x->type_column, "attribute '%S' is %s: attributes are float, float2, float3, float4 or uint (gpu.h vertex formats)",
                                    x->name, tn);
                return;
            }
        } else if (x->semantic == BMF_SHADER_SEMANTIC_VERTEX_INDEX) {
            if (vertex_index) { bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->semantic_line, x->semantic_column, "a second vertex_index member"); return; }
            vertex_index = 1;
            if (!shader_type_eq(x->type, shader_type_make(BMF_SHADER_BASE_UINT, 1))) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->type_line, x->type_column, "vertex_index '%S' is %s, expected uint", x->name, tn);
                return;
            }
        } else {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->line, x->column, "vertex input '%S' needs attr(N) or vertex_index", x->name);
            return;
        }
    }

    // Varyings: one float4 position, then float/int/uint scalars or vectors (integers flat).
    i32 positions = 0;
    i32 location = 0;
    for (i32 i = 0; i < varyings->member_count; i++) {
        bmf_shader_member* x = &varyings->members[i];
        bmf_shader_type_name(m, x->type, tn, (i32)sizeof tn);
        if (x->semantic == BMF_SHADER_SEMANTIC_POSITION) {
            if (positions++) { bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->semantic_line, x->semantic_column, "a second position member"); return; }
            if (x->flat) { bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->line, x->column, "position '%S' cannot be flat", x->name); return; }
            if (!shader_type_eq(x->type, shader_type_make(BMF_SHADER_BASE_FLOAT, 4))) {
                bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->type_line, x->type_column, "position '%S' is %s, expected float4", x->name, tn);
                return;
            }
            continue;
        }
        if (x->semantic != BMF_SHADER_SEMANTIC_NONE) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->semantic_line, x->semantic_column,
                                "varying '%S' takes no semantic (attr and vertex_index are vertex inputs, target(N) fragment outputs)", x->name);
            return;
        }
        if (x->type.base != BMF_SHADER_BASE_FLOAT && x->type.base != BMF_SHADER_BASE_INT && x->type.base != BMF_SHADER_BASE_UINT) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->type_line, x->type_column, "varying '%S' is %s: varyings are float, int or uint scalars or vectors", x->name, tn);
            return;
        }
        if (x->type.base != BMF_SHADER_BASE_FLOAT && !x->flat) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->line, x->column, "integer varying '%S' must be 'flat' (integers are not interpolated)", x->name);
            return;
        }
        if (location == BMF_SHADER_ATTR_SLOTS) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_LIMIT, x->line, x->column, "more than %i varyings", (i32)BMF_SHADER_ATTR_SLOTS);
            return;
        }
        x->location = location++;
    }
    if (positions == 0) {
        bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, varyings->line, varyings->column, "the vertex output '%S' needs a 'float4 ... : position' member", varyings->name);
        return;
    }
    m->varying_count = location;

    // Fragment output: float4 target(0).
    u32 targets = 0;
    for (i32 i = 0; i < output->member_count; i++) {
        bmf_shader_member* x = &output->members[i];
        bmf_shader_type_name(m, x->type, tn, (i32)sizeof tn);
        if (x->semantic != BMF_SHADER_SEMANTIC_TARGET || x->flat) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->line, x->column, "fragment output '%S' needs target(N) (and no 'flat')", x->name);
            return;
        }
        if (x->semantic_index < 0 || x->semantic_index >= BMF_SHADER_TARGET_SLOTS) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, x->semantic_line, x->semantic_column, "target(%i) is out of range: one color target, target(0)", x->semantic_index);
            return;
        }
        if (targets & (1u << x->semantic_index)) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, x->semantic_line, x->semantic_column, "target(%i) is used twice", x->semantic_index);
            return;
        }
        targets |= 1u << x->semantic_index;
        if (!shader_type_eq(x->type, shader_type_make(BMF_SHADER_BASE_FLOAT, 4))) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_INTERFACE, x->type_line, x->type_column, "target '%S' is %s, expected float4", x->name, tn);
            return;
        }
    }

    // Resource use per stage through the call graph (calls go to lower indices only).
    for (i32 stage = 0; stage < 2; stage++) {
        bmf_shader_function* entry = stage == 0 ? vs : fs;
        u64 reached = 1ull << entry->index;
        for (i32 i = entry->index; i >= 0; i--) {
            if (!(reached & (1ull << i))) continue;
            bmf_shader_function* f = m->functions[i];
            reached |= f->calls;
            m->uniform_mask[stage] |= f->uniform_mask;
            m->texture_mask[stage] |= f->texture_mask;
            m->sampler_mask[stage] |= f->sampler_mask;
        }
    }
    u32 uniforms = m->uniform_mask[0] | m->uniform_mask[1];
    u32 textures = m->texture_mask[0] | m->texture_mask[1];
    u32 samplers = m->sampler_mask[0] | m->sampler_mask[1];
    for (bmf_shader_decl* d = m->first; d; d = d->next) {
        if (d->kind == BMF_SHADER_DECL_UNIFORM && !(uniforms & (1u << d->uniform->slot))) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, d->uniform->line, d->uniform->column,
                                "uniform block '%S' (slot %i) is never read by the entry points: remove it (bind sets list exactly the used slots)", d->uniform->name, d->uniform->slot);
            return;
        }
        if (d->kind == BMF_SHADER_DECL_UNIFORM) d->uniform->used = 1;
        if ((d->kind == BMF_SHADER_DECL_TEXTURE && !(textures & (1u << d->var->slot))) || (d->kind == BMF_SHADER_DECL_SAMPLER && !(samplers & (1u << d->var->slot)))) {
            bmf_shader_error_at(c->diag, BMF_SHADER_ERROR_SLOT, d->var->line, d->var->column,
                                "%s '%S' (slot %i) is never used by the entry points: remove it (bind sets list exactly the used slots)",
                                d->kind == BMF_SHADER_DECL_TEXTURE ? "texture2d" : "sampler", d->var->name, d->var->slot);
            return;
        }
    }
}

b32 bmf_shader_check(bmf_shader_module* module, bmf_arena* arena, bmf_shader_diag* diag) {
    shader_checker* c = (shader_checker*)bmf_arena_push_zero(arena, (i64)sizeof(shader_checker), 8);
    c->m = module;
    c->arena = arena;
    c->diag = diag;
    for (bmf_shader_decl* d = module->first; d && !shader_check_failed(c); d = d->next) {
        switch (d->kind) {
        case BMF_SHADER_DECL_STRUCT: shader_check_struct(c, d->structure); break;
        case BMF_SHADER_DECL_CONST: shader_check_const(c, d->var); break;
        case BMF_SHADER_DECL_UNIFORM: shader_check_uniform(c, d->uniform); break;
        case BMF_SHADER_DECL_TEXTURE: case BMF_SHADER_DECL_SAMPLER: shader_check_resource(c, d->var); break;
        case BMF_SHADER_DECL_FUNCTION: shader_check_function(c, d->function); break;
        default: break;
        }
    }
    if (!shader_check_failed(c)) shader_check_interface(c);
    return !shader_check_failed(c);
}

bmf_shader_module* bmf_shader_compile(const char* path, const u8* source, i32 length, bmf_arena* arena, bmf_shader_diag* diag) {
    bmf_shader_module* m = bmf_shader_parse(path, source, length, arena, diag);
    if (!m) return 0;
    return bmf_shader_check(m, arena, diag) ? m : 0;
}

// ---------------------------------------------------------------- dump
typedef struct shader_dump {
    const bmf_shader_module* m;
    char* buf;
    i32 capacity;
    i32 length;   // the whole text's length (may exceed capacity)
} shader_dump;

static void shader_dump_text(shader_dump* d, const char* fmt, ...) {
    char piece[512];
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    i32 n = bmf_fmt_va(piece, (i32)sizeof piece, fmt, args);
    __builtin_va_end(args);
    if (n > (i32)sizeof piece - 1) n = (i32)sizeof piece - 1;
    for (i32 i = 0; i < n; i++) {
        if (d->length < d->capacity - 1) d->buf[d->length] = piece[i];
        d->length++;
    }
    if (d->capacity > 0) d->buf[d->length < d->capacity - 1 ? d->length : d->capacity - 1] = 0;
}

static const char* shader_dump_type(shader_dump* d, bmf_shader_type t, char* buf) { return bmf_shader_type_name(d->m, t, buf, 72); }

// Shortest round-trip text, always with a '.' or an exponent ("2.0", "0.5", "1e-12").
static void shader_dump_float(shader_dump* d, f32 value, const char* type_name) {
    char f[40];
    i32 n = bmf_f32_to_text(value, f, 32);
    b32 plain = 1;
    for (i32 i = 0; i < n; i++) if (f[i] == '.' || f[i] == 'e' || f[i] == 'n' || f[i] == 'i') plain = 0;
    if (plain) { f[n++] = '.'; f[n++] = '0'; f[n] = 0; }
    shader_dump_text(d, "%s:%s", f, type_name);
}

static void shader_dump_expr(shader_dump* d, const bmf_shader_expr* e) {
    char tn[72];
    shader_dump_type(d, e->type, tn);
    switch (e->kind) {
    case BMF_SHADER_EXPR_INT:
        shader_dump_text(d, "%li:%s", e->value, tn);
        return;
    case BMF_SHADER_EXPR_FLOAT: shader_dump_float(d, e->float_value, tn); return;
    case BMF_SHADER_EXPR_BOOL: shader_dump_text(d, "%s:%s", e->int_value ? "true" : "false", tn); return;
    case BMF_SHADER_EXPR_NAME: shader_dump_text(d, "%S:%s", e->name, tn); return;
    case BMF_SHADER_EXPR_MEMBER: shader_dump_text(d, "(.%S:%s ", e->name, tn); shader_dump_expr(d, e->operand); shader_dump_text(d, ")"); return;
    case BMF_SHADER_EXPR_SWIZZLE: {
        char sw[5];
        for (i32 i = 0; i < e->swizzle_count; i++) sw[i] = "xyzw"[e->swizzle[i] & 3];
        sw[e->swizzle_count] = 0;
        shader_dump_text(d, "(.%s:%s ", sw, tn);
        shader_dump_expr(d, e->operand);
        shader_dump_text(d, ")");
        return;
    }
    case BMF_SHADER_EXPR_UNARY: shader_dump_text(d, "(%s:%s ", BMF_SHADER_OP_TEXT[e->op], tn); shader_dump_expr(d, e->operand); shader_dump_text(d, ")"); return;
    case BMF_SHADER_EXPR_BINARY:
        shader_dump_text(d, "(%s:%s ", BMF_SHADER_OP_TEXT[e->op], tn);
        shader_dump_expr(d, e->operand);
        shader_dump_text(d, " ");
        shader_dump_expr(d, e->operand2);
        shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_SELECT:
        shader_dump_text(d, "(select:%s ", tn);
        shader_dump_expr(d, e->operand);
        shader_dump_text(d, " ");
        shader_dump_expr(d, e->operand2);
        shader_dump_text(d, " ");
        shader_dump_expr(d, e->operand3);
        shader_dump_text(d, ")");
        return;
    case BMF_SHADER_EXPR_CALL: case BMF_SHADER_EXPR_INTRINSIC: case BMF_SHADER_EXPR_CONSTRUCT:
        if (e->kind == BMF_SHADER_EXPR_CALL) shader_dump_text(d, "(call:%s %S", tn, e->name);
        else if (e->kind == BMF_SHADER_EXPR_INTRINSIC) shader_dump_text(d, "(%s:%s", BMF_SHADER_INTRINSIC_NAMES[e->intrinsic], tn);
        else shader_dump_text(d, "(construct:%s", tn);
        for (i32 i = 0; i < e->arg_count; i++) {
            shader_dump_text(d, " ");
            const bmf_shader_expr* a = e->args[i];
            if (a->var && (a->var->kind == BMF_SHADER_VAR_TEXTURE || a->var->kind == BMF_SHADER_VAR_SAMPLER)) shader_dump_text(d, "%S:%s", a->name, a->var->kind == BMF_SHADER_VAR_TEXTURE ? "texture2d" : "sampler");
            else shader_dump_expr(d, a);
        }
        shader_dump_text(d, ")");
        return;
    default: shader_dump_text(d, "?"); return;
    }
}

static void shader_dump_indent(shader_dump* d, i32 depth) {
    for (i32 i = 0; i < depth; i++) shader_dump_text(d, "  ");
}

static void shader_dump_stmt(shader_dump* d, const bmf_shader_stmt* s, i32 depth) {
    char tn[72];
    shader_dump_indent(d, depth);
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK:
        shader_dump_text(d, "block\n");
        for (const bmf_shader_stmt* x = s->first; x; x = x->next) shader_dump_stmt(d, x, depth + 1);
        return;
    case BMF_SHADER_STMT_VAR:
        shader_dump_text(d, "%s %s %S", s->var->kind == BMF_SHADER_VAR_LOCAL_CONST ? "const" : "var", shader_dump_type(d, s->var->type, tn), s->var->name);
        if (s->var->init) { shader_dump_text(d, " = "); shader_dump_expr(d, s->var->init); }
        shader_dump_text(d, "\n");
        return;
    case BMF_SHADER_STMT_ASSIGN:
        shader_dump_text(d, "assign %s= ", s->op == BMF_SHADER_OP_NONE ? "" : BMF_SHADER_OP_TEXT[s->op]);
        shader_dump_expr(d, s->target);
        shader_dump_text(d, " ");
        shader_dump_expr(d, s->value);
        shader_dump_text(d, "\n");
        return;
    case BMF_SHADER_STMT_IF:
        shader_dump_text(d, "if ");
        shader_dump_expr(d, s->condition);
        shader_dump_text(d, "\n");
        shader_dump_stmt(d, s->first, depth + 1);
        if (s->second) {
            shader_dump_indent(d, depth);
            shader_dump_text(d, "else\n");
            shader_dump_stmt(d, s->second, depth + 1);
        }
        return;
    case BMF_SHADER_STMT_FOR:
        shader_dump_text(d, "for %s %S = ", shader_dump_type(d, s->var->type, tn), s->var->name);
        shader_dump_expr(d, s->var->init);
        shader_dump_text(d, " while ");
        shader_dump_expr(d, s->condition);
        shader_dump_text(d, " step %s= ", BMF_SHADER_OP_TEXT[s->step->op]);
        shader_dump_expr(d, s->step->value);
        shader_dump_text(d, " trips %i\n", s->trip_count);
        shader_dump_stmt(d, s->first, depth + 1);
        return;
    case BMF_SHADER_STMT_RETURN:
        shader_dump_text(d, "return ");
        shader_dump_expr(d, s->value);
        shader_dump_text(d, "\n");
        return;
    default: shader_dump_text(d, "?\n"); return;
    }
}

i32 bmf_shader_dump(const bmf_shader_module* module, char* buf, i32 capacity) {
    shader_dump dump = { module, buf, capacity, 0 };
    shader_dump* d = &dump;
    if (capacity > 0) buf[0] = 0;
    char tn[72];
    static const char* const roles[4] = { "", " vertex_input", " varyings", " fragment_output" };
    for (const bmf_shader_decl* decl = module->first; decl; decl = decl->next) {
        switch (decl->kind) {
        case BMF_SHADER_DECL_STRUCT: {
            const bmf_shader_struct* st = decl->structure;
            shader_dump_text(d, "struct %S%s\n", st->name, roles[st->role]);
            for (i32 i = 0; i < st->member_count; i++) {
                const bmf_shader_member* x = &st->members[i];
                shader_dump_text(d, "  %s%s %S", x->flat ? "flat " : "", shader_dump_type(d, x->type, tn), x->name);
                if (x->semantic == BMF_SHADER_SEMANTIC_ATTR) shader_dump_text(d, " attr(%i)", x->semantic_index);
                else if (x->semantic == BMF_SHADER_SEMANTIC_POSITION) shader_dump_text(d, " position");
                else if (x->semantic == BMF_SHADER_SEMANTIC_VERTEX_INDEX) shader_dump_text(d, " vertex_index");
                else if (x->semantic == BMF_SHADER_SEMANTIC_TARGET) shader_dump_text(d, " target(%i)", x->semantic_index);
                if (x->location >= 0) shader_dump_text(d, " location(%i)", x->location);
                shader_dump_text(d, "\n");
            }
            break;
        }
        case BMF_SHADER_DECL_CONST:
            shader_dump_text(d, "const %s %S = ", shader_dump_type(d, decl->var->type, tn), decl->var->name);
            shader_dump_expr(d, decl->var->init);
            if (decl->var->has_const_value) shader_dump_text(d, " value %li", decl->var->const_value);
            shader_dump_text(d, "\n");
            break;
        case BMF_SHADER_DECL_UNIFORM: {
            const bmf_shader_uniform_block* b = decl->uniform;
            shader_dump_text(d, "uniform(%i) %S size %i stages%s%s\n", b->slot, b->name, b->size, (module->uniform_mask[0] >> b->slot) & 1 ? " vertex" : "",
                             (module->uniform_mask[1] >> b->slot) & 1 ? " fragment" : "");
            for (i32 i = 0; i < b->member_count; i++) shader_dump_text(d, "  %s %S offset %i\n", shader_dump_type(d, b->members[i]->type, tn), b->members[i]->name, b->members[i]->offset);
            break;
        }
        case BMF_SHADER_DECL_TEXTURE: case BMF_SHADER_DECL_SAMPLER: {
            b32 texture = decl->kind == BMF_SHADER_DECL_TEXTURE;
            const u32* masks = texture ? module->texture_mask : module->sampler_mask;
            shader_dump_text(d, "%s(%i) %S stages%s%s\n", texture ? "texture2d" : "sampler", decl->var->slot, decl->var->name, (masks[0] >> decl->var->slot) & 1 ? " vertex" : "",
                             (masks[1] >> decl->var->slot) & 1 ? " fragment" : "");
            break;
        }
        case BMF_SHADER_DECL_FUNCTION: {
            const bmf_shader_function* f = decl->function;
            const char* stage = f->stage == BMF_SHADER_STAGE_VERTEX ? "vertex " : f->stage == BMF_SHADER_STAGE_FRAGMENT ? "fragment " : "";
            shader_dump_text(d, "function %s%s %S(", stage, shader_dump_type(d, f->return_type, tn), f->name);
            for (i32 i = 0; i < f->param_count; i++)
                shader_dump_text(d, "%s%s %S%s", i ? ", " : "", shader_dump_type(d, f->params[i]->type, tn), f->params[i]->name, f->params[i]->assigned ? " assigned" : "");
            shader_dump_text(d, ")\n");
            shader_dump_stmt(d, f->body, 1);
            break;
        }
        default: break;
        }
    }
    return dump.length;
}
