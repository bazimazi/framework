// shader_spirv.c: the SPIR-V back end (task 3-04). Writes one SPIR-V 1.0 module per stage of a
// checked module (out/gen/shaders/spirv/<name>.vert.spv and .frag.spv, then out/gen/shaders_vulkan.h
// for the Vulkan backend, M20). Written from the Khronos SPIR-V specification (unified, the 1.0
// rules) and the GLSL.std.450 extended instruction set specification; no third-party code (R1).
// shader_spirv_check.c (the structural checker run on every emitted module) and
// shader_spirv_dis.c (the disassembler) share the opcode table and enums at the top of this file.
//
// Module shape (both stages):
//   header       magic 0x07230203, version 0x00010000 (1.0: Vulkan 1.0 and 1.1), generator
//                SPV_GENERATOR, the id bound, schema 0
//   OpCapability Shader; OpExtInstImport "GLSL.std.450" (only when a math intrinsic is used);
//   OpMemoryModel Logical GLSL450; OpEntryPoint Vertex|Fragment %main "main" <every Input and
//   Output variable>; OpExecutionMode %main OriginUpperLeft (fragment)
//   OpName / OpMemberName for functions, parameters, variables, structs and resources
//   decorations: Location, BuiltIn, Flat, DescriptorSet 0 + Binding, Block + std140 Offset
//   types, constants and global variables, each type and constant once (interned)
//   the functions the entry function calls (source order, so callees come first), the entry
//   function itself, then `main`, which loads the inputs into the input struct, calls the entry
//   function and stores the members of the result into the outputs.
//
// Mapping (shaders/README.md slot table): uniform(N) = a Block struct with std140 Offsets (the
// checker's offsets) in a Uniform variable at binding N; texture2d(N) = OpTypeImage float 2D
// sampled, UniformConstant, binding 8+N; sampler(N) = OpTypeSampler, binding 16+N; all in
// DescriptorSet 0; sample_level = OpSampledImage + OpImageSampleExplicitLod with Lod. attr(N) =
// Input Location N; vertex_index = BuiltIn VertexIndex; position = BuiltIn Position (vertex
// output) and FragCoord (fragment input, OriginUpperLeft: the pixel center, y down, as
// SV_Position); varying location L = Location L (`flat` = Flat, on both sides); target(N) =
// Output Location N. The shader keeps D3D's clip space (y up): the Vulkan backend flips with a
// negative viewport height (Vulkan 1.1 core).
//
// Code: structured control flow only (if = OpSelectionMerge + OpBranchConditional; for = the
// loop header with OpLoopMerge, a condition block, the body, a continue block with the step).
// Locals that are assigned live in Function variables (declared at the top of the first block;
// a declaration without a value stores zero each time it runs); never-assigned locals and
// parameters are plain SSA values; assigned parameters are copied into a variable. Every
// literal is an OpConstant (floats bit-exact, -literal folded); constructors of literals are
// OpConstantComposite. Vector-scalar arithmetic splats the scalar (float vector * scalar is
// OpVectorTimesScalar). A shift by a non-constant amount masks it with 31, as HLSL and WGSL
// do. `?:` is OpSelect (both sides evaluated, as the language says; a vector select splats the
// condition, SPIR-V 1.0). Comparisons are C's: OpFOrd* except `!=`, which is OpFUnordNotEqual.
// Intrinsics: GLSL.std.450 FAbs/SAbs, FMin/UMin/SMin, FMax/UMax/SMax, FClamp/UClamp/SClamp,
// saturate = FClamp(x, 0, 1), lerp = FMix, Length, OpDot, Sqrt, Sin, Cos, Floor, Ceil, Fract,
// FSign, Step, unpack_half2 = UnpackHalf2x16.

// ---------------------------------------------------------------- SPIR-V words and enums
enum {
    SPV_MAGIC = 0x07230203u,
    SPV_VERSION_1_0 = 0x00010000u,
    // Upper 16 bits: the tool id (0x424D, "BM": not registered with Khronos, see
    // tools/shader/README.md), lower 16: shader.exe's SPIR-V back end version.
    SPV_GENERATOR = 0x424D0001u,
};

typedef enum spv_op {
    SPV_OP_UNDEF = 1, SPV_OP_NAME = 5, SPV_OP_MEMBER_NAME = 6, SPV_OP_EXT_INST_IMPORT = 11, SPV_OP_EXT_INST = 12,
    SPV_OP_MEMORY_MODEL = 14, SPV_OP_ENTRY_POINT = 15, SPV_OP_EXECUTION_MODE = 16, SPV_OP_CAPABILITY = 17,
    SPV_OP_TYPE_VOID = 19, SPV_OP_TYPE_BOOL = 20, SPV_OP_TYPE_INT = 21, SPV_OP_TYPE_FLOAT = 22, SPV_OP_TYPE_VECTOR = 23,
    SPV_OP_TYPE_IMAGE = 25, SPV_OP_TYPE_SAMPLER = 26, SPV_OP_TYPE_SAMPLED_IMAGE = 27, SPV_OP_TYPE_STRUCT = 30,
    SPV_OP_TYPE_POINTER = 32, SPV_OP_TYPE_FUNCTION = 33,
    SPV_OP_CONSTANT_TRUE = 41, SPV_OP_CONSTANT_FALSE = 42, SPV_OP_CONSTANT = 43, SPV_OP_CONSTANT_COMPOSITE = 44,
    SPV_OP_CONSTANT_NULL = 46,
    SPV_OP_FUNCTION = 54, SPV_OP_FUNCTION_PARAMETER = 55, SPV_OP_FUNCTION_END = 56, SPV_OP_FUNCTION_CALL = 57,
    SPV_OP_VARIABLE = 59, SPV_OP_LOAD = 61, SPV_OP_STORE = 62, SPV_OP_ACCESS_CHAIN = 65,
    SPV_OP_DECORATE = 71, SPV_OP_MEMBER_DECORATE = 72,
    SPV_OP_VECTOR_SHUFFLE = 79, SPV_OP_COMPOSITE_CONSTRUCT = 80, SPV_OP_COMPOSITE_EXTRACT = 81,
    SPV_OP_SAMPLED_IMAGE = 86, SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD = 88,
    SPV_OP_CONVERT_F_TO_U = 109, SPV_OP_CONVERT_F_TO_S = 110, SPV_OP_CONVERT_S_TO_F = 111, SPV_OP_CONVERT_U_TO_F = 112,
    SPV_OP_BITCAST = 124,
    SPV_OP_S_NEGATE = 126, SPV_OP_F_NEGATE = 127, SPV_OP_I_ADD = 128, SPV_OP_F_ADD = 129, SPV_OP_I_SUB = 130,
    SPV_OP_F_SUB = 131, SPV_OP_I_MUL = 132, SPV_OP_F_MUL = 133, SPV_OP_U_DIV = 134, SPV_OP_S_DIV = 135,
    SPV_OP_F_DIV = 136, SPV_OP_U_MOD = 137, SPV_OP_S_REM = 138, SPV_OP_S_MOD = 139, SPV_OP_F_REM = 140, SPV_OP_F_MOD = 141,
    SPV_OP_VECTOR_TIMES_SCALAR = 142, SPV_OP_DOT = 148,
    SPV_OP_LOGICAL_EQUAL = 164, SPV_OP_LOGICAL_NOT_EQUAL = 165, SPV_OP_LOGICAL_OR = 166, SPV_OP_LOGICAL_AND = 167,
    SPV_OP_LOGICAL_NOT = 168, SPV_OP_SELECT = 169, SPV_OP_I_EQUAL = 170, SPV_OP_I_NOT_EQUAL = 171,
    SPV_OP_U_GREATER_THAN = 172, SPV_OP_S_GREATER_THAN = 173, SPV_OP_U_GREATER_THAN_EQUAL = 174,
    SPV_OP_S_GREATER_THAN_EQUAL = 175, SPV_OP_U_LESS_THAN = 176, SPV_OP_S_LESS_THAN = 177,
    SPV_OP_U_LESS_THAN_EQUAL = 178, SPV_OP_S_LESS_THAN_EQUAL = 179,
    SPV_OP_F_ORD_EQUAL = 180, SPV_OP_F_UNORD_EQUAL = 181, SPV_OP_F_ORD_NOT_EQUAL = 182, SPV_OP_F_UNORD_NOT_EQUAL = 183,
    SPV_OP_F_ORD_LESS_THAN = 184, SPV_OP_F_UNORD_LESS_THAN = 185, SPV_OP_F_ORD_GREATER_THAN = 186,
    SPV_OP_F_UNORD_GREATER_THAN = 187, SPV_OP_F_ORD_LESS_THAN_EQUAL = 188, SPV_OP_F_UNORD_LESS_THAN_EQUAL = 189,
    SPV_OP_F_ORD_GREATER_THAN_EQUAL = 190, SPV_OP_F_UNORD_GREATER_THAN_EQUAL = 191,
    SPV_OP_SHIFT_RIGHT_LOGICAL = 194, SPV_OP_SHIFT_RIGHT_ARITHMETIC = 195, SPV_OP_SHIFT_LEFT_LOGICAL = 196,
    SPV_OP_BITWISE_OR = 197, SPV_OP_BITWISE_XOR = 198, SPV_OP_BITWISE_AND = 199, SPV_OP_NOT = 200,
    SPV_OP_LOOP_MERGE = 246, SPV_OP_SELECTION_MERGE = 247, SPV_OP_LABEL = 248, SPV_OP_BRANCH = 249,
    SPV_OP_BRANCH_CONDITIONAL = 250, SPV_OP_KILL = 252, SPV_OP_RETURN = 253, SPV_OP_RETURN_VALUE = 254,
    SPV_OP_UNREACHABLE = 255,
} spv_op;

enum {
    SPV_CAPABILITY_SHADER = 1,
    SPV_ADDRESSING_LOGICAL = 0,
    SPV_MEMORY_MODEL_GLSL450 = 1,
    SPV_EXECUTION_MODEL_VERTEX = 0,
    SPV_EXECUTION_MODEL_FRAGMENT = 4,
    SPV_EXECUTION_MODE_ORIGIN_UPPER_LEFT = 7,
    SPV_STORAGE_UNIFORM_CONSTANT = 0, SPV_STORAGE_INPUT = 1, SPV_STORAGE_UNIFORM = 2, SPV_STORAGE_OUTPUT = 3,
    SPV_STORAGE_PRIVATE = 6, SPV_STORAGE_FUNCTION = 7,
    SPV_DECORATION_BLOCK = 2, SPV_DECORATION_BUILTIN = 11, SPV_DECORATION_FLAT = 14, SPV_DECORATION_LOCATION = 30,
    SPV_DECORATION_BINDING = 33, SPV_DECORATION_DESCRIPTOR_SET = 34, SPV_DECORATION_OFFSET = 35,
    SPV_BUILTIN_POSITION = 0, SPV_BUILTIN_FRAG_COORD = 15, SPV_BUILTIN_VERTEX_INDEX = 42, SPV_BUILTIN_INSTANCE_INDEX = 43,
    SPV_DIM_2D = 1,
    SPV_IMAGE_OPERANDS_LOD = 0x2,
};

// GLSL.std.450 instruction numbers (the ones the back end writes).
enum {
    SPV_GLSL_FABS = 4, SPV_GLSL_SABS = 5, SPV_GLSL_FSIGN = 6, SPV_GLSL_FLOOR = 8, SPV_GLSL_CEIL = 9, SPV_GLSL_FRACT = 10,
    SPV_GLSL_SIN = 13, SPV_GLSL_COS = 14, SPV_GLSL_SQRT = 31, SPV_GLSL_FMIN = 37, SPV_GLSL_UMIN = 38, SPV_GLSL_SMIN = 39,
    SPV_GLSL_FMAX = 40, SPV_GLSL_UMAX = 41, SPV_GLSL_SMAX = 42, SPV_GLSL_FCLAMP = 43, SPV_GLSL_UCLAMP = 44,
    SPV_GLSL_SCLAMP = 45, SPV_GLSL_FMIX = 46, SPV_GLSL_STEP = 48, SPV_GLSL_UNPACK_HALF_2X16 = 62, SPV_GLSL_LENGTH = 66,
    SPV_GLSL_COUNT = 82,
};

static const char* const SPV_GLSL_NAMES[SPV_GLSL_COUNT] = {
    [1] = "Round", [2] = "RoundEven", [3] = "Trunc", [4] = "FAbs", [5] = "SAbs", [6] = "FSign", [7] = "SSign",
    [8] = "Floor", [9] = "Ceil", [10] = "Fract", [11] = "Radians", [12] = "Degrees", [13] = "Sin", [14] = "Cos",
    [15] = "Tan", [16] = "Asin", [17] = "Acos", [18] = "Atan", [19] = "Sinh", [20] = "Cosh", [21] = "Tanh",
    [22] = "Asinh", [23] = "Acosh", [24] = "Atanh", [25] = "Atan2", [26] = "Pow", [27] = "Exp", [28] = "Log",
    [29] = "Exp2", [30] = "Log2", [31] = "Sqrt", [32] = "InverseSqrt", [37] = "FMin", [38] = "UMin", [39] = "SMin",
    [40] = "FMax", [41] = "UMax", [42] = "SMax", [43] = "FClamp", [44] = "UClamp", [45] = "SClamp", [46] = "FMix",
    [47] = "IMix", [48] = "Step", [49] = "SmoothStep", [50] = "Fma", [58] = "PackHalf2x16", [62] = "UnpackHalf2x16",
    [66] = "Length", [67] = "Distance", [68] = "Cross", [69] = "Normalize",
};

// Opcode names and operand patterns (the disassembler prints with them, the checker walks every
// operand with them). One character per operand, in order:
//   T result type id     R result id      i id defined above      f id that may be defined below
//   n literal number     s literal string c OpConstant's value (typed by its result type)
//   C capability   a addressing model   m memory model   x execution model   e execution mode (+ numbers)
//   S storage class   d decoration (+ its operands)   D dim   K image format   F function control
//   G selection control   L loop control   I image operands (mask + ids)   X GLSL.std.450 instruction
//   *  the previous kind repeats to the end of the instruction (zero or more times)
//   ?  the previous kind is optional (last in a pattern)
// Opcodes without an entry are not emitted; the checker rejects them, the disassembler prints
// them as OpUnknown(N) with their raw words.
typedef struct spirv_op_info {
    const char* name;
    const char* operands;
} spirv_op_info;

static const spirv_op_info SPIRV_OPS[256] = {
    [SPV_OP_UNDEF] = { "OpUndef", "TR" },
    [SPV_OP_NAME] = { "OpName", "fs" },
    [SPV_OP_MEMBER_NAME] = { "OpMemberName", "fns" },
    [SPV_OP_EXT_INST_IMPORT] = { "OpExtInstImport", "Rs" },
    [SPV_OP_EXT_INST] = { "OpExtInst", "TRiXi*" },
    [SPV_OP_MEMORY_MODEL] = { "OpMemoryModel", "am" },
    [SPV_OP_ENTRY_POINT] = { "OpEntryPoint", "xfsf*" },
    [SPV_OP_EXECUTION_MODE] = { "OpExecutionMode", "fen*" },
    [SPV_OP_CAPABILITY] = { "OpCapability", "C" },
    [SPV_OP_TYPE_VOID] = { "OpTypeVoid", "R" },
    [SPV_OP_TYPE_BOOL] = { "OpTypeBool", "R" },
    [SPV_OP_TYPE_INT] = { "OpTypeInt", "Rnn" },
    [SPV_OP_TYPE_FLOAT] = { "OpTypeFloat", "Rn" },
    [SPV_OP_TYPE_VECTOR] = { "OpTypeVector", "Rin" },
    [SPV_OP_TYPE_IMAGE] = { "OpTypeImage", "RiDnnnnK" },
    [SPV_OP_TYPE_SAMPLER] = { "OpTypeSampler", "R" },
    [SPV_OP_TYPE_SAMPLED_IMAGE] = { "OpTypeSampledImage", "Ri" },
    [SPV_OP_TYPE_STRUCT] = { "OpTypeStruct", "Ri*" },
    [SPV_OP_TYPE_POINTER] = { "OpTypePointer", "RSi" },
    [SPV_OP_TYPE_FUNCTION] = { "OpTypeFunction", "Rii*" },
    [SPV_OP_CONSTANT_TRUE] = { "OpConstantTrue", "TR" },
    [SPV_OP_CONSTANT_FALSE] = { "OpConstantFalse", "TR" },
    [SPV_OP_CONSTANT] = { "OpConstant", "TRc" },
    [SPV_OP_CONSTANT_COMPOSITE] = { "OpConstantComposite", "TRi*" },
    [SPV_OP_CONSTANT_NULL] = { "OpConstantNull", "TR" },
    [SPV_OP_FUNCTION] = { "OpFunction", "TRFi" },
    [SPV_OP_FUNCTION_PARAMETER] = { "OpFunctionParameter", "TR" },
    [SPV_OP_FUNCTION_END] = { "OpFunctionEnd", "" },
    [SPV_OP_FUNCTION_CALL] = { "OpFunctionCall", "TRfi*" },
    [SPV_OP_VARIABLE] = { "OpVariable", "TRSi?" },
    [SPV_OP_LOAD] = { "OpLoad", "TRi" },
    [SPV_OP_STORE] = { "OpStore", "ii" },
    [SPV_OP_ACCESS_CHAIN] = { "OpAccessChain", "TRii*" },
    [SPV_OP_DECORATE] = { "OpDecorate", "fd" },
    [SPV_OP_MEMBER_DECORATE] = { "OpMemberDecorate", "fnd" },
    [SPV_OP_VECTOR_SHUFFLE] = { "OpVectorShuffle", "TRiin*" },
    [SPV_OP_COMPOSITE_CONSTRUCT] = { "OpCompositeConstruct", "TRi*" },
    [SPV_OP_COMPOSITE_EXTRACT] = { "OpCompositeExtract", "TRin*" },
    [SPV_OP_SAMPLED_IMAGE] = { "OpSampledImage", "TRii" },
    [SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD] = { "OpImageSampleExplicitLod", "TRiiI" },
    [SPV_OP_CONVERT_F_TO_U] = { "OpConvertFToU", "TRi" },
    [SPV_OP_CONVERT_F_TO_S] = { "OpConvertFToS", "TRi" },
    [SPV_OP_CONVERT_S_TO_F] = { "OpConvertSToF", "TRi" },
    [SPV_OP_CONVERT_U_TO_F] = { "OpConvertUToF", "TRi" },
    [SPV_OP_BITCAST] = { "OpBitcast", "TRi" },
    [SPV_OP_S_NEGATE] = { "OpSNegate", "TRi" },
    [SPV_OP_F_NEGATE] = { "OpFNegate", "TRi" },
    [SPV_OP_I_ADD] = { "OpIAdd", "TRii" },
    [SPV_OP_F_ADD] = { "OpFAdd", "TRii" },
    [SPV_OP_I_SUB] = { "OpISub", "TRii" },
    [SPV_OP_F_SUB] = { "OpFSub", "TRii" },
    [SPV_OP_I_MUL] = { "OpIMul", "TRii" },
    [SPV_OP_F_MUL] = { "OpFMul", "TRii" },
    [SPV_OP_U_DIV] = { "OpUDiv", "TRii" },
    [SPV_OP_S_DIV] = { "OpSDiv", "TRii" },
    [SPV_OP_F_DIV] = { "OpFDiv", "TRii" },
    [SPV_OP_U_MOD] = { "OpUMod", "TRii" },
    [SPV_OP_S_REM] = { "OpSRem", "TRii" },
    [SPV_OP_S_MOD] = { "OpSMod", "TRii" },
    [SPV_OP_F_REM] = { "OpFRem", "TRii" },
    [SPV_OP_F_MOD] = { "OpFMod", "TRii" },
    [SPV_OP_VECTOR_TIMES_SCALAR] = { "OpVectorTimesScalar", "TRii" },
    [SPV_OP_DOT] = { "OpDot", "TRii" },
    [SPV_OP_LOGICAL_EQUAL] = { "OpLogicalEqual", "TRii" },
    [SPV_OP_LOGICAL_NOT_EQUAL] = { "OpLogicalNotEqual", "TRii" },
    [SPV_OP_LOGICAL_OR] = { "OpLogicalOr", "TRii" },
    [SPV_OP_LOGICAL_AND] = { "OpLogicalAnd", "TRii" },
    [SPV_OP_LOGICAL_NOT] = { "OpLogicalNot", "TRi" },
    [SPV_OP_SELECT] = { "OpSelect", "TRiii" },
    [SPV_OP_I_EQUAL] = { "OpIEqual", "TRii" },
    [SPV_OP_I_NOT_EQUAL] = { "OpINotEqual", "TRii" },
    [SPV_OP_U_GREATER_THAN] = { "OpUGreaterThan", "TRii" },
    [SPV_OP_S_GREATER_THAN] = { "OpSGreaterThan", "TRii" },
    [SPV_OP_U_GREATER_THAN_EQUAL] = { "OpUGreaterThanEqual", "TRii" },
    [SPV_OP_S_GREATER_THAN_EQUAL] = { "OpSGreaterThanEqual", "TRii" },
    [SPV_OP_U_LESS_THAN] = { "OpULessThan", "TRii" },
    [SPV_OP_S_LESS_THAN] = { "OpSLessThan", "TRii" },
    [SPV_OP_U_LESS_THAN_EQUAL] = { "OpULessThanEqual", "TRii" },
    [SPV_OP_S_LESS_THAN_EQUAL] = { "OpSLessThanEqual", "TRii" },
    [SPV_OP_F_ORD_EQUAL] = { "OpFOrdEqual", "TRii" },
    [SPV_OP_F_UNORD_EQUAL] = { "OpFUnordEqual", "TRii" },
    [SPV_OP_F_ORD_NOT_EQUAL] = { "OpFOrdNotEqual", "TRii" },
    [SPV_OP_F_UNORD_NOT_EQUAL] = { "OpFUnordNotEqual", "TRii" },
    [SPV_OP_F_ORD_LESS_THAN] = { "OpFOrdLessThan", "TRii" },
    [SPV_OP_F_UNORD_LESS_THAN] = { "OpFUnordLessThan", "TRii" },
    [SPV_OP_F_ORD_GREATER_THAN] = { "OpFOrdGreaterThan", "TRii" },
    [SPV_OP_F_UNORD_GREATER_THAN] = { "OpFUnordGreaterThan", "TRii" },
    [SPV_OP_F_ORD_LESS_THAN_EQUAL] = { "OpFOrdLessThanEqual", "TRii" },
    [SPV_OP_F_UNORD_LESS_THAN_EQUAL] = { "OpFUnordLessThanEqual", "TRii" },
    [SPV_OP_F_ORD_GREATER_THAN_EQUAL] = { "OpFOrdGreaterThanEqual", "TRii" },
    [SPV_OP_F_UNORD_GREATER_THAN_EQUAL] = { "OpFUnordGreaterThanEqual", "TRii" },
    [SPV_OP_SHIFT_RIGHT_LOGICAL] = { "OpShiftRightLogical", "TRii" },
    [SPV_OP_SHIFT_RIGHT_ARITHMETIC] = { "OpShiftRightArithmetic", "TRii" },
    [SPV_OP_SHIFT_LEFT_LOGICAL] = { "OpShiftLeftLogical", "TRii" },
    [SPV_OP_BITWISE_OR] = { "OpBitwiseOr", "TRii" },
    [SPV_OP_BITWISE_XOR] = { "OpBitwiseXor", "TRii" },
    [SPV_OP_BITWISE_AND] = { "OpBitwiseAnd", "TRii" },
    [SPV_OP_NOT] = { "OpNot", "TRi" },
    [SPV_OP_LOOP_MERGE] = { "OpLoopMerge", "ffL" },
    [SPV_OP_SELECTION_MERGE] = { "OpSelectionMerge", "fG" },
    [SPV_OP_LABEL] = { "OpLabel", "R" },
    [SPV_OP_BRANCH] = { "OpBranch", "f" },
    [SPV_OP_BRANCH_CONDITIONAL] = { "OpBranchConditional", "iffn*" },
    [SPV_OP_KILL] = { "OpKill", "" },
    [SPV_OP_RETURN] = { "OpReturn", "" },
    [SPV_OP_RETURN_VALUE] = { "OpReturnValue", "i" },
    [SPV_OP_UNREACHABLE] = { "OpUnreachable", "" },
};

// ---------------------------------------------------------------- the writer
// Word sections, each growing on the arena (doubling; the old copy stays until the pop).
typedef struct spirv_section {
    u32* words;
    i32 count;
    i32 capacity;
} spirv_section;

// An interned type or constant: the instruction at `offset` in the globals section.
typedef struct spirv_interned {
    u32 hash;
    i32 offset;   // -1: empty slot
    u32 id;
} spirv_interned;

// The id of a variable of the source (parameter, local, counter): a Function variable (load
// it) or an SSA value.
typedef struct spirv_binding {
    const void* key;   // the bmf_shader_var; 0: empty slot
    u32 id;
    u32 is_variable;
} spirv_binding;

typedef struct spirv_writer {
    const bmf_shader_module* m;
    bmf_arena* arena;
    u8 stage;                      // BMF_SHADER_STAGE_VERTEX or _FRAGMENT
    u32 next_id;
    spirv_section names;           // OpName, OpMemberName
    spirv_section annotations;     // OpDecorate, OpMemberDecorate
    spirv_section globals;         // types, constants, global variables, in definition order
    spirv_section code;            // the functions
    spirv_interned* interned;
    i32 interned_capacity, interned_count;
    spirv_binding* bindings;
    i32 binding_capacity, binding_count;
    u32 glsl;                      // the GLSL.std.450 import, 0 until a math intrinsic needs it
    u32 main_id;
    u32 interface[2 * BMF_SHADER_MAX_MEMBERS];
    i32 interface_count;
    u32 inputs[BMF_SHADER_MAX_MEMBERS];      // Input variable per member of the entry function's input struct
    u32 outputs[BMF_SHADER_MAX_MEMBERS];     // Output variable per member of its result struct
    u32 struct_types[BMF_SHADER_MAX_STRUCTS];
    u32 function_ids[BMF_SHADER_MAX_FUNCTIONS];
    u32 uniform_vars[BMF_SHADER_UNIFORM_SLOTS];
    u32 texture_vars[BMF_SHADER_TEXTURE_SLOTS];
    u32 sampler_vars[BMF_SHADER_SAMPLER_SLOTS];
    b32 block_open;                // the current block has no terminator yet
} spirv_writer;

static u32* spirv_reserve(spirv_writer* w, spirv_section* s, i32 n) {
    if (s->count + n > s->capacity) {
        i32 capacity = s->capacity ? s->capacity * 2 : 512;
        while (capacity < s->count + n) capacity *= 2;
        u32* words = (u32*)bmf_arena_push_aligned(w->arena, (i64)capacity * 4, 16);
        if (s->count) bmf_memcpy(words, s->words, (i64)s->count * 4);
        s->words = words;
        s->capacity = capacity;
    }
    u32* p = s->words + s->count;
    s->count += n;
    return p;
}

// One instruction: opcode and operands (result type and id included, in order).
static void spirv_inst(spirv_writer* w, spirv_section* s, u32 op, const u32* operands, i32 n) {
    u32* p = spirv_reserve(w, s, n + 1);
    p[0] = ((u32)(n + 1) << 16) | op;
    for (i32 i = 0; i < n; i++) p[1 + i] = operands[i];
}

static u32 spirv_new_id(spirv_writer* w) { return w->next_id++; }

// A literal string as words: UTF-8 bytes, a NUL, zero padding to a whole word. Returns the count.
static i32 spirv_string_words(bmf_str text, u32* out, i32 capacity) {
    i32 n = text.len < capacity * 4 - 1 ? text.len : capacity * 4 - 1;
    i32 words = n / 4 + 1;
    for (i32 i = 0; i < words; i++) out[i] = 0;
    for (i32 i = 0; i < n; i++) out[i / 4] |= (u32)text.ptr[i] << (8 * (i % 4));
    return words;
}

// Interns the instruction `op operands[0..n)` in the globals section: the same opcode and operands
// (the result id at operands[result_at] aside) give the same id. Types, pointers, function types
// and constants go through here, so each is emitted once.
static u32 spirv_intern(spirv_writer* w, u32 op, u32* operands, i32 n, i32 result_at) {
    u32 hash = 2166136261u ^ op;
    hash *= 16777619u;
    for (i32 i = 0; i < n; i++) {
        if (i == result_at) continue;
        hash ^= operands[i];
        hash *= 16777619u;
    }
    if (w->interned_count * 2 >= w->interned_capacity) {
        i32 capacity = w->interned_capacity ? w->interned_capacity * 2 : 256;
        spirv_interned* table = (spirv_interned*)bmf_arena_push_aligned(w->arena, (i64)capacity * (i64)sizeof(spirv_interned), 8);
        for (i32 i = 0; i < capacity; i++) table[i].offset = -1;
        for (i32 i = 0; i < w->interned_capacity; i++) {
            spirv_interned x = w->interned[i];
            if (x.offset < 0) continue;
            u32 slot = x.hash & (u32)(capacity - 1);
            while (table[slot].offset >= 0) slot = (slot + 1) & (u32)(capacity - 1);
            table[slot] = x;
        }
        w->interned = table;
        w->interned_capacity = capacity;
    }
    u32 mask = (u32)(w->interned_capacity - 1);
    u32 slot = hash & mask;
    u32 head = ((u32)(n + 1) << 16) | op;
    while (w->interned[slot].offset >= 0) {
        const spirv_interned* x = &w->interned[slot];
        const u32* old = w->globals.words + x->offset;
        if (x->hash == hash && old[0] == head) {
            b32 same = 1;
            for (i32 i = 0; i < n && same; i++) if (i != result_at && old[1 + i] != operands[i]) same = 0;
            if (same) return x->id;
        }
        slot = (slot + 1) & mask;
    }
    u32 id = spirv_new_id(w);
    operands[result_at] = id;
    w->interned[slot].hash = hash;
    w->interned[slot].offset = w->globals.count;
    w->interned[slot].id = id;
    w->interned_count++;
    spirv_inst(w, &w->globals, op, operands, n);
    return id;
}

// ---------------------------------------------------------------- names and decorations
static void spirv_name(spirv_writer* w, u32 id, bmf_str name) {
    u32 words[40];
    words[0] = id;
    i32 n = spirv_string_words(name, words + 1, 39);
    spirv_inst(w, &w->names, SPV_OP_NAME, words, 1 + n);
}

static void spirv_member_name(spirv_writer* w, u32 type, i32 member, bmf_str name) {
    u32 words[40];
    words[0] = type;
    words[1] = (u32)member;
    i32 n = spirv_string_words(name, words + 2, 38);
    spirv_inst(w, &w->names, SPV_OP_MEMBER_NAME, words, 2 + n);
}

// OpDecorate id decoration [literal] (literal_count 0 or 1).
static void spirv_decorate(spirv_writer* w, u32 id, u32 decoration, i32 literal_count, u32 literal) {
    u32 words[3] = { id, decoration, literal };
    spirv_inst(w, &w->annotations, SPV_OP_DECORATE, words, 2 + literal_count);
}

static void spirv_member_decorate(spirv_writer* w, u32 type, i32 member, u32 decoration, u32 literal) {
    u32 words[4] = { type, (u32)member, decoration, literal };
    spirv_inst(w, &w->annotations, SPV_OP_MEMBER_DECORATE, words, 4);
}

// ---------------------------------------------------------------- types
static u32 spirv_type_void(spirv_writer* w) {
    u32 o[1] = { 0 };
    return spirv_intern(w, SPV_OP_TYPE_VOID, o, 1, 0);
}

static u32 spirv_scalar_type(spirv_writer* w, u8 base) {
    u32 o[3] = { 0, 32, 0 };
    switch (base) {
    case BMF_SHADER_BASE_BOOL: return spirv_intern(w, SPV_OP_TYPE_BOOL, o, 1, 0);
    case BMF_SHADER_BASE_INT: o[2] = 1; return spirv_intern(w, SPV_OP_TYPE_INT, o, 3, 0);
    case BMF_SHADER_BASE_UINT: o[2] = 0; return spirv_intern(w, SPV_OP_TYPE_INT, o, 3, 0);
    default: return spirv_intern(w, SPV_OP_TYPE_FLOAT, o, 2, 0);
    }
}

static u32 spirv_vector_type(spirv_writer* w, u8 base, i32 width) {
    u32 scalar = spirv_scalar_type(w, base);
    if (width == 1) return scalar;
    u32 o[3] = { 0, scalar, (u32)width };
    return spirv_intern(w, SPV_OP_TYPE_VECTOR, o, 3, 0);
}

static u32 spirv_type(spirv_writer* w, bmf_shader_type t);

// A struct of the source: one OpTypeStruct per struct (not interned: two structs with the same
// members stay two types, each with its names).
static u32 spirv_struct_type(spirv_writer* w, i32 index) {
    if (w->struct_types[index]) return w->struct_types[index];
    const bmf_shader_struct* st = w->m->structs[index];
    u32 words[1 + BMF_SHADER_MAX_MEMBERS];
    for (i32 i = 0; i < st->member_count; i++) words[1 + i] = spirv_type(w, st->members[i].type);
    u32 id = spirv_new_id(w);
    words[0] = id;
    spirv_inst(w, &w->globals, SPV_OP_TYPE_STRUCT, words, 1 + st->member_count);
    spirv_name(w, id, st->name);
    for (i32 i = 0; i < st->member_count; i++) spirv_member_name(w, id, i, st->members[i].name);
    w->struct_types[index] = id;
    return id;
}

static u32 spirv_type(spirv_writer* w, bmf_shader_type t) {
    if (t.base == BMF_SHADER_BASE_STRUCT) return spirv_struct_type(w, t.struct_index);
    return spirv_vector_type(w, t.base, t.width);
}

static u32 spirv_pointer_type(spirv_writer* w, u32 storage, u32 pointee) {
    u32 o[3] = { 0, storage, pointee };
    return spirv_intern(w, SPV_OP_TYPE_POINTER, o, 3, 0);
}

static u32 spirv_function_type(spirv_writer* w, u32 return_type, const u32* params, i32 count) {
    u32 o[2 + BMF_SHADER_MAX_PARAMS];
    o[0] = 0;
    o[1] = return_type;
    for (i32 i = 0; i < count; i++) o[2 + i] = params[i];
    return spirv_intern(w, SPV_OP_TYPE_FUNCTION, o, 2 + count, 0);
}

// ---------------------------------------------------------------- constants
static u32 spirv_constant_bits(spirv_writer* w, u32 type, u32 bits) {
    u32 o[3] = { type, 0, bits };
    return spirv_intern(w, SPV_OP_CONSTANT, o, 3, 1);
}

static u32 spirv_int_constant(spirv_writer* w, i32 value) { return spirv_constant_bits(w, spirv_scalar_type(w, BMF_SHADER_BASE_INT), (u32)value); }

static u32 spirv_float_constant(spirv_writer* w, f32 value) {
    u32 bits;
    bmf_memcpy(&bits, &value, 4);
    return spirv_constant_bits(w, spirv_scalar_type(w, BMF_SHADER_BASE_FLOAT), bits);
}

static u32 spirv_bool_constant(spirv_writer* w, b32 value) {
    u32 o[2] = { spirv_scalar_type(w, BMF_SHADER_BASE_BOOL), 0 };
    return spirv_intern(w, value ? SPV_OP_CONSTANT_TRUE : SPV_OP_CONSTANT_FALSE, o, 2, 1);
}

// A bool, int or uint scalar constant from a folded value.
static u32 spirv_scalar_constant(spirv_writer* w, u8 base, i64 value) {
    if (base == BMF_SHADER_BASE_BOOL) return spirv_bool_constant(w, value != 0);
    return spirv_constant_bits(w, spirv_scalar_type(w, base), (u32)(u64)value);
}

static u32 spirv_composite_constant(spirv_writer* w, u32 type, const u32* parts, i32 count) {
    u32 o[2 + BMF_SHADER_MAX_ARGS];
    o[0] = type;
    o[1] = 0;
    for (i32 i = 0; i < count; i++) o[2 + i] = parts[i];
    return spirv_intern(w, SPV_OP_CONSTANT_COMPOSITE, o, 2 + count, 1);
}

static u32 spirv_null_constant(spirv_writer* w, u32 type) {
    u32 o[2] = { type, 0 };
    return spirv_intern(w, SPV_OP_CONSTANT_NULL, o, 2, 1);
}

// The scalar constant `scalar` (of `base`) as a vector of `width` (itself when width 1).
static u32 spirv_splat_constant(spirv_writer* w, u8 base, i32 width, u32 scalar) {
    if (width == 1) return scalar;
    u32 parts[4] = { scalar, scalar, scalar, scalar };
    return spirv_composite_constant(w, spirv_vector_type(w, base, width), parts, width);
}

// When `e` is a literal (or a folded scalar, or `-` of a float literal), its constant in *id.
static b32 spirv_literal(spirv_writer* w, const bmf_shader_expr* e, u32* id) {
    u8 base = e->type.base;
    if (e->has_value && e->type.width == 1 && (base == BMF_SHADER_BASE_BOOL || base == BMF_SHADER_BASE_INT || base == BMF_SHADER_BASE_UINT)) {
        *id = spirv_scalar_constant(w, base, e->value);
        return 1;
    }
    if (e->kind == BMF_SHADER_EXPR_FLOAT) { *id = spirv_float_constant(w, e->float_value); return 1; }
    if (e->kind == BMF_SHADER_EXPR_BOOL) { *id = spirv_bool_constant(w, e->int_value != 0); return 1; }
    if (e->kind == BMF_SHADER_EXPR_UNARY && e->op == BMF_SHADER_OP_NEG && e->operand->kind == BMF_SHADER_EXPR_FLOAT) {
        *id = spirv_float_constant(w, -e->operand->float_value);   // negation is exact
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------- bindings of source variables
static spirv_binding* spirv_find(spirv_writer* w, const void* key) {
    if (!w->binding_capacity) return 0;
    u32 mask = (u32)(w->binding_capacity - 1);
    u32 slot = (u32)(((u64)(__UINTPTR_TYPE__)key >> 4) * 0x9E3779B1u) & mask;
    while (w->bindings[slot].key) {
        if (w->bindings[slot].key == key) return &w->bindings[slot];
        slot = (slot + 1) & mask;
    }
    return 0;
}

static void spirv_bind(spirv_writer* w, const void* key, u32 id, b32 is_variable) {
    spirv_binding* old = spirv_find(w, key);
    if (old) {
        old->id = id;
        old->is_variable = (u32)is_variable;
        return;
    }
    if (w->binding_count * 2 >= w->binding_capacity) {
        i32 capacity = w->binding_capacity ? w->binding_capacity * 2 : 256;
        spirv_binding* table = (spirv_binding*)bmf_arena_push_zero(w->arena, (i64)capacity * (i64)sizeof(spirv_binding), 8);
        for (i32 i = 0; i < w->binding_capacity; i++) {
            spirv_binding x = w->bindings[i];
            if (!x.key) continue;
            u32 slot = (u32)(((u64)(__UINTPTR_TYPE__)x.key >> 4) * 0x9E3779B1u) & (u32)(capacity - 1);
            while (table[slot].key) slot = (slot + 1) & (u32)(capacity - 1);
            table[slot] = x;
        }
        w->bindings = table;
        w->binding_capacity = capacity;
    }
    u32 mask = (u32)(w->binding_capacity - 1);
    u32 slot = (u32)(((u64)(__UINTPTR_TYPE__)key >> 4) * 0x9E3779B1u) & mask;
    while (w->bindings[slot].key) slot = (slot + 1) & mask;
    w->bindings[slot].key = key;
    w->bindings[slot].id = id;
    w->bindings[slot].is_variable = (u32)is_variable;
    w->binding_count++;
}

// ---------------------------------------------------------------- code
// Starts a block with `label` (the current one is terminated).
static void spirv_label(spirv_writer* w, u32 label) {
    u32 o[1] = { label };
    spirv_inst(w, &w->code, SPV_OP_LABEL, o, 1);
    w->block_open = 1;
}

// Code after a terminator (only after a return the checker already rejects code after; kept
// valid anyway): a new block no branch reaches.
static void spirv_ensure_block(spirv_writer* w) {
    if (!w->block_open) spirv_label(w, spirv_new_id(w));
}

// An instruction with a result: op type id operands... Returns the id.
static u32 spirv_value(spirv_writer* w, u32 op, u32 type, i32 count, ...) {
    spirv_ensure_block(w);
    u32 o[3 + BMF_SHADER_MAX_ARGS + 4];
    u32 id = spirv_new_id(w);
    o[0] = type;
    o[1] = id;
    __builtin_va_list args;
    __builtin_va_start(args, count);
    for (i32 i = 0; i < count; i++) o[2 + i] = __builtin_va_arg(args, u32);
    __builtin_va_end(args);
    spirv_inst(w, &w->code, op, o, 2 + count);
    return id;
}

// The same with the operands in an array.
static u32 spirv_value_array(spirv_writer* w, u32 op, u32 type, const u32* operands, i32 count) {
    spirv_ensure_block(w);
    u32 o[2 + 2 * BMF_SHADER_MAX_MEMBERS + 4];
    u32 id = spirv_new_id(w);
    o[0] = type;
    o[1] = id;
    for (i32 i = 0; i < count; i++) o[2 + i] = operands[i];
    spirv_inst(w, &w->code, op, o, 2 + count);
    return id;
}

// An instruction without a result.
static void spirv_code(spirv_writer* w, u32 op, i32 count, ...) {
    spirv_ensure_block(w);
    u32 o[8];
    __builtin_va_list args;
    __builtin_va_start(args, count);
    for (i32 i = 0; i < count; i++) o[i] = __builtin_va_arg(args, u32);
    __builtin_va_end(args);
    spirv_inst(w, &w->code, op, o, count);
}

// A terminator (OpBranch, OpReturnValue, ...): ends the current block.
static void spirv_terminate(spirv_writer* w, u32 op, i32 count, u32 a) {
    spirv_ensure_block(w);
    u32 o[1] = { a };
    spirv_inst(w, &w->code, op, o, count);
    w->block_open = 0;
}

static u32 spirv_glsl(spirv_writer* w) {
    if (!w->glsl) w->glsl = spirv_new_id(w);
    return w->glsl;
}

// GLSL.std.450 instruction `which` on 1..3 operands.
static u32 spirv_ext(spirv_writer* w, u32 type, u32 which, i32 count, const u32* operands) {
    u32 o[5] = { spirv_glsl(w), which, 0, 0, 0 };
    for (i32 i = 0; i < count; i++) o[2 + i] = operands[i];
    return spirv_value_array(w, SPV_OP_EXT_INST, type, o, 2 + count);
}

// `value` (of base and width 1) as a vector of `width`: a constant composite when `e` is a
// literal, else OpCompositeConstruct.
static u32 spirv_splat(spirv_writer* w, const bmf_shader_expr* e, u32 value, u8 base, i32 width) {
    if (width == 1) return value;
    u32 constant;
    if (e && spirv_literal(w, e, &constant)) return spirv_splat_constant(w, base, width, constant);
    u32 parts[4] = { value, value, value, value };
    return spirv_value_array(w, SPV_OP_COMPOSITE_CONSTRUCT, spirv_vector_type(w, base, width), parts, width);
}

static u32 spirv_expr(spirv_writer* w, const bmf_shader_expr* e);

// a op b with the operand expressions ea, eb (for literal splats and constant shift amounts)
// and the result type. Also the operation of `x op= v`.
static u32 spirv_binary(spirv_writer* w, u8 op, const bmf_shader_expr* ea, u32 a, const bmf_shader_expr* eb, u32 b, bmf_shader_type result) {
    bmf_shader_type ta = ea->type, tb = eb->type;
    u8 base = ta.base;
    if (op >= BMF_SHADER_OP_EQ && op <= BMF_SHADER_OP_GE) {   // scalars of one type
        static const u32 floats[6] = { SPV_OP_F_ORD_EQUAL, SPV_OP_F_UNORD_NOT_EQUAL, SPV_OP_F_ORD_LESS_THAN, SPV_OP_F_ORD_LESS_THAN_EQUAL,
                                       SPV_OP_F_ORD_GREATER_THAN, SPV_OP_F_ORD_GREATER_THAN_EQUAL };
        static const u32 ints[6] = { SPV_OP_I_EQUAL, SPV_OP_I_NOT_EQUAL, SPV_OP_S_LESS_THAN, SPV_OP_S_LESS_THAN_EQUAL, SPV_OP_S_GREATER_THAN,
                                     SPV_OP_S_GREATER_THAN_EQUAL };
        static const u32 uints[6] = { SPV_OP_I_EQUAL, SPV_OP_I_NOT_EQUAL, SPV_OP_U_LESS_THAN, SPV_OP_U_LESS_THAN_EQUAL, SPV_OP_U_GREATER_THAN,
                                      SPV_OP_U_GREATER_THAN_EQUAL };
        static const u32 bools[2] = { SPV_OP_LOGICAL_EQUAL, SPV_OP_LOGICAL_NOT_EQUAL };
        i32 k = op - BMF_SHADER_OP_EQ;
        u32 code = base == BMF_SHADER_BASE_FLOAT ? floats[k] : base == BMF_SHADER_BASE_INT ? ints[k] : base == BMF_SHADER_BASE_UINT ? uints[k]
                 : bools[k & 1];
        return spirv_value(w, code, spirv_scalar_type(w, BMF_SHADER_BASE_BOOL), 2, a, b);
    }
    if (op == BMF_SHADER_OP_AND || op == BMF_SHADER_OP_OR)
        return spirv_value(w, op == BMF_SHADER_OP_AND ? SPV_OP_LOGICAL_AND : SPV_OP_LOGICAL_OR, spirv_scalar_type(w, BMF_SHADER_BASE_BOOL), 2, a, b);
    u32 type = spirv_type(w, result);
    b32 is_float = base == BMF_SHADER_BASE_FLOAT;
    if (op == BMF_SHADER_OP_MUL && is_float && ta.width != tb.width) {   // vector * scalar, scalar * vector
        if (ta.width == 1) return spirv_value(w, SPV_OP_VECTOR_TIMES_SCALAR, type, 2, b, a);
        return spirv_value(w, SPV_OP_VECTOR_TIMES_SCALAR, type, 2, a, b);
    }
    if (op == BMF_SHADER_OP_SHL || op == BMF_SHADER_OP_SHR) {
        // SPIR-V leaves shifts by 32 or more undefined; HLSL and WGSL use the amount's low 5 bits.
        if (!eb->has_value) {
            u32 mask = spirv_splat_constant(w, tb.base, tb.width, spirv_scalar_constant(w, tb.base, 31));
            b = spirv_value(w, SPV_OP_BITWISE_AND, spirv_type(w, tb), 2, b, mask);
        }
        u32 code = op == BMF_SHADER_OP_SHL ? SPV_OP_SHIFT_LEFT_LOGICAL : base == BMF_SHADER_BASE_INT ? SPV_OP_SHIFT_RIGHT_ARITHMETIC : SPV_OP_SHIFT_RIGHT_LOGICAL;
        return spirv_value(w, code, type, 2, a, b);
    }
    // The scalar side of a vector-scalar operation is splatted.
    if (ta.width < result.width) a = spirv_splat(w, ea, a, base, result.width);
    if (tb.width < result.width) b = spirv_splat(w, eb, b, base, result.width);
    u32 code = 0;
    switch (op) {
    case BMF_SHADER_OP_ADD: code = is_float ? SPV_OP_F_ADD : SPV_OP_I_ADD; break;
    case BMF_SHADER_OP_SUB: code = is_float ? SPV_OP_F_SUB : SPV_OP_I_SUB; break;
    case BMF_SHADER_OP_MUL: code = is_float ? SPV_OP_F_MUL : SPV_OP_I_MUL; break;
    case BMF_SHADER_OP_DIV: code = is_float ? SPV_OP_F_DIV : base == BMF_SHADER_BASE_INT ? SPV_OP_S_DIV : SPV_OP_U_DIV; break;
    case BMF_SHADER_OP_MOD: code = base == BMF_SHADER_BASE_INT ? SPV_OP_S_REM : SPV_OP_U_MOD; break;   // C's truncated remainder
    case BMF_SHADER_OP_BIT_AND: code = SPV_OP_BITWISE_AND; break;
    case BMF_SHADER_OP_BIT_OR: code = SPV_OP_BITWISE_OR; break;
    case BMF_SHADER_OP_BIT_XOR: code = SPV_OP_BITWISE_XOR; break;
    default: return spirv_value(w, SPV_OP_UNDEF, type, 0);   // unmapped: the checker rejects OpUndef
    }
    return spirv_value(w, code, type, 2, a, b);
}

static u32 spirv_intrinsic(spirv_writer* w, const bmf_shader_expr* e) {
    u32 type = spirv_type(w, e->type);
    if (e->intrinsic == BMF_SHADER_INTRINSIC_SAMPLE_LEVEL) {
        const bmf_shader_var* texture = e->args[0]->var;
        const bmf_shader_var* sampler = e->args[1]->var;
        u32 float_type = spirv_scalar_type(w, BMF_SHADER_BASE_FLOAT);
        u32 o_image[8] = { 0, float_type, SPV_DIM_2D, 0, 0, 0, 1, 0 };
        u32 image_type = spirv_intern(w, SPV_OP_TYPE_IMAGE, o_image, 8, 0);
        u32 o_sampled[2] = { 0, image_type };
        u32 sampled_type = spirv_intern(w, SPV_OP_TYPE_SAMPLED_IMAGE, o_sampled, 2, 0);
        u32 o_sampler[1] = { 0 };
        u32 sampler_type = spirv_intern(w, SPV_OP_TYPE_SAMPLER, o_sampler, 1, 0);
        u32 uv = spirv_expr(w, e->args[2]);
        u32 level = spirv_expr(w, e->args[3]);
        u32 image = spirv_value(w, SPV_OP_LOAD, image_type, 1, w->texture_vars[texture->slot]);
        u32 sampler_value = spirv_value(w, SPV_OP_LOAD, sampler_type, 1, w->sampler_vars[sampler->slot]);
        u32 combined = spirv_value(w, SPV_OP_SAMPLED_IMAGE, sampled_type, 2, image, sampler_value);
        return spirv_value(w, SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD, type, 4, combined, uv, (u32)SPV_IMAGE_OPERANDS_LOD, level);
    }
    u32 args[3] = { 0, 0, 0 };
    for (i32 i = 0; i < e->arg_count && i < 3; i++) args[i] = spirv_expr(w, e->args[i]);
    u8 base = e->args[0]->type.base;
    b32 is_float = base == BMF_SHADER_BASE_FLOAT, is_int = base == BMF_SHADER_BASE_INT;
    switch (e->intrinsic) {
    case BMF_SHADER_INTRINSIC_ABS: return spirv_ext(w, type, is_float ? SPV_GLSL_FABS : SPV_GLSL_SABS, 1, args);
    case BMF_SHADER_INTRINSIC_MIN: return spirv_ext(w, type, is_float ? SPV_GLSL_FMIN : is_int ? SPV_GLSL_SMIN : SPV_GLSL_UMIN, 2, args);
    case BMF_SHADER_INTRINSIC_MAX: return spirv_ext(w, type, is_float ? SPV_GLSL_FMAX : is_int ? SPV_GLSL_SMAX : SPV_GLSL_UMAX, 2, args);
    case BMF_SHADER_INTRINSIC_CLAMP: return spirv_ext(w, type, is_float ? SPV_GLSL_FCLAMP : is_int ? SPV_GLSL_SCLAMP : SPV_GLSL_UCLAMP, 3, args);
    case BMF_SHADER_INTRINSIC_SATURATE: {
        i32 width = e->type.width;
        args[1] = spirv_splat_constant(w, BMF_SHADER_BASE_FLOAT, width, spirv_float_constant(w, 0.0f));
        args[2] = spirv_splat_constant(w, BMF_SHADER_BASE_FLOAT, width, spirv_float_constant(w, 1.0f));
        return spirv_ext(w, type, SPV_GLSL_FCLAMP, 3, args);
    }
    case BMF_SHADER_INTRINSIC_LERP: return spirv_ext(w, type, SPV_GLSL_FMIX, 3, args);
    case BMF_SHADER_INTRINSIC_LENGTH: return spirv_ext(w, type, SPV_GLSL_LENGTH, 1, args);
    case BMF_SHADER_INTRINSIC_DOT: return spirv_value(w, SPV_OP_DOT, type, 2, args[0], args[1]);
    case BMF_SHADER_INTRINSIC_SQRT: return spirv_ext(w, type, SPV_GLSL_SQRT, 1, args);
    case BMF_SHADER_INTRINSIC_SIN: return spirv_ext(w, type, SPV_GLSL_SIN, 1, args);
    case BMF_SHADER_INTRINSIC_COS: return spirv_ext(w, type, SPV_GLSL_COS, 1, args);
    case BMF_SHADER_INTRINSIC_FLOOR: return spirv_ext(w, type, SPV_GLSL_FLOOR, 1, args);
    case BMF_SHADER_INTRINSIC_CEIL: return spirv_ext(w, type, SPV_GLSL_CEIL, 1, args);
    case BMF_SHADER_INTRINSIC_FRACT: return spirv_ext(w, type, SPV_GLSL_FRACT, 1, args);
    case BMF_SHADER_INTRINSIC_SIGN: return spirv_ext(w, type, SPV_GLSL_FSIGN, 1, args);
    case BMF_SHADER_INTRINSIC_STEP: return spirv_ext(w, type, SPV_GLSL_STEP, 2, args);
    case BMF_SHADER_INTRINSIC_UNPACK_HALF2: return spirv_ext(w, type, SPV_GLSL_UNPACK_HALF_2X16, 1, args);
    default: return spirv_value(w, SPV_OP_UNDEF, type, 0);   // unmapped: the checker rejects OpUndef
    }
}

// type(args): a conversion, a splat, or the components in order.
static u32 spirv_construct(spirv_writer* w, const bmf_shader_expr* e) {
    bmf_shader_type t = e->type;
    u32 type = spirv_type(w, t);
    const bmf_shader_expr* a = e->args[0];
    if (e->arg_count == 1) {
        if (a->type.base != t.base) {   // a conversion (same width)
            u32 x = spirv_expr(w, a);
            u8 from = a->type.base;
            u32 code = t.base == BMF_SHADER_BASE_FLOAT ? (from == BMF_SHADER_BASE_INT ? SPV_OP_CONVERT_S_TO_F : SPV_OP_CONVERT_U_TO_F)
                     : from == BMF_SHADER_BASE_FLOAT ? (t.base == BMF_SHADER_BASE_INT ? SPV_OP_CONVERT_F_TO_S : SPV_OP_CONVERT_F_TO_U)
                     : SPV_OP_BITCAST;   // int <-> uint
            return spirv_value(w, code, type, 1, x);
        }
        if (t.width == 1 || a->type.width == t.width) return spirv_expr(w, a);   // the same type
        u32 x = spirv_expr(w, a);
        return spirv_splat(w, a, x, t.base, t.width);
    }
    u32 parts[BMF_SHADER_MAX_ARGS];
    b32 constant = 1;
    for (i32 i = 0; i < e->arg_count && constant; i++) constant = e->args[i]->type.width == 1 && spirv_literal(w, e->args[i], &parts[i]);
    if (constant) return spirv_composite_constant(w, type, parts, e->arg_count);
    for (i32 i = 0; i < e->arg_count; i++) parts[i] = spirv_expr(w, e->args[i]);
    return spirv_value_array(w, SPV_OP_COMPOSITE_CONSTRUCT, type, parts, e->arg_count);
}

static i32 spirv_uniform_member_index(const bmf_shader_module* m, const bmf_shader_var* v) {
    const bmf_shader_uniform_block* b = m->uniforms[v->slot];
    for (i32 i = 0; b && i < b->member_count; i++) if (b->members[i] == v) return i;
    return 0;
}

static u32 spirv_expr(spirv_writer* w, const bmf_shader_expr* e) {
    u32 constant;
    if (spirv_literal(w, e, &constant)) return constant;
    u32 type = spirv_type(w, e->type);
    switch (e->kind) {
    case BMF_SHADER_EXPR_NAME: {
        const bmf_shader_var* v = e->var;
        if (!v) break;
        if (v->kind == BMF_SHADER_VAR_CONST) return spirv_expr(w, v->init);   // evaluated where it is read
        if (v->kind == BMF_SHADER_VAR_UNIFORM) {
            // One id-creating call per statement: argument order differs by ABI (right to left on
            // win64, left to right on Linux), and the ids must be the same on every host.
            u32 index = spirv_int_constant(w, spirv_uniform_member_index(w->m, v));
            u32 pointer_type = spirv_pointer_type(w, SPV_STORAGE_UNIFORM, type);
            u32 pointer = spirv_value(w, SPV_OP_ACCESS_CHAIN, pointer_type, 2, w->uniform_vars[v->slot], index);
            return spirv_value(w, SPV_OP_LOAD, type, 1, pointer);
        }
        const spirv_binding* b = spirv_find(w, v);
        if (!b) break;
        return b->is_variable ? spirv_value(w, SPV_OP_LOAD, type, 1, b->id) : b->id;
    }
    case BMF_SHADER_EXPR_MEMBER: {
        u32 base = spirv_expr(w, e->operand);
        return spirv_value(w, SPV_OP_COMPOSITE_EXTRACT, type, 2, base, (u32)e->member_index);
    }
    case BMF_SHADER_EXPR_SWIZZLE: {
        u32 base = spirv_expr(w, e->operand);
        if (e->swizzle_count == 1) return spirv_value(w, SPV_OP_COMPOSITE_EXTRACT, type, 2, base, (u32)e->swizzle[0]);
        u32 o[6] = { base, base, e->swizzle[0], e->swizzle[1], e->swizzle[2], e->swizzle[3] };
        return spirv_value_array(w, SPV_OP_VECTOR_SHUFFLE, type, o, 2 + e->swizzle_count);
    }
    case BMF_SHADER_EXPR_UNARY: {
        u32 x = spirv_expr(w, e->operand);
        if (e->op == BMF_SHADER_OP_NEG) return spirv_value(w, e->type.base == BMF_SHADER_BASE_FLOAT ? SPV_OP_F_NEGATE : SPV_OP_S_NEGATE, type, 1, x);
        if (e->op == BMF_SHADER_OP_NOT) return spirv_value(w, SPV_OP_LOGICAL_NOT, type, 1, x);
        return spirv_value(w, SPV_OP_NOT, type, 1, x);
    }
    case BMF_SHADER_EXPR_BINARY: {
        u32 a = spirv_expr(w, e->operand);
        u32 b = spirv_expr(w, e->operand2);
        return spirv_binary(w, e->op, e->operand, a, e->operand2, b, e->type);
    }
    case BMF_SHADER_EXPR_SELECT: {
        u32 condition = spirv_expr(w, e->operand);
        u32 a = spirv_expr(w, e->operand2);
        u32 b = spirv_expr(w, e->operand3);
        // SPIR-V 1.0: a vector select takes a vector condition.
        if (e->type.width > 1) condition = spirv_splat(w, e->operand, condition, BMF_SHADER_BASE_BOOL, e->type.width);
        return spirv_value(w, SPV_OP_SELECT, type, 3, condition, a, b);
    }
    case BMF_SHADER_EXPR_CALL: {
        u32 o[1 + BMF_SHADER_MAX_ARGS];
        o[0] = w->function_ids[e->function->index];
        for (i32 i = 0; i < e->arg_count; i++) o[1 + i] = spirv_expr(w, e->args[i]);
        return spirv_value_array(w, SPV_OP_FUNCTION_CALL, type, o, 1 + e->arg_count);
    }
    case BMF_SHADER_EXPR_INTRINSIC: return spirv_intrinsic(w, e);
    case BMF_SHADER_EXPR_CONSTRUCT: return spirv_construct(w, e);
    default: break;
    }
    return spirv_value(w, SPV_OP_UNDEF, type, 0);   // unmapped: the checker rejects OpUndef
}

// The pointer to an assignment target (a variable, its members, one component) and its type.
static u32 spirv_lvalue(spirv_writer* w, const bmf_shader_expr* target) {
    const bmf_shader_expr* chain[BMF_SHADER_MAX_DEPTH + 2];
    i32 depth = 0;
    const bmf_shader_expr* e = target;
    while ((e->kind == BMF_SHADER_EXPR_MEMBER || e->kind == BMF_SHADER_EXPR_SWIZZLE) && depth < BMF_SHADER_MAX_DEPTH + 1) {
        chain[depth++] = e;
        e = e->operand;
    }
    const spirv_binding* b = e->kind == BMF_SHADER_EXPR_NAME ? spirv_find(w, e->var) : 0;
    u32 type = spirv_type(w, target->type);
    if (!b || !b->is_variable) return spirv_value(w, SPV_OP_UNDEF, spirv_pointer_type(w, SPV_STORAGE_FUNCTION, type), 0);
    if (depth == 0) return b->id;
    u32 o[2 + BMF_SHADER_MAX_DEPTH + 2];
    o[0] = b->id;
    for (i32 i = 0; i < depth; i++) {   // outermost access first
        const bmf_shader_expr* x = chain[depth - 1 - i];
        o[1 + i] = spirv_int_constant(w, x->kind == BMF_SHADER_EXPR_MEMBER ? x->member_index : x->swizzle[0]);
    }
    return spirv_value_array(w, SPV_OP_ACCESS_CHAIN, spirv_pointer_type(w, SPV_STORAGE_FUNCTION, type), o, 1 + depth);
}

// A Function variable for an assigned local, a loop counter or an assigned parameter (in the
// first block: the caller emits all of them before any other instruction of the function).
static u32 spirv_local_variable(spirv_writer* w, const bmf_shader_var* v) {
    u32 id = spirv_new_id(w);
    u32 o[3] = { spirv_pointer_type(w, SPV_STORAGE_FUNCTION, spirv_type(w, v->type)), id, SPV_STORAGE_FUNCTION };
    spirv_inst(w, &w->code, SPV_OP_VARIABLE, o, 3);
    spirv_name(w, id, v->name);
    spirv_bind(w, v, id, 1);
    return id;
}

static void spirv_declare_locals(spirv_writer* w, const bmf_shader_stmt* s) {
    if (!s) return;
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK:
        for (const bmf_shader_stmt* x = s->first; x; x = x->next) spirv_declare_locals(w, x);
        return;
    case BMF_SHADER_STMT_VAR:
        if (s->var->kind == BMF_SHADER_VAR_LOCAL && s->var->assigned) spirv_local_variable(w, s->var);
        return;
    case BMF_SHADER_STMT_IF:
        spirv_declare_locals(w, s->first);
        spirv_declare_locals(w, s->second);
        return;
    case BMF_SHADER_STMT_FOR:
        spirv_local_variable(w, s->var);
        spirv_declare_locals(w, s->first);
        return;
    default: return;
    }
}

static void spirv_stmt(spirv_writer* w, const bmf_shader_stmt* s) {
    switch (s->kind) {
    case BMF_SHADER_STMT_BLOCK:
        for (const bmf_shader_stmt* x = s->first; x; x = x->next) spirv_stmt(w, x);
        return;
    case BMF_SHADER_STMT_VAR: {
        const bmf_shader_var* v = s->var;
        const spirv_binding* b = spirv_find(w, v);
        if (b && b->is_variable) {   // an assigned local: store its value (zero without one) each time
            u32 value = v->init ? spirv_expr(w, v->init) : spirv_null_constant(w, spirv_type(w, v->type));
            spirv_code(w, SPV_OP_STORE, 2, b->id, value);
        } else {
            spirv_bind(w, v, v->init ? spirv_expr(w, v->init) : spirv_null_constant(w, spirv_type(w, v->type)), 0);
        }
        return;
    }
    case BMF_SHADER_STMT_ASSIGN: {
        u32 pointer = spirv_lvalue(w, s->target);
        u32 value = spirv_expr(w, s->value);
        if (s->op != BMF_SHADER_OP_NONE) {
            u32 old = spirv_value(w, SPV_OP_LOAD, spirv_type(w, s->target->type), 1, pointer);
            value = spirv_binary(w, s->op, s->target, old, s->value, value, s->target->type);
        }
        spirv_code(w, SPV_OP_STORE, 2, pointer, value);
        return;
    }
    case BMF_SHADER_STMT_IF: {
        u32 condition = spirv_expr(w, s->condition);
        u32 then_label = spirv_new_id(w);
        u32 merge = spirv_new_id(w);
        u32 else_label = s->second ? spirv_new_id(w) : merge;
        spirv_code(w, SPV_OP_SELECTION_MERGE, 2, merge, 0u);
        spirv_ensure_block(w);
        u32 o[3] = { condition, then_label, else_label };
        spirv_inst(w, &w->code, SPV_OP_BRANCH_CONDITIONAL, o, 3);
        w->block_open = 0;
        spirv_label(w, then_label);
        spirv_stmt(w, s->first);
        if (w->block_open) spirv_terminate(w, SPV_OP_BRANCH, 1, merge);
        if (s->second) {
            spirv_label(w, else_label);
            spirv_stmt(w, s->second);
            if (w->block_open) spirv_terminate(w, SPV_OP_BRANCH, 1, merge);
        }
        spirv_label(w, merge);   // no predecessor when both sides return: closed by OpUnreachable at the end
        return;
    }
    case BMF_SHADER_STMT_FOR: {
        const spirv_binding* counter = spirv_find(w, s->var);
        u32 counter_id = counter ? counter->id : 0;
        u32 start = spirv_expr(w, s->var->init);
        spirv_code(w, SPV_OP_STORE, 2, counter_id, start);
        u32 header = spirv_new_id(w), check = spirv_new_id(w), body = spirv_new_id(w), next = spirv_new_id(w), merge = spirv_new_id(w);
        spirv_terminate(w, SPV_OP_BRANCH, 1, header);
        spirv_label(w, header);
        spirv_code(w, SPV_OP_LOOP_MERGE, 3, merge, next, 0u);
        spirv_terminate(w, SPV_OP_BRANCH, 1, check);
        spirv_label(w, check);
        u32 condition = spirv_expr(w, s->condition);
        u32 o[3] = { condition, body, merge };
        spirv_inst(w, &w->code, SPV_OP_BRANCH_CONDITIONAL, o, 3);
        w->block_open = 0;
        spirv_label(w, body);
        spirv_stmt(w, s->first);
        if (w->block_open) spirv_terminate(w, SPV_OP_BRANCH, 1, next);
        spirv_label(w, next);   // the continue target: the step, then back to the header
        const bmf_shader_stmt* step = s->step;
        u32 type = spirv_type(w, s->var->type);
        u32 old = spirv_value(w, SPV_OP_LOAD, type, 1, counter_id);
        u32 amount = spirv_expr(w, step->value);
        u32 stepped = spirv_value(w, step->op == BMF_SHADER_OP_ADD ? SPV_OP_I_ADD : SPV_OP_I_SUB, type, 2, old, amount);
        spirv_code(w, SPV_OP_STORE, 2, counter_id, stepped);
        spirv_terminate(w, SPV_OP_BRANCH, 1, header);
        spirv_label(w, merge);
        return;
    }
    case BMF_SHADER_STMT_RETURN: {
        u32 value = spirv_expr(w, s->value);
        spirv_terminate(w, SPV_OP_RETURN_VALUE, 1, value);
        return;
    }
    default: spirv_value(w, SPV_OP_UNDEF, spirv_type_void(w), 0); return;   // unmapped: the checker rejects OpUndef
    }
}

static void spirv_function(spirv_writer* w, const bmf_shader_function* f) {
    u32 return_type = spirv_type(w, f->return_type);
    u32 param_types[BMF_SHADER_MAX_PARAMS];
    for (i32 i = 0; i < f->param_count; i++) param_types[i] = spirv_type(w, f->params[i]->type);
    u32 function_type = spirv_function_type(w, return_type, param_types, f->param_count);
    u32 id = spirv_new_id(w);
    w->function_ids[f->index] = id;
    u32 o[4] = { return_type, id, 0, function_type };
    spirv_inst(w, &w->code, SPV_OP_FUNCTION, o, 4);
    spirv_name(w, id, f->name);
    u32 params[BMF_SHADER_MAX_PARAMS];
    for (i32 i = 0; i < f->param_count; i++) {
        params[i] = spirv_new_id(w);
        u32 p[2] = { param_types[i], params[i] };
        spirv_inst(w, &w->code, SPV_OP_FUNCTION_PARAMETER, p, 2);
        spirv_name(w, params[i], f->params[i]->name);
        spirv_bind(w, f->params[i], params[i], 0);
    }
    spirv_label(w, spirv_new_id(w));
    // Every Function variable first (assigned parameters, then locals and counters in order).
    u32 copies[BMF_SHADER_MAX_PARAMS];
    for (i32 i = 0; i < f->param_count; i++) copies[i] = f->params[i]->assigned ? spirv_local_variable(w, f->params[i]) : 0;
    spirv_declare_locals(w, f->body);
    for (i32 i = 0; i < f->param_count; i++) if (copies[i]) spirv_code(w, SPV_OP_STORE, 2, copies[i], params[i]);
    spirv_stmt(w, f->body);
    if (w->block_open) spirv_terminate(w, SPV_OP_UNREACHABLE, 0, 0);   // every path returned (the checker's rule)
    spirv_inst(w, &w->code, SPV_OP_FUNCTION_END, 0, 0);
}

// The Input or Output variable of one member of an entry point's input or result struct.
static u32 spirv_interface_variable(spirv_writer* w, const bmf_shader_member* x, u32 storage, const char* prefix) {
    u32 id = spirv_new_id(w);
    u32 o[3] = { spirv_pointer_type(w, storage, spirv_type(w, x->type)), id, storage };
    spirv_inst(w, &w->globals, SPV_OP_VARIABLE, o, 3);
    char name[96];
    i32 n = bmf_fmt_buf(name, (i32)sizeof name, "%s.%S", prefix, x->name);
    spirv_name(w, id, bmf_str_make(name, n < (i32)sizeof name ? n : (i32)sizeof name - 1));
    switch (x->semantic) {
    case BMF_SHADER_SEMANTIC_ATTR: case BMF_SHADER_SEMANTIC_TARGET: spirv_decorate(w, id, SPV_DECORATION_LOCATION, 1, (u32)x->semantic_index); break;
    case BMF_SHADER_SEMANTIC_VERTEX_INDEX: spirv_decorate(w, id, SPV_DECORATION_BUILTIN, 1, SPV_BUILTIN_VERTEX_INDEX); break;
    case BMF_SHADER_SEMANTIC_POSITION:
        spirv_decorate(w, id, SPV_DECORATION_BUILTIN, 1, storage == SPV_STORAGE_OUTPUT ? SPV_BUILTIN_POSITION : SPV_BUILTIN_FRAG_COORD);
        break;
    default: spirv_decorate(w, id, SPV_DECORATION_LOCATION, 1, (u32)x->location); break;
    }
    if (x->flat) spirv_decorate(w, id, SPV_DECORATION_FLAT, 0, 0);
    w->interface[w->interface_count++] = id;
    return id;
}

i32 bmf_shader_spirv(const bmf_shader_module* module, i32 stage, bmf_arena* arena, u32* words, i32 capacity) {
    i64 mark = bmf_arena_mark(arena);
    spirv_writer* w = (spirv_writer*)bmf_arena_push_zero(arena, (i64)sizeof(spirv_writer), 16);
    w->m = module;
    w->arena = arena;
    w->stage = (u8)stage;
    w->next_id = 1;
    b32 vertex = stage == BMF_SHADER_STAGE_VERTEX;
    i32 stage_index = vertex ? 0 : 1;
    const bmf_shader_function* entry = vertex ? module->vertex : module->fragment;
    w->main_id = spirv_new_id(w);

    // The interface: one Input variable per member of the input struct, one Output variable per
    // member of the result struct.
    const bmf_shader_struct* input_struct = module->structs[entry->params[0]->type.struct_index];
    const bmf_shader_struct* output_struct = module->structs[entry->return_type.struct_index];
    for (i32 i = 0; i < input_struct->member_count; i++) w->inputs[i] = spirv_interface_variable(w, &input_struct->members[i], SPV_STORAGE_INPUT, "input");
    for (i32 i = 0; i < output_struct->member_count; i++) w->outputs[i] = spirv_interface_variable(w, &output_struct->members[i], SPV_STORAGE_OUTPUT, "output");

    // The resources this stage uses (through every function it calls).
    for (i32 slot = 0; slot < BMF_SHADER_UNIFORM_SLOTS; slot++) {
        const bmf_shader_uniform_block* b = module->uniforms[slot];
        if (!b || !((module->uniform_mask[stage_index] >> slot) & 1)) continue;
        u32 members[1 + BMF_SHADER_MAX_MEMBERS];
        for (i32 i = 0; i < b->member_count; i++) members[1 + i] = spirv_type(w, b->members[i]->type);
        u32 struct_id = spirv_new_id(w);
        members[0] = struct_id;
        spirv_inst(w, &w->globals, SPV_OP_TYPE_STRUCT, members, 1 + b->member_count);
        spirv_name(w, struct_id, b->name);
        spirv_decorate(w, struct_id, SPV_DECORATION_BLOCK, 0, 0);
        for (i32 i = 0; i < b->member_count; i++) {
            spirv_member_name(w, struct_id, i, b->members[i]->name);
            spirv_member_decorate(w, struct_id, i, SPV_DECORATION_OFFSET, (u32)b->members[i]->offset);
        }
        u32 id = spirv_new_id(w);
        u32 o[3] = { spirv_pointer_type(w, SPV_STORAGE_UNIFORM, struct_id), id, SPV_STORAGE_UNIFORM };
        spirv_inst(w, &w->globals, SPV_OP_VARIABLE, o, 3);
        spirv_name(w, id, b->name);
        spirv_decorate(w, id, SPV_DECORATION_DESCRIPTOR_SET, 1, 0);
        spirv_decorate(w, id, SPV_DECORATION_BINDING, 1, (u32)slot);
        w->uniform_vars[slot] = id;
    }
    for (i32 kind = 0; kind < 2; kind++) {   // textures, then samplers
        i32 slots = kind == 0 ? BMF_SHADER_TEXTURE_SLOTS : BMF_SHADER_SAMPLER_SLOTS;
        u32 mask = kind == 0 ? module->texture_mask[stage_index] : module->sampler_mask[stage_index];
        for (i32 slot = 0; slot < slots; slot++) {
            const bmf_shader_var* v = kind == 0 ? module->textures[slot] : module->samplers[slot];
            if (!v || !((mask >> slot) & 1)) continue;
            u32 type;
            if (kind == 0) {
                u32 o_image[8] = { 0, spirv_scalar_type(w, BMF_SHADER_BASE_FLOAT), SPV_DIM_2D, 0, 0, 0, 1, 0 };
                type = spirv_intern(w, SPV_OP_TYPE_IMAGE, o_image, 8, 0);
            } else {
                u32 o_sampler[1] = { 0 };
                type = spirv_intern(w, SPV_OP_TYPE_SAMPLER, o_sampler, 1, 0);
            }
            u32 id = spirv_new_id(w);
            u32 o[3] = { spirv_pointer_type(w, SPV_STORAGE_UNIFORM_CONSTANT, type), id, SPV_STORAGE_UNIFORM_CONSTANT };
            spirv_inst(w, &w->globals, SPV_OP_VARIABLE, o, 3);
            spirv_name(w, id, v->name);
            spirv_decorate(w, id, SPV_DECORATION_DESCRIPTOR_SET, 1, 0);
            spirv_decorate(w, id, SPV_DECORATION_BINDING, 1, (u32)((kind == 0 ? 8 : 16) + slot));
            if (kind == 0) w->texture_vars[slot] = id;
            else w->sampler_vars[slot] = id;
        }
    }

    // The functions the entry function reaches (they only call functions defined above them),
    // in source order, then the entry function.
    u64 needed = 1ull << entry->index;
    for (i32 i = entry->index; i >= 0; i--) if ((needed >> i) & 1) needed |= module->functions[i]->calls;
    for (i32 i = 0; i <= entry->index; i++) if ((needed >> i) & 1) spirv_function(w, module->functions[i]);

    // main: inputs -> the input struct -> the entry function -> its members -> outputs.
    u32 void_type = spirv_type_void(w);
    u32 main_type = spirv_function_type(w, void_type, 0, 0);
    u32 o_main[4] = { void_type, w->main_id, 0, main_type };
    spirv_inst(w, &w->code, SPV_OP_FUNCTION, o_main, 4);
    spirv_name(w, w->main_id, bmf_str_from_cstr("main"));
    spirv_label(w, spirv_new_id(w));
    u32 parts[BMF_SHADER_MAX_MEMBERS];
    for (i32 i = 0; i < input_struct->member_count; i++) parts[i] = spirv_value(w, SPV_OP_LOAD, spirv_type(w, input_struct->members[i].type), 1, w->inputs[i]);
    u32 input_value = spirv_value_array(w, SPV_OP_COMPOSITE_CONSTRUCT, spirv_type(w, entry->params[0]->type), parts, input_struct->member_count);
    u32 result = spirv_value(w, SPV_OP_FUNCTION_CALL, spirv_type(w, entry->return_type), 2, w->function_ids[entry->index], input_value);
    for (i32 i = 0; i < output_struct->member_count; i++) {
        u32 member = spirv_value(w, SPV_OP_COMPOSITE_EXTRACT, spirv_type(w, output_struct->members[i].type), 2, result, (u32)i);
        spirv_code(w, SPV_OP_STORE, 2, w->outputs[i], member);
    }
    spirv_terminate(w, SPV_OP_RETURN, 0, 0);
    spirv_inst(w, &w->code, SPV_OP_FUNCTION_END, 0, 0);

    // The module: header, mode setting, the sections in the specification's logical order.
    spirv_section head = { 0, 0, 0 };
    u32* header = spirv_reserve(w, &head, 5);
    header[0] = SPV_MAGIC;
    header[1] = SPV_VERSION_1_0;
    header[2] = SPV_GENERATOR;
    header[3] = 0;   // the bound, below
    header[4] = 0;
    u32 capability[1] = { SPV_CAPABILITY_SHADER };
    spirv_inst(w, &head, SPV_OP_CAPABILITY, capability, 1);
    if (w->glsl) {
        u32 o[1 + 4];
        o[0] = w->glsl;
        i32 n = spirv_string_words(bmf_str_from_cstr("GLSL.std.450"), o + 1, 4);
        spirv_inst(w, &head, SPV_OP_EXT_INST_IMPORT, o, 1 + n);
    }
    u32 memory[2] = { SPV_ADDRESSING_LOGICAL, SPV_MEMORY_MODEL_GLSL450 };
    spirv_inst(w, &head, SPV_OP_MEMORY_MODEL, memory, 2);
    u32 entry_words[4 + 2 * BMF_SHADER_MAX_MEMBERS];
    entry_words[0] = vertex ? SPV_EXECUTION_MODEL_VERTEX : SPV_EXECUTION_MODEL_FRAGMENT;
    entry_words[1] = w->main_id;
    i32 n = 2 + spirv_string_words(bmf_str_from_cstr("main"), entry_words + 2, 2);
    for (i32 i = 0; i < w->interface_count; i++) entry_words[n++] = w->interface[i];
    spirv_inst(w, &head, SPV_OP_ENTRY_POINT, entry_words, n);
    if (!vertex) {
        u32 mode[2] = { w->main_id, SPV_EXECUTION_MODE_ORIGIN_UPPER_LEFT };
        spirv_inst(w, &head, SPV_OP_EXECUTION_MODE, mode, 2);
    }
    head.words[3] = w->next_id;
    const spirv_section* sections[5] = { &head, &w->names, &w->annotations, &w->globals, &w->code };
    i32 total = 0;
    for (i32 s = 0; s < 5; s++) {
        for (i32 i = 0; i < sections[s]->count; i++, total++) if (total < capacity) words[total] = sections[s]->words[i];
    }
    bmf_arena_pop_to(arena, mark);
    return total;
}
