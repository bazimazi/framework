// shader_spirv_check.c: our own structural checker for the SPIR-V modules shader_spirv.c emits
// (task 3-04). There is no spirv-val here (R1), so every emitted module goes through this before
// it is written (shader.exe --emit), in the tests and in the fuzz loop. It checks the rules of the
// SPIR-V specification (1.0) and of the Vulkan environment that our modules rely on, plus our own
// stricter conventions (marked "ours"):
//   header       magic, version 1.0, schema 0, the bound (ours: tight, every id below it defined)
//   layout       the logical section order; one memory model (Logical GLSL450); capability Shader
//                only; one entry point; OriginUpperLeft on a fragment entry point
//   ids          every result id defined once and below the bound; every id operand defined
//                before its use (forward references only where the specification allows them:
//                names, decorations, the entry point, branch targets, called functions); values
//                of one function used only in it, and only where their definition dominates
//   types        every result type is a type; non-aggregate types and every constant unique (ours
//                for pointers and constants); each opcode's operand and result types (the rules of
//                the instructions the back end writes: arithmetic by signedness, comparisons,
//                conversions, composites, loads and stores, access chains, calls, returns,
//                GLSL.std.450, sampling)
//   layout       Block structs: every member has an Offset with std140 alignment, in order, not
//                overlapping; resources in DescriptorSet 0 with unique bindings in the slot ranges
//                (uniforms 0..3, textures 8..15, samplers 16..19)
//   interface    Input/Output variables: exactly one of Location or BuiltIn, the built-ins each
//                stage may use, unique locations, no bool; integer fragment inputs Flat; the entry
//                point lists exactly the module's Input and Output variables
//   control flow blocks begin with OpLabel and end with one terminator; Function variables only at
//                the top of the first block; merge instructions just before the terminator; a merge
//                block or continue target belongs to one header; a conditional branch without a
//                merge instruction targets a merge block or continue target; blocks appear after
//                their dominators; headers dominate their merge blocks; back edges go to loop
//                headers from their continue construct
// Only the opcodes in SPIRV_OPS (shader_spirv.c) are accepted, and OpUndef is refused: the back
// end writes it for a construct it could not map.

// ---------------------------------------------------------------- operand decoding
// One operand of an instruction: its kind (a character of the SPIRV_OPS patterns, plus 'B' a
// built-in) and its first word (index in the instruction) and word count.
typedef struct spirv_operand {
    char kind;
    i32 at;
    i32 words;
} spirv_operand;

enum { SPIRV_MAX_OPERANDS = 256 };

// Decodes the operands of the instruction inst[0..length) with the pattern of its opcode. Returns
// the operand count, or -1 when the words do not fit the pattern (too few or too many, a string
// without its NUL). Unknown opcodes have no pattern: -1.
static i32 spirv_decode(const u32* inst, i32 length, spirv_operand* out, i32 capacity) {
    u32 op = inst[0] & 0xFFFFu;
    if (op >= 256 || !SPIRV_OPS[op].name) return -1;
    const char* pattern = SPIRV_OPS[op].operands;
    i32 at = 1, n = 0;
    for (i32 p = 0; pattern[p]; p++) {
        char kind = pattern[p];
        b32 repeat = pattern[p + 1] == '*';
        b32 optional = pattern[p + 1] == '?';
        do {
            if (at >= length) {
                if (repeat || optional) break;
                return -1;
            }
            if (n >= capacity) return -1;
            spirv_operand* o = &out[n++];
            o->kind = kind;
            o->at = at;
            o->words = 1;
            if (kind == 's') {
                i32 end = at;
                b32 terminated = 0;
                while (end < length && !terminated) {
                    u32 word = inst[end++];
                    for (i32 b = 0; b < 4; b++) if (((word >> (8 * b)) & 0xFFu) == 0) terminated = 1;
                }
                if (!terminated) return -1;
                o->words = end - at;
                at = end;
            } else if (kind == 'd' || kind == 'e') {
                u32 value = inst[at++];
                // The operands of a decoration or execution mode: a built-in, or literal numbers.
                while (at < length) {
                    if (n >= capacity) return -1;
                    spirv_operand* x = &out[n++];
                    x->kind = kind == 'd' && value == SPV_DECORATION_BUILTIN ? 'B' : 'n';
                    x->at = at++;
                    x->words = 1;
                }
            } else if (kind == 'I') {
                u32 mask = inst[at++];
                i32 ids = 0;
                for (u32 bits = mask; bits; bits &= bits - 1) ids++;
                for (i32 k = 0; k < ids; k++) {
                    if (at >= length || n >= capacity) return -1;
                    spirv_operand* x = &out[n++];
                    x->kind = 'i';
                    x->at = at++;
                    x->words = 1;
                }
            } else {
                at++;
            }
        } while (repeat);
        if (repeat || optional) p++;
    }
    return at == length ? n : -1;
}

// ---------------------------------------------------------------- the checker
enum {
    SPIRV_KIND_NONE = 0, SPIRV_KIND_TYPE, SPIRV_KIND_CONSTANT, SPIRV_KIND_VARIABLE, SPIRV_KIND_FUNCTION, SPIRV_KIND_PARAMETER,
    SPIRV_KIND_LABEL, SPIRV_KIND_VALUE, SPIRV_KIND_IMPORT,
};

enum {
    SPIRV_DECO_BLOCK = 1 << 0, SPIRV_DECO_BUILTIN = 1 << 1, SPIRV_DECO_FLAT = 1 << 2, SPIRV_DECO_LOCATION = 1 << 3,
    SPIRV_DECO_BINDING = 1 << 4, SPIRV_DECO_SET = 1 << 5,
};

typedef struct spirv_check_id {
    u16 opcode;       // the defining instruction's opcode (0: not defined)
    u8 kind;          // SPIRV_KIND_*
    u8 storage;       // a pointer type's or a variable's storage class
    u32 type;         // constants, variables, parameters, values: the type; functions: the function type
    i32 offset;       // the defining instruction (word index)
    i32 block;        // labels: their block; values: the block defining them (-1 outside functions)
    i32 function;     // labels, parameters, values, Function variables: the function index (-1 global)
    u16 decorations;  // SPIRV_DECO_*
    u32 location, binding, set, builtin;
} spirv_check_id;

typedef struct spirv_check_block {
    u32 label;
    i32 function;
    i32 start;        // the OpLabel
    i32 end;          // the terminator (-1 while open)
    i32 merge;        // the merge instruction, or -1
} spirv_check_block;

typedef struct spirv_check_function {
    u32 id;
    u32 return_type;
    i32 first_block, block_count;
} spirv_check_function;

typedef struct spirv_checker {
    const u32* words;
    i32 count;
    u32 bound;
    bmf_arena* arena;
    spirv_check_id* ids;
    spirv_check_block* blocks;
    i32 block_count;
    spirv_check_function* functions;
    i32 function_count;
    u32 entry_model;      // Vertex or Fragment
    u32 entry_function;
    i32 entry_offset;     // the OpEntryPoint
    b32 origin_upper_left;
    u32 glsl;             // the GLSL.std.450 import
    char* error;
    i32 capacity;
    b32 failed;
} spirv_checker;

// Records the first failure as "word W: OpX: message". Returns 0.
static b32 spirv_fail(spirv_checker* c, i32 at, const char* fmt, ...) {
    if (c->failed) return 0;
    c->failed = 1;
    if (c->capacity <= 0) return 0;
    char message[400];
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    bmf_fmt_va(message, (i32)sizeof message, fmt, args);
    __builtin_va_end(args);
    if (at >= 0 && at < c->count) {
        u32 op = c->words[at] & 0xFFFFu;
        const char* name = op < 256 && SPIRV_OPS[op].name ? SPIRV_OPS[op].name : "OpUnknown";
        bmf_fmt_buf(c->error, c->capacity, "word %i: %s: %s", at, name, message);
    } else {
        bmf_fmt_buf(c->error, c->capacity, "%s", message);
    }
    return 0;
}

static const u32* spirv_def(const spirv_checker* c, u32 id) { return c->words + c->ids[id].offset; }

static b32 spirv_defined(const spirv_checker* c, u32 id) { return id > 0 && id < c->bound && c->ids[id].opcode != 0; }

static b32 spirv_is_type(const spirv_checker* c, u32 id) { return spirv_defined(c, id) && c->ids[id].kind == SPIRV_KIND_TYPE; }

static u32 spirv_type_op(const spirv_checker* c, u32 type) { return spirv_is_type(c, type) ? c->ids[type].opcode : 0; }

// The component type of a scalar or vector type (the type itself for a scalar), else 0.
static u32 spirv_component(const spirv_checker* c, u32 type) {
    u32 op = spirv_type_op(c, type);
    if (op == SPV_OP_TYPE_VECTOR) return spirv_def(c, type)[2];
    if (op == SPV_OP_TYPE_BOOL || op == SPV_OP_TYPE_INT || op == SPV_OP_TYPE_FLOAT) return type;
    return 0;
}

// Components of a scalar (1) or vector type, else 0.
static i32 spirv_width(const spirv_checker* c, u32 type) {
    u32 op = spirv_type_op(c, type);
    if (op == SPV_OP_TYPE_VECTOR) return (i32)spirv_def(c, type)[3];
    if (op == SPV_OP_TYPE_BOOL || op == SPV_OP_TYPE_INT || op == SPV_OP_TYPE_FLOAT) return 1;
    return 0;
}

static b32 spirv_is_float(const spirv_checker* c, u32 type) { return spirv_type_op(c, spirv_component(c, type)) == SPV_OP_TYPE_FLOAT; }
static b32 spirv_is_bool(const spirv_checker* c, u32 type) { return spirv_type_op(c, spirv_component(c, type)) == SPV_OP_TYPE_BOOL; }
static b32 spirv_is_int(const spirv_checker* c, u32 type) { return spirv_type_op(c, spirv_component(c, type)) == SPV_OP_TYPE_INT; }
static b32 spirv_is_signed(const spirv_checker* c, u32 type) { return spirv_is_int(c, type) && spirv_def(c, spirv_component(c, type))[3] == 1; }
static b32 spirv_is_unsigned(const spirv_checker* c, u32 type) { return spirv_is_int(c, type) && spirv_def(c, spirv_component(c, type))[3] == 0; }

// The type of a value id (a constant, parameter, value or variable), else 0.
static u32 spirv_value_type(const spirv_checker* c, u32 id) {
    if (!spirv_defined(c, id)) return 0;
    u8 kind = c->ids[id].kind;
    return kind == SPIRV_KIND_CONSTANT || kind == SPIRV_KIND_VARIABLE || kind == SPIRV_KIND_PARAMETER || kind == SPIRV_KIND_VALUE ? c->ids[id].type : 0;
}

// The pointee of a pointer type, else 0.
static u32 spirv_pointee(const spirv_checker* c, u32 type) { return spirv_type_op(c, type) == SPV_OP_TYPE_POINTER ? spirv_def(c, type)[3] : 0; }

static i32 spirv_struct_members(const spirv_checker* c, u32 type) { return spirv_type_op(c, type) == SPV_OP_TYPE_STRUCT ? (i32)(spirv_def(c, type)[0] >> 16) - 2 : -1; }

// 1 when `index` (a literal, compared unsigned) names a member of the struct type.
static b32 spirv_has_member(const spirv_checker* c, u32 type, u32 index) {
    i32 members = spirv_struct_members(c, type);
    return members >= 0 && index < (u32)members;
}

// Which logical section an opcode belongs to (SPIR-V 2.4), for the order rule.
static i32 spirv_section_of(u32 op, b32 in_function) {
    if (in_function) return 9;
    switch (op) {
    case SPV_OP_CAPABILITY: return 0;
    case SPV_OP_EXT_INST_IMPORT: return 2;
    case SPV_OP_MEMORY_MODEL: return 3;
    case SPV_OP_ENTRY_POINT: return 4;
    case SPV_OP_EXECUTION_MODE: return 5;
    case SPV_OP_NAME: case SPV_OP_MEMBER_NAME: return 6;
    case SPV_OP_DECORATE: case SPV_OP_MEMBER_DECORATE: return 7;
    case SPV_OP_FUNCTION: return 9;
    default: return 8;
    }
}

static b32 spirv_is_terminator(u32 op) {
    return op == SPV_OP_BRANCH || op == SPV_OP_BRANCH_CONDITIONAL || op == SPV_OP_RETURN || op == SPV_OP_RETURN_VALUE || op == SPV_OP_UNREACHABLE ||
           op == SPV_OP_KILL;
}

// Pass 1: the instruction stream, the layout order, result ids, define-before-use, functions and
// blocks.
static b32 spirv_check_structure(spirv_checker* c) {
    spirv_operand operands[SPIRV_MAX_OPERANDS];
    i32 section = 0, memory_models = 0, entry_points = 0;
    i32 function = -1;          // the function being read
    i32 block = -1;             // the open block, -1 between blocks
    b32 in_header = 0;          // between OpFunction and its first OpLabel
    b32 variables_allowed = 0;  // at the top of the first block
    i32 params_seen = 0;
    i32 previous_section = 0;
    for (i32 at = 5; at < c->count;) {
        u32 head = c->words[at];
        u32 op = head & 0xFFFFu;
        i32 length = (i32)(head >> 16);
        if (length == 0 || at + length > c->count) return spirv_fail(c, at, "the word count %i runs past the module (%i words)", length, c->count);
        if (op >= 256 || !SPIRV_OPS[op].name) return spirv_fail(c, at, "opcode %u is not one shader.exe emits", op);
        if (op == SPV_OP_UNDEF) return spirv_fail(c, at, "OpUndef: a construct shader_spirv.c could not map");
        i32 n = spirv_decode(c->words + at, length, operands, SPIRV_MAX_OPERANDS);
        if (n < 0) return spirv_fail(c, at, "%i words do not fit the operands of %s", length, SPIRV_OPS[op].name);
        // The logical layout: module-level instructions outside functions, code inside them.
        b32 in_function = function >= 0;
        b32 module_level = op == SPV_OP_CAPABILITY || op == SPV_OP_EXT_INST_IMPORT || op == SPV_OP_MEMORY_MODEL || op == SPV_OP_ENTRY_POINT ||
                           op == SPV_OP_EXECUTION_MODE || op == SPV_OP_NAME || op == SPV_OP_MEMBER_NAME || op == SPV_OP_DECORATE ||
                           op == SPV_OP_MEMBER_DECORATE || (op >= SPV_OP_TYPE_VOID && op <= SPV_OP_TYPE_FUNCTION) ||
                           (op >= SPV_OP_CONSTANT_TRUE && op <= SPV_OP_CONSTANT_NULL);
        if (in_function && module_level) return spirv_fail(c, at, "a module-level instruction inside a function");
        if (!in_function && !module_level && op != SPV_OP_VARIABLE && op != SPV_OP_FUNCTION) return spirv_fail(c, at, "an instruction outside a function");
        section = spirv_section_of(op, in_function);
        if (section < previous_section) return spirv_fail(c, at, "out of the logical layout order (section %i after section %i)", section, previous_section);
        previous_section = section;
        if (op == SPV_OP_MEMORY_MODEL) memory_models++;
        if (op == SPV_OP_ENTRY_POINT) { entry_points++; c->entry_offset = at; }
        // Ids used before their definition (except where forward references are allowed).
        u32 result = 0, result_type = 0;
        for (i32 k = 0; k < n; k++) {
            u32 word = c->words[at + operands[k].at];
            char kind = operands[k].kind;
            if (kind == 'R') result = word;
            if (kind == 'T') result_type = word;
            if (kind == 'T' && !spirv_is_type(c, word)) return spirv_fail(c, at, "the result type %%%u is not a type defined above", word);
            if (kind == 'i' && !spirv_defined(c, word)) return spirv_fail(c, at, "%%%u is used before it is defined", word);
            if ((kind == 'i' || kind == 'f') && (word == 0 || word >= c->bound)) return spirv_fail(c, at, "id %%%u is outside the bound %u", word, c->bound);
            if (kind == 'i' && in_function) {
                const spirv_check_id* x = &c->ids[word];
                if (x->function >= 0 && x->function != function) return spirv_fail(c, at, "%%%u belongs to another function", word);
            }
        }
        // Functions and blocks.
        if (op == SPV_OP_FUNCTION) {
            if (in_function) return spirv_fail(c, at, "a function inside a function");
            function = c->function_count++;
            c->functions[function].id = result;
            c->functions[function].return_type = result_type;
            c->functions[function].first_block = c->block_count;
            c->functions[function].block_count = 0;
            in_header = 1;
            params_seen = 0;
        } else if (op == SPV_OP_FUNCTION_PARAMETER) {
            if (!in_header || block >= 0) return spirv_fail(c, at, "a parameter outside a function header");
            params_seen++;
        } else if (op == SPV_OP_FUNCTION_END) {
            if (!in_function) return spirv_fail(c, at, "OpFunctionEnd outside a function");
            if (block >= 0) return spirv_fail(c, at, "block %%%u has no terminator", c->blocks[block].label);
            if (c->functions[function].block_count == 0) return spirv_fail(c, at, "a function without blocks");
            function = -1;
        } else if (op == SPV_OP_LABEL) {
            if (!in_function) return spirv_fail(c, at, "a label outside a function");
            if (block >= 0) return spirv_fail(c, at, "block %%%u has no terminator before the next label", c->blocks[block].label);
            variables_allowed = in_header;
            in_header = 0;
            block = c->block_count++;
            c->blocks[block].label = result;
            c->blocks[block].function = function;
            c->blocks[block].start = at;
            c->blocks[block].end = -1;
            c->blocks[block].merge = -1;
            c->functions[function].block_count++;
        } else if (in_function) {
            if (block < 0) return spirv_fail(c, at, "an instruction outside a block (after a terminator or before the first label)");
            if (op == SPV_OP_VARIABLE) {
                if (!variables_allowed) return spirv_fail(c, at, "a Function variable after the top of the first block");
            } else {
                variables_allowed = 0;
            }
            if (op == SPV_OP_SELECTION_MERGE || op == SPV_OP_LOOP_MERGE) {
                if (c->blocks[block].merge >= 0) return spirv_fail(c, at, "a second merge instruction in block %%%u", c->blocks[block].label);
                c->blocks[block].merge = at;
            }
            if (spirv_is_terminator(op)) {
                c->blocks[block].end = at;
                block = -1;
            }
        } else if (op == SPV_OP_VARIABLE && c->words[at + 3] == SPV_STORAGE_FUNCTION) {
            return spirv_fail(c, at, "a Function variable outside a function");
        }
        (void)params_seen;
        // The result id.
        if (result) {
            if (result >= c->bound) return spirv_fail(c, at, "result id %%%u is not below the bound %u", result, c->bound);
            spirv_check_id* x = &c->ids[result];
            if (x->opcode) return spirv_fail(c, at, "result id %%%u is defined twice (first at word %i)", result, x->offset);
            x->opcode = (u16)op;
            x->offset = at;
            x->function = in_function || op == SPV_OP_FUNCTION ? function : -1;
            x->block = block;
            x->type = result_type;
            if (op >= SPV_OP_TYPE_VOID && op <= SPV_OP_TYPE_FUNCTION) x->kind = SPIRV_KIND_TYPE;
            else if (op >= SPV_OP_CONSTANT_TRUE && op <= SPV_OP_CONSTANT_NULL) x->kind = SPIRV_KIND_CONSTANT;
            else if (op == SPV_OP_VARIABLE) x->kind = SPIRV_KIND_VARIABLE;
            else if (op == SPV_OP_FUNCTION) { x->kind = SPIRV_KIND_FUNCTION; x->type = c->words[at + 4]; x->function = -1; }
            else if (op == SPV_OP_FUNCTION_PARAMETER) x->kind = SPIRV_KIND_PARAMETER;
            else if (op == SPV_OP_LABEL) x->kind = SPIRV_KIND_LABEL;
            else if (op == SPV_OP_EXT_INST_IMPORT) x->kind = SPIRV_KIND_IMPORT;
            else x->kind = SPIRV_KIND_VALUE;
            if (op == SPV_OP_TYPE_POINTER) x->storage = (u8)c->words[at + 2];
            if (op == SPV_OP_VARIABLE) x->storage = (u8)c->words[at + 3];
            if (op == SPV_OP_VARIABLE && !in_function) x->function = -1;
        }
        at += length;
    }
    if (function >= 0) return spirv_fail(c, -1, "the last function has no OpFunctionEnd");
    if (memory_models != 1) return spirv_fail(c, -1, "%i memory models (one is required)", memory_models);
    if (entry_points != 1) return spirv_fail(c, -1, "%i entry points (shader.exe writes one per module)", entry_points);
    for (u32 id = 1; id < c->bound; id++)
        if (!c->ids[id].opcode) return spirv_fail(c, -1, "id %%%u below the bound %u is never defined (ours: the bound is tight)", id, c->bound);
    return 1;
}

// The types of `count` operands at inst[first..] all equal `type`.
static b32 spirv_operands_are(const spirv_checker* c, i32 at, i32 first, i32 count, u32 type) {
    for (i32 i = 0; i < count; i++) if (spirv_value_type(c, c->words[at + first + i]) != type) return 0;
    return 1;
}

// Pass 2: the meaning of every instruction (types of operands and results), decorations and
// forward references.
static b32 spirv_check_instructions(spirv_checker* c) {
    spirv_operand operands[SPIRV_MAX_OPERANDS];
    i32 function = -1, param_index = 0;
    for (i32 at = 5; at < c->count;) {
        const u32* w = c->words + at;
        u32 op = w[0] & 0xFFFFu;
        i32 length = (i32)(w[0] >> 16);
        i32 n = spirv_decode(w, length, operands, SPIRV_MAX_OPERANDS);
        // Forward references resolve to the right kind of id.
        for (i32 k = 0; k < n; k++) {
            if (operands[k].kind != 'f') continue;
            u32 id = w[operands[k].at];
            if (!spirv_defined(c, id)) return spirv_fail(c, at, "%%%u is never defined", id);
            u8 kind = c->ids[id].kind;
            b32 label_operand = op == SPV_OP_LOOP_MERGE || op == SPV_OP_SELECTION_MERGE || op == SPV_OP_BRANCH || op == SPV_OP_BRANCH_CONDITIONAL;
            if (label_operand && (kind != SPIRV_KIND_LABEL || c->ids[id].function != function))
                return spirv_fail(c, at, "%%%u is not a label of this function", id);
            if ((op == SPV_OP_FUNCTION_CALL || op == SPV_OP_EXECUTION_MODE || (op == SPV_OP_ENTRY_POINT && k == 1)) && kind != SPIRV_KIND_FUNCTION)
                return spirv_fail(c, at, "%%%u is not a function", id);
            if (op == SPV_OP_ENTRY_POINT && k >= 3 && (kind != SPIRV_KIND_VARIABLE || (c->ids[id].storage != SPV_STORAGE_INPUT && c->ids[id].storage != SPV_STORAGE_OUTPUT)))
                return spirv_fail(c, at, "interface %%%u is not an Input or Output variable", id);
        }
        u32 rt = length > 1 ? w[1] : 0;   // the result type of a TR instruction
        switch (op) {
        case SPV_OP_CAPABILITY:
            if (w[1] != SPV_CAPABILITY_SHADER) return spirv_fail(c, at, "capability %u (only Shader is used)", w[1]);
            break;
        case SPV_OP_EXT_INST_IMPORT:
            if (length != 6 || bmf_memcmp(w + 2, "GLSL.std.450\0\0\0", 16) != 0) return spirv_fail(c, at, "only GLSL.std.450 is imported");
            c->glsl = w[1];
            break;
        case SPV_OP_MEMORY_MODEL:
            if (w[1] != SPV_ADDRESSING_LOGICAL || w[2] != SPV_MEMORY_MODEL_GLSL450) return spirv_fail(c, at, "the memory model is Logical GLSL450");
            break;
        case SPV_OP_ENTRY_POINT:
            if (w[1] != SPV_EXECUTION_MODEL_VERTEX && w[1] != SPV_EXECUTION_MODEL_FRAGMENT) return spirv_fail(c, at, "execution model %u (Vertex or Fragment)", w[1]);
            c->entry_model = w[1];
            c->entry_function = w[2];
            break;
        case SPV_OP_EXECUTION_MODE:
            if (w[2] != SPV_EXECUTION_MODE_ORIGIN_UPPER_LEFT || length != 3) return spirv_fail(c, at, "execution mode %u (only OriginUpperLeft)", w[2]);
            if (w[1] != c->entry_function) return spirv_fail(c, at, "the mode is not on the entry point");
            c->origin_upper_left = 1;
            break;
        case SPV_OP_NAME: case SPV_OP_MEMBER_NAME:
            if (!spirv_defined(c, w[1])) return spirv_fail(c, at, "names %%%u, which is never defined", w[1]);
            if (op == SPV_OP_MEMBER_NAME && !spirv_has_member(c, w[1], w[2])) return spirv_fail(c, at, "member %u of %%%u does not exist", w[2], w[1]);
            break;
        case SPV_OP_DECORATE: {
            spirv_check_id* x = &c->ids[w[1]];
            u32 decoration = w[2];
            b32 literal = decoration == SPV_DECORATION_BUILTIN || decoration == SPV_DECORATION_LOCATION || decoration == SPV_DECORATION_BINDING ||
                          decoration == SPV_DECORATION_DESCRIPTOR_SET;
            b32 plain = decoration == SPV_DECORATION_BLOCK || decoration == SPV_DECORATION_FLAT;
            if (!literal && !plain) return spirv_fail(c, at, "decoration %u is not one shader.exe writes", decoration);
            if (length != (literal ? 4 : 3)) return spirv_fail(c, at, "decoration %u takes %i operand(s)", decoration, literal ? 1 : 0);
            u16 bit = decoration == SPV_DECORATION_BLOCK ? SPIRV_DECO_BLOCK : decoration == SPV_DECORATION_FLAT ? SPIRV_DECO_FLAT
                    : decoration == SPV_DECORATION_BUILTIN ? SPIRV_DECO_BUILTIN : decoration == SPV_DECORATION_LOCATION ? SPIRV_DECO_LOCATION
                    : decoration == SPV_DECORATION_BINDING ? SPIRV_DECO_BINDING : SPIRV_DECO_SET;
            if (x->decorations & bit) return spirv_fail(c, at, "%%%u has decoration %u twice", w[1], decoration);
            x->decorations |= bit;
            if (decoration == SPV_DECORATION_BUILTIN) x->builtin = w[3];
            if (decoration == SPV_DECORATION_LOCATION) x->location = w[3];
            if (decoration == SPV_DECORATION_BINDING) x->binding = w[3];
            if (decoration == SPV_DECORATION_DESCRIPTOR_SET) x->set = w[3];
            b32 on_struct = spirv_type_op(c, w[1]) == SPV_OP_TYPE_STRUCT;
            if ((decoration == SPV_DECORATION_BLOCK) != on_struct) return spirv_fail(c, at, "Block decorates structs only, and structs take only Block");
            if (!on_struct && c->ids[w[1]].kind != SPIRV_KIND_VARIABLE) return spirv_fail(c, at, "decoration %u on %%%u, which is not a variable", decoration, w[1]);
            break;
        }
        case SPV_OP_MEMBER_DECORATE:
            if (!spirv_has_member(c, w[1], w[2])) return spirv_fail(c, at, "member %u of %%%u does not exist", w[2], w[1]);
            if (w[3] != SPV_DECORATION_OFFSET || length != 5) return spirv_fail(c, at, "member decoration %u (only Offset)", w[3]);
            break;
        // ---- types
        case SPV_OP_TYPE_INT:
            if (w[2] != 32 || w[3] > 1) return spirv_fail(c, at, "int types are 32-bit with signedness 0 or 1");
            break;
        case SPV_OP_TYPE_FLOAT:
            if (w[2] != 32) return spirv_fail(c, at, "float types are 32-bit");
            break;
        case SPV_OP_TYPE_VECTOR: {
            u32 component = spirv_type_op(c, w[2]);
            if ((component != SPV_OP_TYPE_BOOL && component != SPV_OP_TYPE_INT && component != SPV_OP_TYPE_FLOAT) || w[3] < 2 || w[3] > 4)
                return spirv_fail(c, at, "a vector has 2..4 scalar components");
            break;
        }
        case SPV_OP_TYPE_IMAGE:
            if (spirv_type_op(c, w[2]) != SPV_OP_TYPE_FLOAT || w[3] != SPV_DIM_2D || w[4] || w[5] || w[6] || w[7] != 1 || w[8])
                return spirv_fail(c, at, "images are float 2D, not depth, arrayed or multisampled, sampled, format Unknown");
            break;
        case SPV_OP_TYPE_SAMPLED_IMAGE:
            if (spirv_type_op(c, w[2]) != SPV_OP_TYPE_IMAGE) return spirv_fail(c, at, "%%%u is not an image type", w[2]);
            break;
        case SPV_OP_TYPE_STRUCT:
            for (i32 i = 2; i < length; i++) {
                u32 member = spirv_type_op(c, w[i]);
                if (!spirv_width(c, w[i]) && member != SPV_OP_TYPE_STRUCT) return spirv_fail(c, at, "member %i is not a scalar, vector or struct type", i - 2);
            }
            break;
        case SPV_OP_TYPE_POINTER: {
            u32 storage = w[2];
            if (storage != SPV_STORAGE_UNIFORM_CONSTANT && storage != SPV_STORAGE_INPUT && storage != SPV_STORAGE_UNIFORM && storage != SPV_STORAGE_OUTPUT &&
                storage != SPV_STORAGE_FUNCTION)
                return spirv_fail(c, at, "storage class %u is not one shader.exe uses", storage);
            if (!spirv_is_type(c, w[3]) || spirv_type_op(c, w[3]) == SPV_OP_TYPE_VOID || spirv_type_op(c, w[3]) == SPV_OP_TYPE_FUNCTION)
                return spirv_fail(c, at, "a pointer to %%%u", w[3]);
            break;
        }
        case SPV_OP_TYPE_FUNCTION:
            for (i32 i = 2; i < length; i++)
                if (!spirv_is_type(c, w[i]) || (i > 2 && spirv_type_op(c, w[i]) == SPV_OP_TYPE_VOID)) return spirv_fail(c, at, "operand %i is not a value type", i - 2);
            break;
        // ---- constants
        case SPV_OP_CONSTANT_TRUE: case SPV_OP_CONSTANT_FALSE:
            if (spirv_type_op(c, rt) != SPV_OP_TYPE_BOOL) return spirv_fail(c, at, "the type is not bool");
            break;
        case SPV_OP_CONSTANT:
            if (spirv_width(c, rt) != 1 || spirv_is_bool(c, rt)) return spirv_fail(c, at, "OpConstant of a 32-bit int or float scalar");
            break;
        case SPV_OP_CONSTANT_COMPOSITE: {
            i32 parts = length - 3;
            i32 width = spirv_width(c, rt);
            for (i32 i = 0; i < parts; i++) if (c->ids[w[3 + i]].kind != SPIRV_KIND_CONSTANT) return spirv_fail(c, at, "constituent %%%u is not a constant", w[3 + i]);
            if (width >= 2) {
                if (parts != width || !spirv_operands_are(c, at, 3, parts, spirv_component(c, rt))) return spirv_fail(c, at, "the constituents are not %i components of the vector", width);
            } else if (spirv_type_op(c, rt) == SPV_OP_TYPE_STRUCT) {
                if (parts != spirv_struct_members(c, rt)) return spirv_fail(c, at, "the constituents do not match the struct");
                for (i32 i = 0; i < parts; i++) if (spirv_value_type(c, w[3 + i]) != spirv_def(c, rt)[2 + i]) return spirv_fail(c, at, "constituent %i has the wrong type", i);
            } else {
                return spirv_fail(c, at, "a composite constant of a scalar");
            }
            break;
        }
        case SPV_OP_CONSTANT_NULL: {
            u32 t = spirv_type_op(c, rt);
            if (t == SPV_OP_TYPE_VOID || t == SPV_OP_TYPE_POINTER || t == SPV_OP_TYPE_FUNCTION || t == SPV_OP_TYPE_IMAGE || t == SPV_OP_TYPE_SAMPLER)
                return spirv_fail(c, at, "a null of a non-value type");
            break;
        }
        // ---- memory
        case SPV_OP_VARIABLE: {
            u32 storage = w[3];
            if ((c->ids[w[2]].function >= 0) != (storage == SPV_STORAGE_FUNCTION)) return spirv_fail(c, at, "Function variables are the only ones inside functions");
            if (spirv_type_op(c, rt) != SPV_OP_TYPE_POINTER || spirv_def(c, rt)[2] != storage) return spirv_fail(c, at, "the type is not a pointer of storage class %u", storage);
            if (length == 5 && spirv_value_type(c, w[4]) != spirv_pointee(c, rt)) return spirv_fail(c, at, "the initializer's type is not the pointee");
            if (storage == SPV_STORAGE_UNIFORM && !(spirv_type_op(c, spirv_pointee(c, rt)) == SPV_OP_TYPE_STRUCT))
                return spirv_fail(c, at, "a Uniform variable is a Block struct");
            if (storage == SPV_STORAGE_UNIFORM_CONSTANT && spirv_type_op(c, spirv_pointee(c, rt)) != SPV_OP_TYPE_IMAGE && spirv_type_op(c, spirv_pointee(c, rt)) != SPV_OP_TYPE_SAMPLER)
                return spirv_fail(c, at, "a UniformConstant variable is an image or a sampler");
            break;
        }
        case SPV_OP_LOAD: {
            u32 pointer = spirv_value_type(c, w[3]);
            if (spirv_type_op(c, pointer) != SPV_OP_TYPE_POINTER || spirv_pointee(c, pointer) != rt) return spirv_fail(c, at, "loads %%%u, which is not a pointer to the result type", w[3]);
            break;
        }
        case SPV_OP_STORE: {
            u32 pointer = spirv_value_type(c, w[1]);
            u32 storage = spirv_type_op(c, pointer) == SPV_OP_TYPE_POINTER ? spirv_def(c, pointer)[2] : 0xFFFFFFFFu;
            if (storage != SPV_STORAGE_FUNCTION && storage != SPV_STORAGE_OUTPUT) return spirv_fail(c, at, "stores through %%%u, which is not a Function or Output pointer", w[1]);
            if (spirv_pointee(c, pointer) != spirv_value_type(c, w[2])) return spirv_fail(c, at, "the stored value's type is not the pointee");
            break;
        }
        case SPV_OP_ACCESS_CHAIN: {
            u32 base = spirv_value_type(c, w[3]);
            if (spirv_type_op(c, base) != SPV_OP_TYPE_POINTER || spirv_type_op(c, rt) != SPV_OP_TYPE_POINTER || spirv_def(c, base)[2] != spirv_def(c, rt)[2])
                return spirv_fail(c, at, "base and result are pointers of one storage class");
            u32 t = spirv_pointee(c, base);
            for (i32 i = 4; i < length; i++) {
                u32 index = w[i];
                if (!spirv_is_int(c, spirv_value_type(c, index)) || spirv_width(c, spirv_value_type(c, index)) != 1) return spirv_fail(c, at, "index %%%u is not an int scalar", index);
                b32 constant = c->ids[index].opcode == SPV_OP_CONSTANT;
                u32 value = constant ? spirv_def(c, index)[3] : 0;
                if (spirv_type_op(c, t) == SPV_OP_TYPE_STRUCT) {
                    if (!constant || !spirv_has_member(c, t, value)) return spirv_fail(c, at, "a struct index is a constant below the member count");
                    t = spirv_def(c, t)[2 + value];
                } else if (spirv_type_op(c, t) == SPV_OP_TYPE_VECTOR) {
                    if (constant && value >= spirv_def(c, t)[3]) return spirv_fail(c, at, "component %u of a %u-vector", value, spirv_def(c, t)[3]);
                    t = spirv_def(c, t)[2];
                } else {
                    return spirv_fail(c, at, "indexes into a scalar");
                }
            }
            if (spirv_pointee(c, rt) != t) return spirv_fail(c, at, "the result is not a pointer to the indexed type");
            break;
        }
        // ---- functions
        case SPV_OP_FUNCTION: {
            function++;
            param_index = 0;
            u32 type = w[4];
            if (spirv_type_op(c, type) != SPV_OP_TYPE_FUNCTION || spirv_def(c, type)[2] != rt) return spirv_fail(c, at, "the function type does not return the result type");
            if (w[3] != 0) return spirv_fail(c, at, "function control %u (None)", w[3]);
            break;
        }
        case SPV_OP_FUNCTION_PARAMETER: {
            u32 type = c->ids[c->functions[function].id].type;
            i32 params = (i32)(spirv_def(c, type)[0] >> 16) - 3;
            if (param_index >= params || spirv_def(c, type)[3 + param_index] != rt) return spirv_fail(c, at, "parameter %i does not match the function type", param_index);
            param_index++;
            break;
        }
        case SPV_OP_LABEL: {
            if (param_index >= (1 << 20)) break;   // not the first block
            u32 type = c->ids[c->functions[function].id].type;
            if (param_index != (i32)(spirv_def(c, type)[0] >> 16) - 3) return spirv_fail(c, at, "the function has %i parameters, its type more", param_index);
            param_index = 1 << 20;   // no more parameters
            break;
        }
        case SPV_OP_FUNCTION_CALL: {
            u32 callee = w[3];
            if (c->ids[callee].offset >= c->ids[c->functions[function].id].offset)
                return spirv_fail(c, at, "calls %%%u, which is not defined above its caller (no recursion)", callee);
            u32 type = c->ids[callee].type;
            const u32* t = spirv_def(c, type);
            i32 params = (i32)(t[0] >> 16) - 3;
            if (t[2] != rt) return spirv_fail(c, at, "the result type is not %%%u's return type", callee);
            if (length - 4 != params) return spirv_fail(c, at, "%i arguments for %i parameters", length - 4, params);
            for (i32 i = 0; i < params; i++) if (spirv_value_type(c, w[4 + i]) != t[3 + i]) return spirv_fail(c, at, "argument %i has the wrong type", i);
            break;
        }
        case SPV_OP_RETURN:
            if (spirv_type_op(c, c->functions[function].return_type) != SPV_OP_TYPE_VOID) return spirv_fail(c, at, "OpReturn in a function that returns a value");
            break;
        case SPV_OP_RETURN_VALUE:
            if (spirv_value_type(c, w[1]) != c->functions[function].return_type) return spirv_fail(c, at, "the value is not the function's return type");
            break;
        case SPV_OP_BRANCH_CONDITIONAL:
            if (spirv_type_op(c, spirv_value_type(c, w[1])) != SPV_OP_TYPE_BOOL) return spirv_fail(c, at, "the condition is not a bool scalar");
            if (length != 4) return spirv_fail(c, at, "branch weights are not written");
            break;
        case SPV_OP_SELECTION_MERGE:
            if (w[2] != 0) return spirv_fail(c, at, "selection control %u (None)", w[2]);
            break;
        case SPV_OP_LOOP_MERGE:
            if (w[3] != 0) return spirv_fail(c, at, "loop control %u (None)", w[3]);
            break;
        // ---- composites
        case SPV_OP_COMPOSITE_CONSTRUCT: {
            i32 parts = length - 3;
            if (spirv_type_op(c, rt) == SPV_OP_TYPE_STRUCT) {
                if (parts != spirv_struct_members(c, rt)) return spirv_fail(c, at, "%i constituents for %i members", parts, spirv_struct_members(c, rt));
                for (i32 i = 0; i < parts; i++) if (spirv_value_type(c, w[3 + i]) != spirv_def(c, rt)[2 + i]) return spirv_fail(c, at, "constituent %i has the wrong type", i);
            } else if (spirv_width(c, rt) >= 2) {
                i32 components = 0;
                for (i32 i = 0; i < parts; i++) {
                    u32 t = spirv_value_type(c, w[3 + i]);
                    if (spirv_component(c, t) != spirv_component(c, rt)) return spirv_fail(c, at, "constituent %%%u is not of the component type", w[3 + i]);
                    components += spirv_width(c, t);
                }
                if (components != spirv_width(c, rt) || parts < 2) return spirv_fail(c, at, "%i components for a %i-vector", components, spirv_width(c, rt));
            } else {
                return spirv_fail(c, at, "constructs a scalar");
            }
            break;
        }
        case SPV_OP_COMPOSITE_EXTRACT: {
            u32 t = spirv_value_type(c, w[3]);
            for (i32 i = 4; i < length; i++) {
                if (spirv_has_member(c, t, w[i])) t = spirv_def(c, t)[2 + w[i]];
                else if (spirv_type_op(c, t) == SPV_OP_TYPE_VECTOR && w[i] < spirv_def(c, t)[3]) t = spirv_def(c, t)[2];
                else return spirv_fail(c, at, "index %u is outside the composite", w[i]);
            }
            if (t != rt || length < 5) return spirv_fail(c, at, "the extracted type is not the result type");
            break;
        }
        case SPV_OP_VECTOR_SHUFFLE: {
            u32 a = spirv_value_type(c, w[3]), b = spirv_value_type(c, w[4]);
            if (spirv_width(c, a) < 2 || spirv_width(c, b) < 2 || spirv_component(c, a) != spirv_component(c, rt) || spirv_component(c, b) != spirv_component(c, rt))
                return spirv_fail(c, at, "shuffles vectors of the result's component type");
            if (length - 5 != spirv_width(c, rt) || spirv_width(c, rt) < 2) return spirv_fail(c, at, "%i components for a %i-vector", length - 5, spirv_width(c, rt));
            for (i32 i = 5; i < length; i++) if (w[i] >= (u32)(spirv_width(c, a) + spirv_width(c, b))) return spirv_fail(c, at, "component %u is outside both vectors", w[i]);
            break;
        }
        // ---- images
        case SPV_OP_SAMPLED_IMAGE:
            if (spirv_type_op(c, rt) != SPV_OP_TYPE_SAMPLED_IMAGE || spirv_value_type(c, w[3]) != spirv_def(c, rt)[2] ||
                spirv_type_op(c, spirv_value_type(c, w[4])) != SPV_OP_TYPE_SAMPLER)
                return spirv_fail(c, at, "combines an image of the result's image type with a sampler");
            break;
        case SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD: {
            u32 sampled = spirv_value_type(c, w[3]);
            u32 uv = spirv_value_type(c, w[4]);
            if (spirv_type_op(c, sampled) != SPV_OP_TYPE_SAMPLED_IMAGE) return spirv_fail(c, at, "%%%u is not a sampled image", w[3]);
            if (!spirv_is_float(c, uv) || spirv_width(c, uv) != 2) return spirv_fail(c, at, "a 2D image takes float2 coordinates");
            if (w[5] != SPV_IMAGE_OPERANDS_LOD || length != 7) return spirv_fail(c, at, "the image operands are Lod alone");
            u32 lod = spirv_value_type(c, w[6]);
            if (!spirv_is_float(c, lod) || spirv_width(c, lod) != 1) return spirv_fail(c, at, "the Lod is a float scalar");
            if (!spirv_is_float(c, rt) || spirv_width(c, rt) != 4) return spirv_fail(c, at, "the result is a float4");
            break;
        }
        // ---- conversions
        case SPV_OP_CONVERT_F_TO_U: case SPV_OP_CONVERT_F_TO_S: case SPV_OP_CONVERT_S_TO_F: case SPV_OP_CONVERT_U_TO_F: case SPV_OP_BITCAST: {
            u32 from = spirv_value_type(c, w[3]);
            if (spirv_width(c, from) != spirv_width(c, rt) || !spirv_width(c, rt)) return spirv_fail(c, at, "converts between types of different widths");
            b32 ok = op == SPV_OP_CONVERT_F_TO_U ? spirv_is_float(c, from) && spirv_is_unsigned(c, rt)
                   : op == SPV_OP_CONVERT_F_TO_S ? spirv_is_float(c, from) && spirv_is_signed(c, rt)
                   : op == SPV_OP_CONVERT_S_TO_F ? spirv_is_signed(c, from) && spirv_is_float(c, rt)
                   : op == SPV_OP_CONVERT_U_TO_F ? spirv_is_unsigned(c, from) && spirv_is_float(c, rt)
                   : spirv_is_int(c, from) && spirv_is_int(c, rt) && from != rt;
            if (!ok) return spirv_fail(c, at, "the operand and result types do not fit the conversion");
            break;
        }
        // ---- arithmetic
        case SPV_OP_F_NEGATE: case SPV_OP_S_NEGATE: case SPV_OP_NOT: case SPV_OP_LOGICAL_NOT: {
            b32 ok = op == SPV_OP_F_NEGATE ? spirv_is_float(c, rt) : op == SPV_OP_S_NEGATE ? spirv_is_signed(c, rt) : op == SPV_OP_NOT ? spirv_is_int(c, rt) : spirv_is_bool(c, rt);
            if (!ok || !spirv_operands_are(c, at, 3, 1, rt)) return spirv_fail(c, at, "the operand and result are not one %s type", op == SPV_OP_F_NEGATE ? "float" : op == SPV_OP_LOGICAL_NOT ? "bool" : "int");
            break;
        }
        case SPV_OP_F_ADD: case SPV_OP_F_SUB: case SPV_OP_F_MUL: case SPV_OP_F_DIV: case SPV_OP_F_REM: case SPV_OP_F_MOD:
            if (!spirv_is_float(c, rt) || !spirv_operands_are(c, at, 3, 2, rt)) return spirv_fail(c, at, "the operands and result are not one float type");
            break;
        case SPV_OP_I_ADD: case SPV_OP_I_SUB: case SPV_OP_I_MUL: case SPV_OP_BITWISE_AND: case SPV_OP_BITWISE_OR: case SPV_OP_BITWISE_XOR:
            if (!spirv_is_int(c, rt) || !spirv_operands_are(c, at, 3, 2, rt)) return spirv_fail(c, at, "the operands and result are not one int type");
            break;
        case SPV_OP_S_DIV: case SPV_OP_S_REM: case SPV_OP_S_MOD:
            if (!spirv_is_signed(c, rt) || !spirv_operands_are(c, at, 3, 2, rt)) return spirv_fail(c, at, "the operands and result are not one signed int type");
            break;
        case SPV_OP_U_DIV: case SPV_OP_U_MOD:
            if (!spirv_is_unsigned(c, rt) || !spirv_operands_are(c, at, 3, 2, rt)) return spirv_fail(c, at, "the operands and result are not one unsigned int type");
            break;
        case SPV_OP_SHIFT_LEFT_LOGICAL: case SPV_OP_SHIFT_RIGHT_LOGICAL: case SPV_OP_SHIFT_RIGHT_ARITHMETIC: {
            u32 amount = spirv_value_type(c, w[4]);
            if (!spirv_is_int(c, rt) || !spirv_operands_are(c, at, 3, 1, rt) || !spirv_is_int(c, amount) || spirv_width(c, amount) != spirv_width(c, rt))
                return spirv_fail(c, at, "shifts an int by an int of the same width");
            break;
        }
        case SPV_OP_VECTOR_TIMES_SCALAR:
            if (!spirv_is_float(c, rt) || spirv_width(c, rt) < 2 || !spirv_operands_are(c, at, 3, 1, rt) || spirv_value_type(c, w[4]) != spirv_component(c, rt))
                return spirv_fail(c, at, "multiplies a float vector by its component type");
            break;
        case SPV_OP_DOT: {
            u32 a = spirv_value_type(c, w[3]);
            if (!spirv_is_float(c, rt) || spirv_width(c, rt) != 1 || spirv_width(c, a) < 2 || spirv_component(c, a) != rt || !spirv_operands_are(c, at, 3, 2, a))
                return spirv_fail(c, at, "dots two float vectors of one type into their component type");
            break;
        }
        // ---- relational and logical
        case SPV_OP_LOGICAL_AND: case SPV_OP_LOGICAL_OR: case SPV_OP_LOGICAL_EQUAL: case SPV_OP_LOGICAL_NOT_EQUAL:
            if (!spirv_is_bool(c, rt) || !spirv_operands_are(c, at, 3, 2, rt)) return spirv_fail(c, at, "the operands and result are not one bool type");
            break;
        case SPV_OP_SELECT: {
            u32 condition = spirv_value_type(c, w[3]);
            if (!spirv_width(c, rt) || !spirv_is_bool(c, condition) || spirv_width(c, condition) != spirv_width(c, rt) || !spirv_operands_are(c, at, 4, 2, rt))
                return spirv_fail(c, at, "selects between two values of the result type with a bool of its width (SPIR-V 1.0)");
            break;
        }
        case SPV_OP_I_EQUAL: case SPV_OP_I_NOT_EQUAL:
        case SPV_OP_U_GREATER_THAN: case SPV_OP_U_GREATER_THAN_EQUAL: case SPV_OP_U_LESS_THAN: case SPV_OP_U_LESS_THAN_EQUAL:
        case SPV_OP_S_GREATER_THAN: case SPV_OP_S_GREATER_THAN_EQUAL: case SPV_OP_S_LESS_THAN: case SPV_OP_S_LESS_THAN_EQUAL:
        case SPV_OP_F_ORD_EQUAL: case SPV_OP_F_UNORD_EQUAL: case SPV_OP_F_ORD_NOT_EQUAL: case SPV_OP_F_UNORD_NOT_EQUAL:
        case SPV_OP_F_ORD_LESS_THAN: case SPV_OP_F_UNORD_LESS_THAN: case SPV_OP_F_ORD_GREATER_THAN: case SPV_OP_F_UNORD_GREATER_THAN:
        case SPV_OP_F_ORD_LESS_THAN_EQUAL: case SPV_OP_F_UNORD_LESS_THAN_EQUAL: case SPV_OP_F_ORD_GREATER_THAN_EQUAL: case SPV_OP_F_UNORD_GREATER_THAN_EQUAL: {
            u32 a = spirv_value_type(c, w[3]);
            b32 ok = op <= SPV_OP_I_NOT_EQUAL ? spirv_is_int(c, a)
                   : op >= SPV_OP_F_ORD_EQUAL ? spirv_is_float(c, a)
                   : (op == SPV_OP_U_GREATER_THAN || op == SPV_OP_U_GREATER_THAN_EQUAL || op == SPV_OP_U_LESS_THAN || op == SPV_OP_U_LESS_THAN_EQUAL) ? spirv_is_unsigned(c, a)
                   : spirv_is_signed(c, a);
            if (!ok || !spirv_operands_are(c, at, 3, 2, a)) return spirv_fail(c, at, "compares two operands of one %s type", op <= SPV_OP_I_NOT_EQUAL ? "int" : op >= SPV_OP_F_ORD_EQUAL ? "float" : "int of the opcode's signedness");
            if (!spirv_is_bool(c, rt) || spirv_width(c, rt) != spirv_width(c, a)) return spirv_fail(c, at, "the result is a bool of the operands' width");
            break;
        }
        // ---- GLSL.std.450
        case SPV_OP_EXT_INST: {
            if (w[3] != c->glsl || !c->glsl) return spirv_fail(c, at, "%%%u is not the GLSL.std.450 import", w[3]);
            u32 which = w[4];
            i32 args = length - 5;
            b32 ok;
            switch (which) {
            case SPV_GLSL_FABS: case SPV_GLSL_FSIGN: case SPV_GLSL_FLOOR: case SPV_GLSL_CEIL: case SPV_GLSL_FRACT: case SPV_GLSL_SQRT: case SPV_GLSL_SIN: case SPV_GLSL_COS:
                ok = args == 1 && spirv_is_float(c, rt) && spirv_operands_are(c, at, 5, 1, rt);
                break;
            case SPV_GLSL_SABS: ok = args == 1 && spirv_is_signed(c, rt) && spirv_operands_are(c, at, 5, 1, rt); break;
            case SPV_GLSL_FMIN: case SPV_GLSL_FMAX: case SPV_GLSL_STEP: ok = args == 2 && spirv_is_float(c, rt) && spirv_operands_are(c, at, 5, 2, rt); break;
            case SPV_GLSL_SMIN: case SPV_GLSL_SMAX: ok = args == 2 && spirv_is_signed(c, rt) && spirv_operands_are(c, at, 5, 2, rt); break;
            case SPV_GLSL_UMIN: case SPV_GLSL_UMAX: ok = args == 2 && spirv_is_unsigned(c, rt) && spirv_operands_are(c, at, 5, 2, rt); break;
            case SPV_GLSL_FCLAMP: case SPV_GLSL_FMIX: ok = args == 3 && spirv_is_float(c, rt) && spirv_operands_are(c, at, 5, 3, rt); break;
            case SPV_GLSL_SCLAMP: ok = args == 3 && spirv_is_signed(c, rt) && spirv_operands_are(c, at, 5, 3, rt); break;
            case SPV_GLSL_UCLAMP: ok = args == 3 && spirv_is_unsigned(c, rt) && spirv_operands_are(c, at, 5, 3, rt); break;
            case SPV_GLSL_LENGTH: {
                u32 x = args == 1 ? spirv_value_type(c, w[5]) : 0;
                ok = args == 1 && spirv_is_float(c, rt) && spirv_width(c, rt) == 1 && spirv_component(c, x) == rt;
                break;
            }
            case SPV_GLSL_UNPACK_HALF_2X16: {
                u32 x = args == 1 ? spirv_value_type(c, w[5]) : 0;
                ok = args == 1 && spirv_is_float(c, rt) && spirv_width(c, rt) == 2 && spirv_is_unsigned(c, x) && spirv_width(c, x) == 1;
                break;
            }
            default: return spirv_fail(c, at, "GLSL.std.450 instruction %u is not one shader.exe emits", which);
            }
            if (!ok) return spirv_fail(c, at, "the operands of %s do not fit its rule", SPV_GLSL_NAMES[which]);
            break;
        }
        default: break;
        }
        at += length;
    }
    if (c->entry_model == SPV_EXECUTION_MODEL_FRAGMENT && !c->origin_upper_left) return spirv_fail(c, c->entry_offset, "a fragment entry point needs OriginUpperLeft (Vulkan)");
    if (c->entry_model == SPV_EXECUTION_MODEL_VERTEX && c->origin_upper_left) return spirv_fail(c, c->entry_offset, "OriginUpperLeft on a vertex entry point");
    return 1;
}

// Pass 3a: unique types and constants, Block layout, resources and the interface.
static b32 spirv_check_module(spirv_checker* c) {
    // Non-aggregate types and constants are unique (a hash of opcode and operands, result id aside).
    i32 capacity = 1;
    while (capacity < 2 * (i32)c->bound) capacity *= 2;
    u32* slots = (u32*)bmf_arena_push_zero(c->arena, (i64)capacity * 4, 4);
    for (u32 id = 1; id < c->bound; id++) {
        const spirv_check_id* x = &c->ids[id];
        if ((x->kind != SPIRV_KIND_TYPE && x->kind != SPIRV_KIND_CONSTANT) || x->opcode == SPV_OP_TYPE_STRUCT) continue;
        const u32* inst = c->words + x->offset;
        i32 length = (i32)(inst[0] >> 16);
        i32 result_at = x->kind == SPIRV_KIND_TYPE ? 1 : 2;
        u32 hash = 2166136261u;
        for (i32 i = 0; i < length; i++) if (i != result_at) { hash ^= inst[i]; hash *= 16777619u; }
        u32 slot = hash & (u32)(capacity - 1);
        while (slots[slot]) {
            const u32* other = c->words + c->ids[slots[slot]].offset;
            b32 same = other[0] == inst[0];
            for (i32 i = 1; i < length && same; i++) if (i != result_at && other[i] != inst[i]) same = 0;
            if (same) return spirv_fail(c, x->offset, "%%%u repeats %%%u (types and constants are emitted once)", id, slots[slot]);
            slot = (slot + 1) & (u32)(capacity - 1);
        }
        slots[slot] = id;
    }
    // Block structs: an Offset on every member, std140 alignment, in order, no overlap.
    for (u32 id = 1; id < c->bound; id++) {
        if (!(c->ids[id].decorations & SPIRV_DECO_BLOCK)) continue;
        i32 members = spirv_struct_members(c, id);
        i32 previous_end = 0;
        for (i32 m = 0; m < members; m++) {
            i32 offset = -1;
            for (i32 at = 5; at < c->count; at += (i32)(c->words[at] >> 16)) {
                const u32* w = c->words + at;
                if ((w[0] & 0xFFFFu) == SPV_OP_MEMBER_DECORATE && w[1] == id && w[2] == (u32)m) {
                    if (w[4] >= 65536) return spirv_fail(c, at, "Offset %u is past 64 KiB (a uniform block is at most 16 KiB on every Vulkan device)", w[4]);
                    offset = (i32)w[4];
                }
                if ((w[0] & 0xFFFFu) == SPV_OP_FUNCTION) break;
            }
            if (offset < 0) return spirv_fail(c, c->ids[id].offset, "member %i of Block %%%u has no Offset", m, id);
            u32 member = spirv_def(c, id)[2 + m];
            i32 width = spirv_width(c, member);
            if (!width || spirv_is_bool(c, member)) return spirv_fail(c, c->ids[id].offset, "member %i of Block %%%u is not a 32-bit int or float scalar or vector", m, id);
            i32 align = width == 1 ? 4 : width == 2 ? 8 : 16;
            if (offset % align != 0) return spirv_fail(c, c->ids[id].offset, "member %i of Block %%%u at offset %i: std140 aligns it to %i", m, id, offset, align);
            if (offset < previous_end) return spirv_fail(c, c->ids[id].offset, "member %i of Block %%%u at offset %i overlaps the member before it (which ends at %i)", m, id, offset, previous_end);
            previous_end = offset + 4 * width;
        }
    }
    // Resources and the interface.
    u32 bindings_seen = 0;
    i32 locations[2][64];
    i32 location_counts[2] = { 0, 0 };
    i32 interface_count = 0;
    b32 fragment = c->entry_model == SPV_EXECUTION_MODEL_FRAGMENT;
    for (u32 id = 1; id < c->bound; id++) {
        const spirv_check_id* x = &c->ids[id];
        if (x->kind != SPIRV_KIND_VARIABLE || x->function >= 0) continue;
        u32 pointee = spirv_pointee(c, x->type);
        if (x->storage == SPV_STORAGE_UNIFORM || x->storage == SPV_STORAGE_UNIFORM_CONSTANT) {
            if (!(x->decorations & SPIRV_DECO_SET) || x->set != 0 || !(x->decorations & SPIRV_DECO_BINDING))
                return spirv_fail(c, x->offset, "resource %%%u needs DescriptorSet 0 and a Binding", id);
            u32 low = x->storage == SPV_STORAGE_UNIFORM ? 0 : spirv_type_op(c, pointee) == SPV_OP_TYPE_IMAGE ? 8 : 16;
            u32 high = low == 0 ? 3 : low == 8 ? 15 : 19;
            if (x->binding < low || x->binding > high) return spirv_fail(c, x->offset, "resource %%%u at binding %u: its kind uses bindings %u..%u", id, x->binding, low, high);
            if ((bindings_seen >> x->binding) & 1) return spirv_fail(c, x->offset, "binding %u is used twice", x->binding);
            bindings_seen |= 1u << x->binding;
            if (x->storage == SPV_STORAGE_UNIFORM && !(c->ids[pointee].decorations & SPIRV_DECO_BLOCK))
                return spirv_fail(c, x->offset, "the uniform block %%%u is not decorated Block", pointee);
            if (x->decorations & (SPIRV_DECO_LOCATION | SPIRV_DECO_BUILTIN | SPIRV_DECO_FLAT)) return spirv_fail(c, x->offset, "a resource with an interface decoration");
            continue;
        }
        if (x->storage != SPV_STORAGE_INPUT && x->storage != SPV_STORAGE_OUTPUT) continue;
        b32 is_input = x->storage == SPV_STORAGE_INPUT;
        interface_count++;
        b32 has_location = (x->decorations & SPIRV_DECO_LOCATION) != 0, has_builtin = (x->decorations & SPIRV_DECO_BUILTIN) != 0;
        if (has_location == has_builtin) return spirv_fail(c, x->offset, "interface %%%u needs exactly one of Location and BuiltIn", id);
        if (x->decorations & (SPIRV_DECO_SET | SPIRV_DECO_BINDING)) return spirv_fail(c, x->offset, "interface %%%u has a descriptor decoration", id);
        if (!spirv_width(c, pointee) || spirv_is_bool(c, pointee)) return spirv_fail(c, x->offset, "interface %%%u is not an int or float scalar or vector", id);
        if (has_builtin) {
            b32 float4 = spirv_is_float(c, pointee) && spirv_width(c, pointee) == 4;
            b32 int1 = spirv_is_int(c, pointee) && spirv_width(c, pointee) == 1;
            b32 ok = !fragment && is_input ? (x->builtin == SPV_BUILTIN_VERTEX_INDEX || x->builtin == SPV_BUILTIN_INSTANCE_INDEX) && int1
                   : !fragment && !is_input ? x->builtin == SPV_BUILTIN_POSITION && float4
                   : fragment && is_input ? x->builtin == SPV_BUILTIN_FRAG_COORD && float4
                   : 0;
            if (!ok) return spirv_fail(c, x->offset, "BuiltIn %u on a %s %s of this type", x->builtin, fragment ? "fragment" : "vertex", is_input ? "input" : "output");
        } else {
            i32 side = is_input ? 0 : 1;
            for (i32 i = 0; i < location_counts[side]; i++)
                if (locations[side][i] == (i32)x->location) return spirv_fail(c, x->offset, "Location %u is used twice by the %s", x->location, is_input ? "inputs" : "outputs");
            if (x->location >= 32 || location_counts[side] >= 64) return spirv_fail(c, x->offset, "Location %u is out of range", x->location);
            locations[side][location_counts[side]++] = (i32)x->location;
            if (fragment && is_input && spirv_is_int(c, pointee) && !(x->decorations & SPIRV_DECO_FLAT))
                return spirv_fail(c, x->offset, "the integer fragment input %%%u (Location %u) is not decorated Flat (Vulkan)", id, x->location);
        }
        if ((x->decorations & SPIRV_DECO_FLAT) && has_builtin) return spirv_fail(c, x->offset, "Flat on a built-in");
        // Listed by the entry point.
        const u32* entry = c->words + c->entry_offset;
        i32 length = (i32)(entry[0] >> 16);
        i32 listed = 0;
        i32 first = 3;
        while (first < length) {   // skip the name string
            u32 word = entry[first++];
            if (!(word & 0xFF000000u) || !(word & 0xFF0000u) || !(word & 0xFF00u) || !(word & 0xFFu)) break;
        }
        for (i32 i = first; i < length; i++) if (entry[i] == id) listed++;
        if (listed != 1) return spirv_fail(c, c->entry_offset, "interface %%%u is listed %i times (once)", id, listed);
    }
    {
        const u32* entry = c->words + c->entry_offset;
        i32 length = (i32)(entry[0] >> 16);
        i32 first = 3;
        while (first < length) {
            u32 word = entry[first++];
            if (!(word & 0xFF000000u) || !(word & 0xFF0000u) || !(word & 0xFF00u) || !(word & 0xFFu)) break;
        }
        if (length - first != interface_count) return spirv_fail(c, c->entry_offset, "the entry point lists %i ids for %i Input and Output variables", length - first, interface_count);
    }
    return 1;
}

// Pass 3b: structured control flow and dominance, one function at a time.
static b32 spirv_check_control_flow(spirv_checker* c, i32 f) {
    const spirv_check_function* fn = &c->functions[f];
    i32 n = fn->block_count;
    i32 first = fn->first_block;
    i64 mark = bmf_arena_mark(c->arena);
    // Successors (at most 2 per block: the merge and continue targets are not edges).
    i32* successors = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 2 * 4, 4);
    i32* order = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 4, 4);        // reverse postorder number, -1 unreachable
    i32* rpo = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 4, 4);          // blocks in reverse postorder
    i32* idom = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 4, 4);
    i32* stack = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 2 * 4, 4);
    u8* state = (u8*)bmf_arena_push_zero(c->arena, n, 1);
    i32* merge_of = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 4, 4);     // block -> the header whose merge block it is, or -1
    i32* continue_of = (i32*)bmf_arena_push_aligned(c->arena, (i64)n * 4, 4);  // block -> the loop header whose continue target it is, or -1
    for (i32 b = 0; b < n; b++) { merge_of[b] = -1; continue_of[b] = -1; order[b] = -1; idom[b] = -1; }
    for (i32 b = 0; b < n; b++) {
        const spirv_check_block* block = &c->blocks[first + b];
        const u32* end = c->words + block->end;
        u32 op = end[0] & 0xFFFFu;
        successors[2 * b] = successors[2 * b + 1] = -1;
        if (op == SPV_OP_BRANCH) successors[2 * b] = c->ids[end[1]].block - first;
        if (op == SPV_OP_BRANCH_CONDITIONAL) {
            successors[2 * b] = c->ids[end[2]].block - first;
            successors[2 * b + 1] = end[2] == end[3] ? -1 : c->ids[end[3]].block - first;
        }
        if (block->merge >= 0) {
            const u32* merge = c->words + block->merge;
            u32 merge_op = merge[0] & 0xFFFFu;
            if (block->merge + (i32)(merge[0] >> 16) != block->end) return spirv_fail(c, block->merge, "the merge instruction is not just before the terminator");
            if (merge_op == SPV_OP_SELECTION_MERGE && op != SPV_OP_BRANCH_CONDITIONAL) return spirv_fail(c, block->end, "OpSelectionMerge is followed by OpBranchConditional");
            if (merge_op == SPV_OP_LOOP_MERGE && op != SPV_OP_BRANCH && op != SPV_OP_BRANCH_CONDITIONAL) return spirv_fail(c, block->end, "OpLoopMerge is followed by a branch");
            i32 m = c->ids[merge[1]].block - first;
            if (m == b) return spirv_fail(c, block->merge, "a header is its own merge block");
            if (merge_of[m] >= 0) return spirv_fail(c, block->merge, "%%%u is the merge block of two headers (%%%u and %%%u)", merge[1], c->blocks[first + merge_of[m]].label, block->label);
            merge_of[m] = b;
            if (merge_op == SPV_OP_LOOP_MERGE) {
                i32 k = c->ids[merge[2]].block - first;
                if (k == m) return spirv_fail(c, block->merge, "the continue target is the merge block");
                if (continue_of[k] >= 0) return spirv_fail(c, block->merge, "%%%u is the continue target of two loops", merge[2]);
                continue_of[k] = b;
            }
        }
    }
    // A conditional branch to two different blocks needs a merge instruction, unless a target is
    // a merge block or continue target (a break or continue).
    for (i32 b = 0; b < n; b++) {
        const spirv_check_block* block = &c->blocks[first + b];
        const u32* end = c->words + block->end;
        if ((end[0] & 0xFFFFu) != SPV_OP_BRANCH_CONDITIONAL || end[2] == end[3] || block->merge >= 0) continue;
        i32 t = c->ids[end[2]].block - first, e = c->ids[end[3]].block - first;
        if (merge_of[t] < 0 && merge_of[e] < 0 && continue_of[t] < 0 && continue_of[e] < 0)
            return spirv_fail(c, block->end, "a conditional branch without OpSelectionMerge (structured control flow): block %%%u", block->label);
    }
    // Reverse postorder from the first block (iterative depth-first search).
    i32 visited = 0, top = 0;
    stack[top++] = 0;
    state[0] = 1;
    i32* post = rpo;   // filled in postorder, reversed below
    while (top > 0) {
        i32 b = stack[top - 1];
        i32 next = -1;
        for (i32 s = 0; s < 2 && next < 0; s++) {
            i32 succ = successors[2 * b + s];
            if (succ >= 0 && state[succ] == 0) next = succ;
        }
        if (next >= 0) {
            state[next] = 1;
            stack[top++] = next;
        } else {
            post[visited++] = b;
            top--;
        }
    }
    for (i32 i = 0; i < visited / 2; i++) { i32 t = post[i]; post[i] = post[visited - 1 - i]; post[visited - 1 - i] = t; }
    for (i32 i = 0; i < visited; i++) order[rpo[i]] = i;
    // Immediate dominators (Cooper, Harvey and Kennedy: iterate over the reverse postorder).
    idom[0] = 0;
    for (b32 changed = 1; changed;) {
        changed = 0;
        for (i32 i = 1; i < visited; i++) {
            i32 b = rpo[i];
            i32 best = -1;
            for (i32 p = 0; p < n; p++) {   // predecessors: blocks with an edge to b
                if (order[p] < 0 || idom[p] < 0) continue;
                if (successors[2 * p] != b && successors[2 * p + 1] != b) continue;
                if (best < 0) { best = p; continue; }
                i32 x = p, y = best;
                while (x != y) {
                    while (order[x] > order[y]) x = idom[x];
                    while (order[y] > order[x]) y = idom[y];
                }
                best = x;
            }
            if (best >= 0 && idom[b] != best) { idom[b] = best; changed = 1; }
        }
    }
    // Block order: a reachable block comes after its immediate dominator. Headers dominate their
    // merge blocks and continue targets. Back edges go to loop headers from their continue construct.
    for (i32 b = 1; b < n; b++) {
        if (order[b] < 0) continue;
        if (idom[b] >= b) return spirv_fail(c, c->blocks[first + b].start, "block %%%u comes before its dominator %%%u", c->blocks[first + b].label, c->blocks[first + idom[b]].label);
    }
    for (i32 b = 0; b < n; b++) {
        if (order[b] < 0) continue;
        if (merge_of[b] >= 0 || continue_of[b] >= 0) {
            i32 header = merge_of[b] >= 0 ? merge_of[b] : continue_of[b];
            if (order[header] >= 0) {
                i32 x = b;
                while (x != header && x != 0) x = idom[x];
                if (x != header) return spirv_fail(c, c->blocks[first + header].merge, "header %%%u does not dominate %%%u", c->blocks[first + header].label, c->blocks[first + b].label);
            }
        }
        for (i32 s = 0; s < 2; s++) {
            i32 target = successors[2 * b + s];
            if (target < 0 || target > b) continue;
            // A back edge: to a loop header, from a block its continue target dominates.
            const spirv_check_block* header = &c->blocks[first + target];
            if (header->merge < 0 || (c->words[header->merge] & 0xFFFFu) != SPV_OP_LOOP_MERGE)
                return spirv_fail(c, c->blocks[first + b].end, "a branch back to %%%u, which is not a loop header", header->label);
            i32 k = c->ids[c->words[header->merge + 2]].block - first;
            i32 x = b;
            while (x != k && x != 0) x = idom[x];
            if (x != k) return spirv_fail(c, c->blocks[first + b].end, "the back edge to %%%u does not come from its continue construct", header->label);
        }
    }
    // Values are used only where their definition dominates the use.
    spirv_operand operands[SPIRV_MAX_OPERANDS];
    for (i32 b = 0; b < n; b++) {
        if (order[b] < 0) continue;
        const spirv_check_block* block = &c->blocks[first + b];
        for (i32 at = block->start; at <= block->end; at += (i32)(c->words[at] >> 16)) {
            const u32* w = c->words + at;
            i32 count = spirv_decode(w, (i32)(w[0] >> 16), operands, SPIRV_MAX_OPERANDS);
            for (i32 k = 0; k < count; k++) {
                if (operands[k].kind != 'i') continue;
                const spirv_check_id* x = &c->ids[w[operands[k].at]];
                if (x->kind != SPIRV_KIND_VALUE || x->block < 0) continue;
                i32 d = x->block - first;
                if (d == b) continue;   // same block: defined above (pass 1)
                i32 y = b;
                while (y != d && y != 0) y = idom[y];
                if (y != d) return spirv_fail(c, at, "%%%u is used where its definition (block %%%u) does not dominate", w[operands[k].at], c->blocks[x->block].label);
            }
        }
    }
    bmf_arena_pop_to(c->arena, mark);
    return 1;
}

b32 bmf_shader_spirv_check(const u32* words, i32 count, bmf_arena* arena, char* error, i32 capacity) {
    spirv_checker checker;
    bmf_memset(&checker, 0, sizeof checker);
    spirv_checker* c = &checker;
    c->words = words;
    c->count = count;
    c->arena = arena;
    c->error = error;
    c->capacity = capacity;
    if (capacity > 0) error[0] = 0;
    if (count < 5) return spirv_fail(c, -1, "%i words: shorter than the header", count);
    if (words[0] != SPV_MAGIC) return spirv_fail(c, -1, "magic 0x%08x (0x07230203)", words[0]);
    if (words[1] != SPV_VERSION_1_0) return spirv_fail(c, -1, "version 0x%08x (shader.exe writes 1.0: 0x00010000)", words[1]);
    if (words[4] != 0) return spirv_fail(c, -1, "schema %u (0)", words[4]);
    if (words[3] < 2 || words[3] > (u32)count) return spirv_fail(c, -1, "the bound %u does not fit a module of %i words", words[3], count);
    if ((words[5] & 0xFFFFu) != SPV_OP_CAPABILITY) return spirv_fail(c, 5, "the first instruction is not OpCapability");
    c->bound = words[3];
    i64 mark = bmf_arena_mark(arena);
    c->ids = (spirv_check_id*)bmf_arena_push_zero(arena, (i64)c->bound * (i64)sizeof(spirv_check_id), 8);
    c->blocks = (spirv_check_block*)bmf_arena_push_zero(arena, (i64)count * (i64)sizeof(spirv_check_block) / 2 + 1, 8);
    c->functions = (spirv_check_function*)bmf_arena_push_zero(arena, (i64)count * (i64)sizeof(spirv_check_function) / 5 + 1, 8);
    b32 ok = spirv_check_structure(c) && spirv_check_instructions(c) && spirv_check_module(c);
    for (i32 f = 0; ok && f < c->function_count; f++) ok = spirv_check_control_flow(c, f);
    if (ok && c->ids[c->entry_function].kind != SPIRV_KIND_FUNCTION) ok = spirv_fail(c, c->entry_offset, "the entry point is not a function");
    if (ok) {
        const u32* t = spirv_def(c, c->ids[c->entry_function].type);
        if (spirv_type_op(c, t[2]) != SPV_OP_TYPE_VOID || (t[0] >> 16) != 3) ok = spirv_fail(c, c->entry_offset, "the entry point is a void function without parameters");
    }
    bmf_arena_pop_to(arena, mark);
    return ok;
}
