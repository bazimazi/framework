// shader.h: the bmf shader language front end (task 3-01, D-27 as amended by A-14). The language
// reference is shaders/README.md; the tool's notes are tools/shader/README.md.
//
// One source file (`.bsl`) = one shader id: one `vertex` and one `fragment` function plus the
// structs, consts, functions and resources they use. The front end is three passes over an arena:
//   shader_lex.c    the lexer (tokens on demand, 3 tokens of lookahead)
//   shader_parse.c  recursive descent into the AST below (syntax only: names are unresolved)
//   shader_check.c  name resolution, types, constant evaluation and every language rule; it fills
//                   in the resolved fields (types, symbols, uniform offsets, varying locations)
// and bmf_shader_dump prints the checked AST (tests and `shader.exe --ast`). Back ends read only
// checked modules: shader_hlsl.c and shader_wgsl.c (3-02), shader_spirv.c (3-04, with its checker
// shader_spirv_check.c and disassembler shader_spirv_dis.c) and shader_msl.c (3-05).
//
// Diagnostics: the first error stops the compile. It is one line in the clang format (D-12):
//   <path>:<line>:<column>: error: <message> [<category>]
// line and column are 1-based (columns count bytes). Categories are bmf_shader_error (the names
// in BMF_SHADER_ERROR_NAMES, listed in shaders/README.md).
//
// Memory: everything (tokens are not kept; AST nodes, symbols, the module) is pushed on the
// caller's arena; nothing is freed until the caller pops it. Hostile input is an error, never a
// crash: the source is read only inside [0, length), nesting is bounded (BMF_SHADER_MAX_DEPTH) and
// so is every table.
#ifndef BMF_SHADER_H
#define BMF_SHADER_H

enum {
    BMF_SHADER_MAX_SOURCE = 1 << 20,          // bytes of one source file
    BMF_SHADER_MAX_IDENT = 64,                // bytes of one identifier
    BMF_SHADER_MAX_DEPTH = 128,               // nested statements plus the depth of their expression trees
    BMF_SHADER_MAX_STRUCTS = 32,
    BMF_SHADER_MAX_MEMBERS = 32,              // per struct and per uniform block
    BMF_SHADER_MAX_FUNCTIONS = 64,
    BMF_SHADER_MAX_PARAMS = 16,
    BMF_SHADER_MAX_ARGS = 16,                 // call and constructor arguments
    BMF_SHADER_MAX_CONSTS = 256,              // global consts
    BMF_SHADER_MAX_LOOP_ITERATIONS = 1024,    // trip count of one `for`
    BMF_SHADER_UNIFORM_SLOTS = 4,             // gpu.h BMF_GPU_MAX_BIND_UNIFORMS
    BMF_SHADER_TEXTURE_SLOTS = 8,             // gpu.h BMF_GPU_MAX_BIND_TEXTURES
    BMF_SHADER_SAMPLER_SLOTS = 4,             // gpu.h BMF_GPU_MAX_BIND_SAMPLERS
    BMF_SHADER_ATTR_SLOTS = 16,               // gpu.h BMF_GPU_MAX_VERTEX_LOCATIONS
    BMF_SHADER_TARGET_SLOTS = 1,              // one color target
    // MSL (task 3-05): Metal has one buffer index space for uniform blocks and vertex buffers.
    // uniform(N) is [[buffer(N)]] (0..3) and vertex buffer i is [[buffer(16 + i)]] in the
    // pipeline's MTLVertexDescriptor (the Metal backend, 3-43, reads this constant; Metal allows
    // 31 buffer indices, so 16 + gpu.h's BMF_GPU_MAX_VERTEX_BUFFERS fits).
    BMF_SHADER_MSL_VERTEX_BUFFER_BASE = 16,
};

// Error categories, one per diagnostic (BMF_SHADER_ERROR_NAMES gives the bracketed name).
typedef enum bmf_shader_error {
    BMF_SHADER_OK = 0,
    BMF_SHADER_ERROR_LEX,          // a character, comment, number or identifier the lexer cannot read
    BMF_SHADER_ERROR_RESERVED,     // a word of HLSL or C the language does not have (with what to write)
    BMF_SHADER_ERROR_SYNTAX,       // expected one thing, found another
    BMF_SHADER_ERROR_NESTING,      // deeper than BMF_SHADER_MAX_DEPTH
    BMF_SHADER_ERROR_LIMIT,        // a table is full (structs, members, functions, ...), file too large
    BMF_SHADER_ERROR_UNKNOWN,      // an unknown identifier, type, member, function or semantic
    BMF_SHADER_ERROR_REDEFINITION, // a name declared twice or shadowing another
    BMF_SHADER_ERROR_TYPE,         // operand, argument, initializer or condition of the wrong type
    BMF_SHADER_ERROR_ARITY,        // wrong argument count
    BMF_SHADER_ERROR_RETURN,       // a missing return, code after a return, a return of the wrong type
    BMF_SHADER_ERROR_RECURSION,    // a function calling itself or a function defined below it
    BMF_SHADER_ERROR_CONSTANT,     // not a constant, division by zero, shift range, literal range
    BMF_SHADER_ERROR_LOOP,         // a `for` that is not counted with constant bounds
    BMF_SHADER_ERROR_ASSIGN,       // assignment to a const, uniform, counter, parameter-less target, ...
    BMF_SHADER_ERROR_SLOT,         // a resource or attr slot out of range, duplicated or unused
    BMF_SHADER_ERROR_INTERFACE,    // entry point inputs and outputs (semantics, flat, position)
    BMF_SHADER_ERROR_TERNARY,      // a function call or texture sample in a branch of ?:
    BMF_SHADER_ERROR_COUNT,
} bmf_shader_error;

static const char* const BMF_SHADER_ERROR_NAMES[BMF_SHADER_ERROR_COUNT] = {
    "ok", "lex", "reserved", "syntax", "nesting", "limit", "unknown", "redefinition", "type", "arity",
    "return", "recursion", "constant", "loop", "assign", "slot", "interface", "ternary",
};

// ---------------------------------------------------------------- types
typedef enum bmf_shader_base {
    BMF_SHADER_BASE_NONE = 0,       // the type of an expression that already failed (never in a checked module)
    BMF_SHADER_BASE_LITERAL_INT,    // an integer literal (or constant expression of them) not yet given a type
    BMF_SHADER_BASE_BOOL,
    BMF_SHADER_BASE_INT,
    BMF_SHADER_BASE_UINT,
    BMF_SHADER_BASE_FLOAT,
    BMF_SHADER_BASE_STRUCT,
} bmf_shader_base;

// A value type: a scalar or vector (base BOOL..FLOAT, width 1..4) or a struct (base STRUCT,
// struct_index into bmf_shader_module.structs). 32-bit only.
typedef struct bmf_shader_type {
    u8 base;
    u8 width;
    u16 struct_index;
} bmf_shader_type;

// ---------------------------------------------------------------- expressions
typedef enum bmf_shader_expr_kind {
    BMF_SHADER_EXPR_INT = 1,     // integer literal: int_value (its type says int, uint or float)
    BMF_SHADER_EXPR_FLOAT,       // float literal: float_value (f32, correctly rounded)
    BMF_SHADER_EXPR_BOOL,        // true / false: int_value 1 / 0
    BMF_SHADER_EXPR_NAME,        // a variable, const, parameter or uniform member: var
    BMF_SHADER_EXPR_MEMBER,      // operand.name of a struct: member_index
    BMF_SHADER_EXPR_SWIZZLE,     // operand.xyzw / .rgba: swizzle[0..swizzle_count) = component indices 0..3
    BMF_SHADER_EXPR_UNARY,       // op operand
    BMF_SHADER_EXPR_BINARY,      // operand op operand2
    BMF_SHADER_EXPR_SELECT,      // operand ? operand2 : operand3
    BMF_SHADER_EXPR_CALL,        // function(args)
    BMF_SHADER_EXPR_INTRINSIC,   // intrinsic(args)
    BMF_SHADER_EXPR_CONSTRUCT,   // type(args): vector construction, a scalar splat or a conversion
} bmf_shader_expr_kind;

typedef enum bmf_shader_op {
    BMF_SHADER_OP_NONE = 0,
    BMF_SHADER_OP_ADD, BMF_SHADER_OP_SUB, BMF_SHADER_OP_MUL, BMF_SHADER_OP_DIV, BMF_SHADER_OP_MOD,
    BMF_SHADER_OP_SHL, BMF_SHADER_OP_SHR,
    BMF_SHADER_OP_BIT_AND, BMF_SHADER_OP_BIT_OR, BMF_SHADER_OP_BIT_XOR,
    BMF_SHADER_OP_AND, BMF_SHADER_OP_OR,
    BMF_SHADER_OP_EQ, BMF_SHADER_OP_NE, BMF_SHADER_OP_LT, BMF_SHADER_OP_LE, BMF_SHADER_OP_GT, BMF_SHADER_OP_GE,
    BMF_SHADER_OP_NEG, BMF_SHADER_OP_NOT, BMF_SHADER_OP_BIT_NOT,   // unary
    BMF_SHADER_OP_COUNT,
} bmf_shader_op;

// Source spelling of each op (dumps and messages).
static const char* const BMF_SHADER_OP_TEXT[BMF_SHADER_OP_COUNT] = {
    "", "+", "-", "*", "/", "%", "<<", ">>", "&", "|", "^", "&&", "||", "==", "!=", "<", "<=", ">", ">=", "neg", "!", "~",
};

// The closed intrinsic list (shaders/README.md). Generic T = one scalar or vector type for every
// argument and the result unless stated.
typedef enum bmf_shader_intrinsic {
    BMF_SHADER_INTRINSIC_NONE = 0,
    BMF_SHADER_INTRINSIC_ABS,          // T: float, int
    BMF_SHADER_INTRINSIC_MIN,          // T, T: float, int, uint
    BMF_SHADER_INTRINSIC_MAX,
    BMF_SHADER_INTRINSIC_CLAMP,        // T, T, T
    BMF_SHADER_INTRINSIC_SATURATE,     // float T
    BMF_SHADER_INTRINSIC_LERP,         // float T, T, T: a + (b - a) * t
    BMF_SHADER_INTRINSIC_LENGTH,       // float T -> float
    BMF_SHADER_INTRINSIC_DOT,          // float vector T, T -> float
    BMF_SHADER_INTRINSIC_SQRT,         // float T
    BMF_SHADER_INTRINSIC_SIN,
    BMF_SHADER_INTRINSIC_COS,
    BMF_SHADER_INTRINSIC_FLOOR,
    BMF_SHADER_INTRINSIC_CEIL,
    BMF_SHADER_INTRINSIC_FRACT,        // x - floor(x)
    BMF_SHADER_INTRINSIC_SIGN,         // float T: -1, 0 or 1 as float
    BMF_SHADER_INTRINSIC_STEP,         // float T edge, T x: x >= edge ? 1 : 0
    BMF_SHADER_INTRINSIC_UNPACK_HALF2, // uint -> float2: low 16 bits in .x, high in .y
    BMF_SHADER_INTRINSIC_SAMPLE_LEVEL, // texture2d, sampler, float2 uv, float level -> float4
    BMF_SHADER_INTRINSIC_COUNT,
} bmf_shader_intrinsic;

static const char* const BMF_SHADER_INTRINSIC_NAMES[BMF_SHADER_INTRINSIC_COUNT] = {
    "", "abs", "min", "max", "clamp", "saturate", "lerp", "length", "dot", "sqrt", "sin", "cos", "floor",
    "ceil", "fract", "sign", "step", "unpack_half2", "sample_level",
};

struct bmf_shader_var;
struct bmf_shader_function;

typedef struct bmf_shader_expr {
    u8 kind;                     // bmf_shader_expr_kind
    u8 op;                       // bmf_shader_op (UNARY, BINARY)
    u8 intrinsic;                // bmf_shader_intrinsic (INTRINSIC)
    u8 swizzle_count;            // SWIZZLE: 1..4
    u8 swizzle[4];               // SWIZZLE: component indices, in source order
    bmf_shader_type type;        // set by the checker
    i32 line, column;
    struct bmf_shader_expr* operand;    // UNARY, BINARY left, SELECT condition, MEMBER and SWIZZLE base
    struct bmf_shader_expr* operand2;   // BINARY right, SELECT true branch
    struct bmf_shader_expr* operand3;   // SELECT false branch
    struct bmf_shader_expr** args;      // CALL, INTRINSIC, CONSTRUCT
    i32 arg_count;
    bmf_str name;                // NAME, MEMBER, CALL, INTRINSIC: the identifier as written
    bmf_shader_type construct_type;     // CONSTRUCT: the type written
    i32 member_index;            // MEMBER: index in the struct (checker)
    struct bmf_shader_var* var;          // NAME (checker)
    struct bmf_shader_function* function; // CALL (checker)
    u64 int_value;               // INT, BOOL: as written (parser)
    f32 float_value;             // FLOAT (an INT literal the checker made float becomes a FLOAT)
    // Constant folding (checker): is_constant = built only from literals, consts, operators,
    // constructors and swizzles of those; has_value = an int, uint or bool scalar whose value is
    // `value` (exact, range-checked for its type). A checked INT literal's value is `value`
    // (negative for a folded `-1` of type int).
    u8 is_constant;
    u8 has_value;
    i64 value;
} bmf_shader_expr;

// ---------------------------------------------------------------- declarations
typedef enum bmf_shader_var_kind {
    BMF_SHADER_VAR_CONST = 1,     // global const: init is a constant expression
    BMF_SHADER_VAR_UNIFORM,       // a member of uniform block `slot`, at byte `offset`
    BMF_SHADER_VAR_TEXTURE,       // texture2d(slot)
    BMF_SHADER_VAR_SAMPLER,       // sampler(slot)
    BMF_SHADER_VAR_PARAM,         // function parameter (assignable: back ends copy it when `assigned`)
    BMF_SHADER_VAR_LOCAL,         // local variable: init, or zero when init is 0
    BMF_SHADER_VAR_LOCAL_CONST,   // local const: init (any expression), never assigned
    BMF_SHADER_VAR_COUNTER,       // a `for` counter
} bmf_shader_var_kind;

typedef struct bmf_shader_var {
    u8 kind;                      // bmf_shader_var_kind
    u8 assigned;                  // written somewhere (checker)
    u8 used;                      // read somewhere (checker)
    bmf_shader_type type;
    bmf_str type_name;            // a struct type as written (parser; resolved by the checker)
    i32 type_line, type_column;
    bmf_str name;
    i32 line, column;
    i32 slot;                     // UNIFORM: block slot; TEXTURE, SAMPLER: slot
    i32 offset;                   // UNIFORM: byte offset in the block (checker)
    bmf_shader_expr* init;        // CONST, LOCAL, LOCAL_CONST, COUNTER
    i64 const_value;              // CONST of int or uint type: its value (checker)
    u8 has_const_value;
} bmf_shader_var;

typedef enum bmf_shader_semantic {
    BMF_SHADER_SEMANTIC_NONE = 0,     // a varying (vertex output / fragment input) or a plain member
    BMF_SHADER_SEMANTIC_ATTR,         // attr(N): vertex input from gpu.h vertex location N
    BMF_SHADER_SEMANTIC_POSITION,     // position: clip-space output, pixel position (center) input
    BMF_SHADER_SEMANTIC_VERTEX_INDEX, // vertex_index: uint vertex input
    BMF_SHADER_SEMANTIC_TARGET,       // target(N): fragment output to color target N
} bmf_shader_semantic;

typedef struct bmf_shader_member {
    bmf_str name;
    i32 line, column;
    bmf_shader_type type;
    bmf_str type_name;            // a struct type as written
    i32 type_line, type_column;
    u8 semantic;                  // bmf_shader_semantic
    u8 flat;
    i32 semantic_index;           // ATTR, TARGET: N
    i32 semantic_line, semantic_column;
    i32 location;                 // varyings of the vertex output struct: 0, 1, ... in member order (checker); else -1
} bmf_shader_member;

typedef enum bmf_shader_struct_role {
    BMF_SHADER_ROLE_NONE = 0,
    BMF_SHADER_ROLE_VERTEX_INPUT,
    BMF_SHADER_ROLE_VARYINGS,         // vertex output = fragment input
    BMF_SHADER_ROLE_FRAGMENT_OUTPUT,
} bmf_shader_struct_role;

typedef struct bmf_shader_struct {
    bmf_str name;
    i32 line, column;
    u8 role;                      // bmf_shader_struct_role (checker)
    i32 member_count;
    bmf_shader_member members[BMF_SHADER_MAX_MEMBERS];
} bmf_shader_struct;

typedef struct bmf_shader_uniform_block {
    bmf_str name;
    i32 line, column;
    i32 slot;
    i32 size;                     // bytes, a multiple of 16 (checker)
    u8 used;                      // a member is read (checker)
    i32 member_count;
    bmf_shader_var* members[BMF_SHADER_MAX_MEMBERS];
} bmf_shader_uniform_block;

typedef enum bmf_shader_stmt_kind {
    BMF_SHADER_STMT_BLOCK = 1,    // first: the statements, linked by next
    BMF_SHADER_STMT_VAR,          // var: one declared variable (LOCAL or LOCAL_CONST)
    BMF_SHADER_STMT_ASSIGN,       // target (op)= value; `x++` is `x += 1`
    BMF_SHADER_STMT_IF,           // condition, first (then), second (else, or 0)
    BMF_SHADER_STMT_FOR,          // var (the counter, init = start), condition, step (an ASSIGN), first (body)
    BMF_SHADER_STMT_RETURN,       // value
} bmf_shader_stmt_kind;

typedef struct bmf_shader_stmt {
    u8 kind;                      // bmf_shader_stmt_kind
    u8 op;                        // ASSIGN: NONE for `=`, else the operator of `op=`
    i32 line, column;
    struct bmf_shader_stmt* next;
    struct bmf_shader_stmt* first;
    struct bmf_shader_stmt* second;
    struct bmf_shader_stmt* step;
    bmf_shader_expr* target;
    bmf_shader_expr* value;
    bmf_shader_expr* condition;
    bmf_shader_var* var;
    i32 trip_count;               // FOR: iterations (checker)
    i32 end_line, end_column;     // BLOCK: its closing brace
} bmf_shader_stmt;

typedef enum bmf_shader_stage { BMF_SHADER_STAGE_NONE = 0, BMF_SHADER_STAGE_VERTEX, BMF_SHADER_STAGE_FRAGMENT } bmf_shader_stage;

typedef struct bmf_shader_function {
    bmf_str name;
    i32 line, column;
    u8 stage;                     // bmf_shader_stage
    i32 index;                    // definition order
    bmf_shader_type return_type;
    bmf_str return_type_name;
    i32 return_type_line, return_type_column;
    i32 param_count;
    bmf_shader_var* params[BMF_SHADER_MAX_PARAMS];
    bmf_shader_stmt* body;        // a BLOCK
    u64 calls;                    // bit i: calls functions[i] (checker)
    u32 uniform_mask;             // bit i: reads a member of uniform block i, itself (checker)
    u32 texture_mask;             // bit i: samples texture slot i, itself (checker)
    u32 sampler_mask;             // bit i: uses sampler slot i, itself (checker)
} bmf_shader_function;

typedef enum bmf_shader_decl_kind {
    BMF_SHADER_DECL_STRUCT = 1,
    BMF_SHADER_DECL_CONST,
    BMF_SHADER_DECL_UNIFORM,
    BMF_SHADER_DECL_TEXTURE,
    BMF_SHADER_DECL_SAMPLER,
    BMF_SHADER_DECL_FUNCTION,
} bmf_shader_decl_kind;

// Top-level declarations in source order (every name is declared before its use).
typedef struct bmf_shader_decl {
    u8 kind;                      // bmf_shader_decl_kind
    struct bmf_shader_decl* next;
    bmf_shader_struct* structure;
    bmf_shader_var* var;          // CONST, TEXTURE, SAMPLER
    bmf_shader_uniform_block* uniform;
    bmf_shader_function* function;
} bmf_shader_decl;

typedef struct bmf_shader_module {
    const char* path;
    bmf_shader_decl* first;
    i32 struct_count;
    bmf_shader_struct* structs[BMF_SHADER_MAX_STRUCTS];
    i32 function_count;
    bmf_shader_function* functions[BMF_SHADER_MAX_FUNCTIONS];
    i32 const_count;
    // Resources by slot (0 = slot unused) and the entry points (checker).
    bmf_shader_uniform_block* uniforms[BMF_SHADER_UNIFORM_SLOTS];
    bmf_shader_var* textures[BMF_SHADER_TEXTURE_SLOTS];
    bmf_shader_var* samplers[BMF_SHADER_SAMPLER_SLOTS];
    bmf_shader_function* vertex;
    bmf_shader_function* fragment;
    i32 varying_count;            // locations 0..varying_count-1 of the varyings struct
    // Resources each stage uses, through every function it calls (index 0 vertex, 1 fragment).
    u32 uniform_mask[2];
    u32 texture_mask[2];
    u32 sampler_mask[2];
    i32 end_line, end_column;     // the end of the source (parser)
} bmf_shader_module;

// ---------------------------------------------------------------- diagnostics
typedef struct bmf_shader_diag {
    const char* path;             // as printed in the error line
    bmf_shader_error error;       // first error (OK while none)
    i32 line, column;
    char text[512];               // the whole error line, without a newline
} bmf_shader_diag;

// Records the first error (later calls are ignored): `fmt` uses bmf_fmt rules. O(message).
void bmf_shader_error_at(bmf_shader_diag* diag, bmf_shader_error error, i32 line, i32 column, const char* fmt, ...);

// ---------------------------------------------------------------- front end
// Lexes and parses `source` (length bytes, not NUL-terminated) into a module on `arena`. On a
// syntax error returns 0 with diag filled. `path` is kept (not copied) for messages.
// O(source length).
bmf_shader_module* bmf_shader_parse(const char* path, const u8* source, i32 length, bmf_arena* arena, bmf_shader_diag* diag);

// Resolves and checks a parsed module in place. Returns 1 when the module follows every
// language rule (diag untouched), else 0 with diag filled. O(module size), loops are not unrolled.
b32 bmf_shader_check(bmf_shader_module* module, bmf_arena* arena, bmf_shader_diag* diag);

// bmf_shader_parse then bmf_shader_check. Returns the checked module or 0 (diag filled).
bmf_shader_module* bmf_shader_compile(const char* path, const u8* source, i32 length, bmf_arena* arena, bmf_shader_diag* diag);

// Writes the checked AST as text (format in tools/shader/README.md) into buf (NUL-terminated
// when capacity > 0). Returns the length the whole dump needs: a result >= capacity means it was
// truncated. O(module size).
i32 bmf_shader_dump(const bmf_shader_module* module, char* buf, i32 capacity);

// Back ends (task 3-02): the HLSL (shader_hlsl.c) and the WGSL (shader_wgsl.c) of a checked
// module, as text into buf (NUL-terminated when capacity > 0). Return the length the whole text
// needs: a result >= capacity means it was truncated. Entry points are named vs_main and ps_main;
// the HLSL's second line states the resources it uses (`// bmf_resources uniform_mask=0x...
// texture_mask=0x... sampler_mask=0x...`, both stages together), which build.c cross-checks with
// the bytecode. O(module size).
i32 bmf_shader_hlsl(const bmf_shader_module* module, char* buf, i32 capacity);
i32 bmf_shader_wgsl(const bmf_shader_module* module, char* buf, i32 capacity);

// MSL back end (task 3-05, shader_msl.c): Metal Shading Language 2.3 text of a checked module,
// same contract as bmf_shader_hlsl. Entry points vs_main and ps_main; the second line states the
// resources and the vertex buffer base (`// bmf_resources uniform_mask=0x... texture_mask=0x...
// sampler_mask=0x... vertex_buffer_base=16`). O(module size).
i32 bmf_shader_msl(const bmf_shader_module* module, char* buf, i32 capacity);

// SPIR-V back end (task 3-04, shader_spirv.c): the SPIR-V 1.0 module of one stage
// (BMF_SHADER_STAGE_VERTEX or _FRAGMENT) of a checked module, entry point "main", into words
// (at most capacity of them are written). Returns the module's word count: a result > capacity
// means it was truncated. Scratch memory comes from `arena` and is popped before returning.
// Module shape and mapping in shader_spirv.c and tools/shader/README.md. O(module size).
i32 bmf_shader_spirv(const bmf_shader_module* module, i32 stage, bmf_arena* arena, u32* words, i32 capacity);

// The structural checker (shader_spirv_check.c): 1 when words[0..count) follow every rule it
// checks (the list is at the top of that file), else 0 with the first problem in `error`
// ("word W: OpX: message", NUL-terminated when capacity > 0). Scratch from `arena`, popped.
// O(module size), plus O(blocks^2) per function for dominators.
b32 bmf_shader_spirv_check(const u32* words, i32 count, bmf_arena* arena, char* error, i32 capacity);

// The disassembler (shader_spirv_dis.c): one instruction per line (format at the top of that
// file) into buf (NUL-terminated when capacity > 0). Returns the length the whole text needs.
// Malformed input is printed as far as it can be read, never read past `count`. O(count).
i32 bmf_shader_spirv_dis(const u32* words, i32 count, char* buf, i32 capacity);

// Names of a type for messages and dumps ("float2", "vs_out", "integer literal"). The text lives
// in buf (at least 72 bytes). O(1).
const char* bmf_shader_type_name(const bmf_shader_module* module, bmf_shader_type type, char* buf, i32 capacity);

// The command line (shader_main.c), callable from tests: argv[0] is the program name. Writes the
// diagnostics and one JSON summary line through `write` and returns the exit code (0 ok, 1 an
// error in a source, 2 bad arguments or an unreadable file).
typedef void (*bmf_shader_write_fn)(const char* text, i32 length, void* user);
i32 bmf_shader_cli(i32 argc, const char* const* argv, bmf_arena* arena, bmf_shader_write_fn write, void* user);

#endif // BMF_SHADER_H
