// shader_spirv_dis.c: a SPIR-V disassembler for tests and agents (task 3-04, `shader.exe --dis`).
// It prints the modules shader_spirv.c writes in the usual assembly form, one instruction per line:
//   ; SPIR-V
//   ; Version: 1.0
//   ; Generator: 0x424d0001
//   ; Bound: 42
//   ; Schema: 0
//   OpCapability Shader
//   %1 = OpExtInstImport "GLSL.std.450"
//   %5 = OpTypeFloat 32
//   %7 = OpConstant %5 0.5
//   %9 = OpExtInst %5 %1 FMix %6 %7 %8
// Ids are numbers (%N; names are in the OpName lines), enums by name, OpConstant values by their
// type (floats in the shortest text that reads back the same bits), strings quoted. An opcode it
// does not know is printed as `OpUnknown(N)` with its raw words; a malformed instruction ends the
// listing with a `; malformed` line. Uses the opcode table of shader_spirv.c and the operand
// decoder of shader_spirv_check.c.

static const char* spirv_enum_name(char kind, u32 value) {
    switch (kind) {
    case 'C': return value == SPV_CAPABILITY_SHADER ? "Shader" : 0;
    case 'a': return value == SPV_ADDRESSING_LOGICAL ? "Logical" : 0;
    case 'm': return value == SPV_MEMORY_MODEL_GLSL450 ? "GLSL450" : 0;
    case 'x': return value == SPV_EXECUTION_MODEL_VERTEX ? "Vertex" : value == SPV_EXECUTION_MODEL_FRAGMENT ? "Fragment" : 0;
    case 'e': return value == SPV_EXECUTION_MODE_ORIGIN_UPPER_LEFT ? "OriginUpperLeft" : 0;
    case 'S':
        switch (value) {
        case SPV_STORAGE_UNIFORM_CONSTANT: return "UniformConstant";
        case SPV_STORAGE_INPUT: return "Input";
        case SPV_STORAGE_UNIFORM: return "Uniform";
        case SPV_STORAGE_OUTPUT: return "Output";
        case SPV_STORAGE_PRIVATE: return "Private";
        case SPV_STORAGE_FUNCTION: return "Function";
        default: return 0;
        }
    case 'd':
        switch (value) {
        case SPV_DECORATION_BLOCK: return "Block";
        case SPV_DECORATION_BUILTIN: return "BuiltIn";
        case SPV_DECORATION_FLAT: return "Flat";
        case SPV_DECORATION_LOCATION: return "Location";
        case SPV_DECORATION_BINDING: return "Binding";
        case SPV_DECORATION_DESCRIPTOR_SET: return "DescriptorSet";
        case SPV_DECORATION_OFFSET: return "Offset";
        default: return 0;
        }
    case 'B':
        switch (value) {
        case SPV_BUILTIN_POSITION: return "Position";
        case SPV_BUILTIN_FRAG_COORD: return "FragCoord";
        case SPV_BUILTIN_VERTEX_INDEX: return "VertexIndex";
        case SPV_BUILTIN_INSTANCE_INDEX: return "InstanceIndex";
        default: return 0;
        }
    case 'D': return value == SPV_DIM_2D ? "2D" : 0;
    case 'K': return value == 0 ? "Unknown" : 0;
    case 'F': case 'G': case 'L': return value == 0 ? "None" : 0;
    case 'I': return value == SPV_IMAGE_OPERANDS_LOD ? "Lod" : 0;
    case 'X': return value < SPV_GLSL_COUNT ? SPV_GLSL_NAMES[value] : 0;
    default: return 0;
    }
}

i32 bmf_shader_spirv_dis(const u32* words, i32 count, char* buf, i32 capacity) {
    shader_dump dump = { 0, buf, capacity, 0 };
    shader_dump* d = &dump;
    if (capacity > 0) buf[0] = 0;
    if (count < 5) {
        shader_dump_text(d, "; malformed: %i words, shorter than the header\n", count);
        return dump.length;
    }
    shader_dump_text(d, "; SPIR-V\n; Version: %u.%u\n; Generator: 0x%08x\n; Bound: %u\n; Schema: %u\n", (words[1] >> 16) & 0xFFu, (words[1] >> 8) & 0xFFu,
                     words[2], words[3], words[4]);
    // Scalar types seen so far (OpConstant prints its value by its type): id, 'i' int, 'u' uint, 'f' float.
    u32 scalar_ids[16];
    char scalar_kinds[16];
    i32 scalar_count = 0;
    spirv_operand operands[SPIRV_MAX_OPERANDS];
    for (i32 at = 5; at < count;) {
        u32 op = words[at] & 0xFFFFu;
        i32 length = (i32)(words[at] >> 16);
        if (length == 0 || at + length > count) {
            shader_dump_text(d, "; malformed: the instruction at word %i has %i words, past the end (%i)\n", at, length, count);
            break;
        }
        const u32* w = words + at;
        i32 n = spirv_decode(w, length, operands, SPIRV_MAX_OPERANDS);
        if (n < 0) {
            if (op < 256 && SPIRV_OPS[op].name) shader_dump_text(d, "%s", SPIRV_OPS[op].name);
            else shader_dump_text(d, "OpUnknown(%u)", op);
            for (i32 i = 1; i < length; i++) shader_dump_text(d, " 0x%08x", w[i]);
            shader_dump_text(d, op < 256 && SPIRV_OPS[op].name ? " ; malformed operands\n" : "\n");
            at += length;
            continue;
        }
        for (i32 k = 0; k < n; k++) if (operands[k].kind == 'R') shader_dump_text(d, "%%%u = ", w[operands[k].at]);
        shader_dump_text(d, "%s", SPIRV_OPS[op].name);
        u32 result_type = 0;
        for (i32 k = 0; k < n; k++) {
            const spirv_operand* o = &operands[k];
            u32 v = w[o->at];
            switch (o->kind) {
            case 'R': continue;
            case 'T': result_type = v; shader_dump_text(d, " %%%u", v); break;
            case 'i': case 'f': shader_dump_text(d, " %%%u", v); break;
            case 'n': shader_dump_text(d, " %u", v); break;
            case 's': {
                shader_dump_text(d, " \"");
                for (i32 i = 0; i < o->words * 4; i++) {
                    u8 ch = (u8)(w[o->at + i / 4] >> (8 * (i % 4)));
                    if (!ch) break;
                    if (ch == '"' || ch == '\\') shader_dump_text(d, "\\%c", (i32)ch);
                    else if (ch >= 32 && ch < 127) shader_dump_text(d, "%c", (i32)ch);
                    else shader_dump_text(d, "\\x%02x", (u32)ch);
                }
                shader_dump_text(d, "\"");
                break;
            }
            case 'c': {
                char kind = 0;
                for (i32 i = 0; i < scalar_count; i++) if (scalar_ids[i] == result_type) kind = scalar_kinds[i];
                if (kind == 'f') {
                    f32 f;
                    bmf_memcpy(&f, &v, 4);
                    char text[40];
                    i32 len = bmf_f32_to_text(f, text, 32);
                    b32 plain = 1;
                    for (i32 i = 0; i < len; i++) if (text[i] == '.' || text[i] == 'e' || text[i] == 'n' || text[i] == 'i') plain = 0;
                    if (plain) { text[len++] = '.'; text[len++] = '0'; text[len] = 0; }
                    shader_dump_text(d, " %s", text);
                } else if (kind == 'i') {
                    shader_dump_text(d, " %i", (i32)v);
                } else {
                    shader_dump_text(d, " %u", v);
                }
                break;
            }
            default: {
                const char* name = spirv_enum_name(o->kind, v);
                if (name) shader_dump_text(d, " %s", name);
                else shader_dump_text(d, " %u", v);
                break;
            }
            }
        }
        shader_dump_text(d, "\n");
        if ((op == SPV_OP_TYPE_INT || op == SPV_OP_TYPE_FLOAT) && scalar_count < 16) {
            scalar_ids[scalar_count] = w[1];
            scalar_kinds[scalar_count++] = op == SPV_OP_TYPE_FLOAT ? 'f' : w[3] ? 'i' : 'u';
        }
        at += length;
    }
    return dump.length;
}
