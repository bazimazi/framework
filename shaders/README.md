# shaders: the bmf shader language (`.bsl`)

Every pipeline shader is written once, in the bmf shader language, and compiled at build time by our own tool, `tools/shader` (`shader.exe`), to every backend's language (D-27 as amended by A-14). The language is a small HLSL-shaped C subset: if you know HLSL, the differences are listed at the end. **Status:** the front end (3-01) and the HLSL and WGSL back ends (3-02) are done, and D3D11 and WebGPU render only with the generated shaders (3-03: the hand-written `shaders/d3d11/` and `shaders/webgpu/` were deleted after the generated ones rendered byte-identical images on WARP and SwiftShader). SPIR-V for Vulkan (3-04) is emitted too: one module per stage, checked by our own structural checker before it is written; the Vulkan backend draws with it (M20, task 3-13). MSL 2.3 for Metal (3-05) is emitted as well (`out/gen/shaders/msl/<name>.metal`); the Metal backend (3-43) will compile it.

## Files and the tool
- One file = one shader id = one `vertex` and one `fragment` function, plus the structs, consts, functions and resources they use. File names `[a-z][a-z0-9_]*.bsl`: `shaders/draw2d.bsl` is shader id `BMF_SHADER_DRAW2D`. There is no preprocessor and no include: each file stands alone. Hand-written `.hlsl`, `.wgsl` or `.metal` files are refused here (the build stops with an error).
- `build shaders` (also run first by `build win64`, `build wasm` and `build test`) builds shader.exe when needed and writes `out/gen/shaders/hlsl/<name>.hlsl`, `out/gen/shaders/wgsl/<name>.wgsl` `out/gen/shaders/spirv/<name>.vert.spv` and `.frag.spv` (embedded in `out/gen/shaders_vulkan.h`) and `out/gen/shaders/msl/<name>.metal` (3-05), then compiles the HLSL with d3dcompiler (`out/gen/shaders_d3d11.h`) and embeds the WGSL (`out/gen/shaders_web.h`). The generated files are readable and mirror the `.bsl` line for line, so a d3dcompiler or browser message that names a generated line is easy to map back. Test shaders live in `tests/shaders/*.bsl` (ids from 56, `build test` only).
- `shader.exe --check FILE...` checks files; `shader.exe --ast FILE OUT` writes the checked AST; `shader.exe --emit DIR FILE...` writes `DIR/hlsl/`, `DIR/wgsl/`, `DIR/spirv/` and `DIR/msl/`; `shader.exe --dis FILE` prints the SPIR-V of a `.bsl` file (both stages) or of a `.spv` module with the checker's verdict (formats and the target mapping in `tools/shader/README.md`). `build test` checks every `.bsl` under `shaders/` and `tests/shaders/` (host check `shader`), creates every generated WGSL file's pipeline in headless Edge (host check `wgsl`) and, where Apple's Metal Developer Tools for Windows are installed, compiles every generated MSL file (host check `msl_compile`; skipped with a message otherwise).
- Names that are words of HLSL, WGSL or MSL (`sample`, `filter`, `target`, `line`, `point`, `texture`, `select`, `mix`, and for MSL C++ keywords, Metal types and the metal namespace's functions such as `distance`, `level`, `bias`, `constant`) are fine: the back ends write them as `_<name>`.
- An error is one line, the clang format (D-12), then a JSON line:
  `shaders/draw2d.bsl:12:5: error: unknown identifier 'softnes'; did you mean 'softness'? [unknown]`.
  The first error stops the compile. The bracketed word is the category (table at the end).

## Lexical rules
- ASCII outside comments. Comments: `// ...` and `/* ... */` (not nested).
- Identifiers: `[A-Za-z_][A-Za-z0-9_]*`, at most 64 bytes. Names starting with `_` or containing `__` are reserved for generated code.
- Integer literals: decimal (`0`, `42`; no leading zeros, so no octal) or hexadecimal (`0xFF`), at most `0xFFFFFFFF`, with an optional `u` suffix (`1u` is a `uint`).
- Float literals: `1.0`, `.5`, `5.`, `1e-12`, `2.5e3`. No suffix (`1.0f` is an error: floats are always 32-bit). Values are correctly rounded to f32.
- `true`, `false`.
- Keywords: `struct const uniform texture2d sampler vertex fragment flat if else for return true false` and the type names. `attr position vertex_index target` are words only after a member's `:`.
- Words of HLSL, WGSL or C that the language does not have are errors with what to write instead (`[reserved]`): `static cbuffer tbuffer Texture2D SamplerState register packoffset nointerpolation linear noperspective centroid while do break continue switch case default goto discard void in out inout half double min16float unsigned signed matrix vector typedef enum sizeof let var fn vec2 vec3 vec4` and the matrix types (`float4x4`, ...).

## Types
- Scalars `bool int uint float`, vectors `bool2..4 int2..4 uint2..4 float2..4`. 32-bit only. No matrices, arrays or pointers yet (added when a shader needs one).
- `struct name { [flat] type member [: semantic]; ... };` Members are scalars, vectors or structs declared above. No empty structs.
- `texture2d` and `sampler` are not value types: they exist only as resource declarations and as `sample_level` arguments.
- **No implicit conversions**, except integer literals: an unsuffixed integer literal (or a constant expression of them, which is folded) takes the type its context needs: `int`, `uint` or `float` (exactly representable, else `[constant]`). `float x = 1;`, `kind & 0xFF` with a `uint kind`, `clamp(v, 0, 1)` with a `float v`. Alone (`1 < 2`), it is `int`. A literal never becomes a vector by itself, except as an intrinsic argument (below).

## Declarations (top level, in any order, but every name before its use)
- `const type NAME = constant-expression;` (also `const int A = 1, B = 2;`). Scalars or vectors; the value is built only from literals, consts, operators, constructors and swizzles. Integer consts are folded (overflow, division by zero and shifts outside 0..31 are `[constant]` errors).
- `uniform(N) name { type member; ... };` N = 0..3. Members are `float`, `int` or `uint` scalars or vectors (no `bool`, no structs) and are read as globals by their own names (as HLSL cbuffer members). Layout: in order, natural alignment (scalars 4 bytes, 2-vectors 8, 3- and 4-vectors 16; a scalar may follow a 3-vector in the same 16 bytes), size rounded up to 16. A member that would need padding is an error: write the padding member yourself, so the C struct is the same on every target (HLSL packing, WGSL uniform layout, std140 and MSL agree on such layouts).
- `texture2d(N) name;` N = 0..7. `sampler(N) name;` N = 0..3.
- Every declared resource must be used by the entry points (through the functions they call); an unused one is a `[slot]` error, because D3D drops unused resources and bind sets list exactly the used slots.
- Functions: `type name(type param, ...) { ... }`. Every function returns a value (no `void`), parameters are passed by value (assignable inside: the function works on its copy). A function can call only functions **defined above it**, so there is no recursion. Entry points cannot be called.
- No global variables (use `const` or a uniform block).

| Resource | gpu.h slot | HLSL | WGSL (`@group(0)`) | SPIR-V (set 0) | MSL |
|---|---|---|---|---|---|
| `uniform(N)` | bind set uniform N | `b<N>` | `@binding(N)` | binding N | `[[buffer(N)]]` |
| `texture2d(N)` | bind set texture N | `t<N>` | `@binding(8+N)` | binding 8+N | `[[texture(N)]]` |
| `sampler(N)` | bind set sampler N | `s<N>` | `@binding(16+N)` | binding 16+N | `[[sampler(N)]]` |
| `attr(N)` | vertex location N | `ATTR<N>` | `@location(N)` | Location N | `[[attribute(N)]]` |

(MSL, task 3-05: Metal has one buffer index space, so vertex buffer i is buffer index 16 + i in the pipeline's MTLVertexDescriptor, above the uniforms' 0..3; resources are entry point parameters, passed on to the functions that use them; `vertex_index` = `[[vertex_id]]`, `position` = `[[position]]`, varying L = `[[user(locnL)]]` (`flat` adds `[[flat]]`), `target(N)` = `[[color(N)]]`. SPIR-V: `vertex_index` = BuiltIn VertexIndex, `position` = Position in the vertex stage and FragCoord in the fragment stage, varying L = Location L, `flat` = Flat, `target(N)` = Location N; entry point `main` in each stage's module.)

## Entry points
```
vertex vs_out vs_main(vs_in input) { ... }
fragment ps_out ps_main(vs_out input) { ... }
```
- Exactly one `vertex` and one `fragment` function per file. Each takes one struct and returns one struct. The fragment input is the vertex output struct.
- Vertex input struct: every member has `attr(N)` (N = 0..15, unique; type `float`, `float2`, `float3`, `float4` or `uint`, the gpu.h vertex formats; `U8X4_UNORM` arrives as `float4`) or `vertex_index` (`uint`, at most one). There is no instance index yet (Vulkan's includes the first instance and D3D's does not: the language must define it first).
- Vertex output struct (the varyings): exactly one `float4 name : position` (clip space, D3D convention: y up, z 0..1, on every target: Vulkan flips the viewport; read in the fragment function `.xy` is the pixel center in target pixels, y down, as SV_Position, and `.z` the depth; `.w` differs by target (D3D: clip w; Vulkan and Metal: 1 / w), so outside the vertex function the checker refuses reading it: read the position through a swizzle of `x`, `y` and `z` only (`.xy`, `.z`, `.xyz`), never `.w`, `.a` or the whole vector, `[interface]`); every other member has no semantic and gets locations 0, 1, ... in member order. Varyings are `float`, `int` or `uint` scalars or vectors (no `bool`); **integer varyings must be `flat`** (not interpolated); `flat` on a float varying is allowed (`nointerpolation`).
- Fragment output struct: `float4 name : target(0)` (one color target).
- A struct has at most one of these roles. Plain structs (no semantics) are fine as locals, parameters and return values.

## Statements
- `{ ... }` blocks with their own scope. **No redeclaration and no shadowing**: a name declared in a function differs from every visible local, every global, every struct and every function.
- `type a = value, b;` locals; without a value a local is zero (all targets), so reads are defined. `const type a = value;` local consts take any value and cannot be assigned.
- `target = value;` and `target op= value;` (`+= -= *= /= %= &= |= ^= <<= >>=`), `target++;`, `target--;` (statements only). Targets: a local, a parameter, a struct member of one, or **one** vector component (`v.x = 1.0;`; `v.xy = ...` is an error: assign the whole vector). Not assignable: consts, uniform members, loop counters. A statement that only computes a value (`f(x);`) is an error.
- `if (bool) statement [else statement]`. The condition is a `bool` (`if (x != 0)`, not `if (x)`). A declaration as the whole body of `if`, `else` or `for` needs braces.
- `for (int i = START; i < BOUND; i++) statement`: the counter is `int` or `uint`, declared in the loop; START and BOUND are constant expressions; the condition is `counter <, <=, >, >= or != constant`; the step is `i++`, `i--`, `i += C` or `i -= C` (C a nonzero constant); the body cannot assign the counter. The trip count is computed at compile time and is at most 1024. No `while`, `break` or `continue`.
- `return value;` Every path of a function returns, and nothing follows a `return` in its block (unreachable code is an error).

## Expressions
- Precedence, highest first (C's): postfix (`f(x)`, `type(x)`, `.member`, `.xyzw`); unary `- ! ~`; `* / %`; `+ -`; `<< >>`; `< <= > >=`; `== !=`; `&`; `^`; `|`; `&&`; `||`; `?:` (right-associative). Binary operators are left-associative.
- Arithmetic `+ - * /` on `int`, `uint`, `float` scalars and vectors of one type, or a vector and a scalar of its base type (`v * 2.0`, `v - pad`); `%` on `int`/`uint` only. Unary `-` on `int` and `float` (not `uint`).
- Bitwise `& | ^ << >> ~` on `int`/`uint` scalars or vectors; both operands the same type. Constant shift amounts are 0..31.
- Comparisons: `== !=` on two scalars of one type (`bool` too), `< <= > >=` on two `int`, `uint` or `float` scalars; the result is `bool`. Vectors are compared component by component.
- `&& || !` on `bool` scalars.
- `c ? a : b`: `c` is a `bool` scalar; `a` and `b` are scalars or vectors of one type. **Both branches are evaluated** (WGSL `select`), so a branch may not call a function or sample a texture (`[ternary]`); intrinsics are fine.
- Swizzles: 1 to 4 of `x y z w` or of `r g b a` (not mixed), within the vector: `v.xy`, `c.bgra`, `p.xxyy`.
- Constructors: `float2(x, y)`, `float4(v.xy, 0.0, 1.0)` (component widths add up), `float2(s)` (one scalar of the same base: a splat), and conversions with one argument of another base and the same width: `float(i)`, `uint(f)`, `float2(u2)`. No conversions to or from `bool` (use a comparison or `?:`). Float to integer conversion of a value out of range is target-defined.
- No struct constructors, no indexing (`v[i]`), no method calls.

## Intrinsics (the closed list)
T is one scalar or vector type, the same for every argument and the result unless stated. A scalar **literal** argument where T is a vector is splatted (`max(q, 0.0)` with a `float2 q`); other scalar arguments are not.

| Intrinsic | Types | Result |
|---|---|---|
| `abs(T)` | float, int | T |
| `min(T, T)`, `max(T, T)` | float, int, uint | T |
| `clamp(T x, T low, T high)` | float, int, uint | T |
| `saturate(T)` | float | clamp(x, 0, 1) |
| `lerp(T a, T b, T t)` | float | a + (b - a) * t (HLSL `lerp`, WGSL `mix`) |
| `length(T)` | float | float |
| `dot(T, T)` | float vectors | float |
| `sqrt sin cos floor ceil fract(T)` | float | T (`fract` = x - floor(x), HLSL `frac`) |
| `sign(T)` | float | T: -1, 0 or 1 (as float, unlike HLSL's int) |
| `step(T edge, T x)` | float | x >= edge ? 1 : 0 |
| `unpack_half2(uint)` | | float2: the low 16 bits as a half float in `.x`, the high 16 in `.y` (HLSL `f16tof32`, WGSL `unpack2x16float`) |
| `sample_level(texture2d, sampler, float2 uv, float level)` | | float4 |

Sampling is `sample_level` only, in either stage: an explicit level needs no implicit derivatives, whose uniformity rules differ per target. Textures have one mip level, so `level` is `0.0`.

## Errors (the categories)
| Category | Meaning |
|---|---|
| `[lex]` | a character, comment, number or identifier the lexer cannot read (`1.0f`, `#include`, `@`, an unterminated `/*`) |
| `[reserved]` | a word of HLSL or C the language does not have, or a reserved name (`_x`, `a__b`); the message says what to write |
| `[syntax]` | expected one thing, found another; empty statements, global variables, declarations as unbraced bodies |
| `[nesting]` | statements and expressions nested more than 128 levels deep |
| `[limit]` | a table is full: 32 structs, 32 members, 64 functions, 16 parameters, 16 arguments, 256 consts, 16 varyings, 1 MiB of source |
| `[unknown]` | an unknown identifier, type, member, function, swizzle or semantic, with "did you mean" (also for HLSL and WGSL spellings: `frac`, `mix`, `SV_Position`) |
| `[redefinition]` | a name declared twice, shadowing, or an intrinsic's name |
| `[type]` | an operand, argument, initializer, condition or uniform member of the wrong type, or a uniform member that would need padding |
| `[arity]` | a call or constructor with the wrong number of arguments or components |
| `[return]` | a function that can end without returning, code after a return, a return value of the wrong type |
| `[recursion]` | a function calling itself or a function defined below it |
| `[constant]` | a const value that is not constant, division by zero, a shift outside 0..31, a literal or folded value out of range |
| `[loop]` | a `for` that is not counted with constant bounds, or runs more than 1024 times |
| `[assign]` | an assignment to a const, uniform member, loop counter, multi-component swizzle or a value |
| `[slot]` | a resource or `attr` slot out of range or used twice, a `target` other than 0, a resource the entry points never use |
| `[interface]` | entry-point rules: one vertex and one fragment function, their structs, semantics, `flat`, `position`; reading `.w` (or the whole vector) of the position outside the vertex function |
| `[ternary]` | a function call or texture sample in a branch of `?:` |

## From HLSL
| HLSL | bmf shader language |
|---|---|
| `cbuffer frame : register(b0) { ... };` | `uniform(0) frame { ... };` |
| `Texture2D t : register(t0); SamplerState s : register(s0);` | `texture2d(0) t; sampler(0) s;` |
| `t.SampleLevel(s, uv, 0)`, `t.Sample(s, uv)` | `sample_level(t, s, uv, 0.0)` |
| `static const uint K = 0;` | `const uint K = 0;` |
| `float2 p : ATTR0;`, `uint id : SV_VertexID` (parameter) | members `float2 p : attr(0);`, `uint id : vertex_index;` of the input struct |
| `float4 pos : SV_Position;`, `nointerpolation uint k : TEXCOORD4;` | `float4 pos : position;`, `flat uint k;` |
| `float4 ps_main(...) : SV_Target` | `fragment ps_out ps_main(...)` with `float4 color : target(0);` in `ps_out` |
| `frac`, `f16tof32(x & 0xFFFF)`, `sincos(a, s, c)` | `fract`, `unpack_half2(x).x`, `s = sin(a); c = cos(a);` |
| `float2(id & 1, id >> 1)` (implicit uint to float) | `float2(float(id & 1u), float(id >> 1u))` |
| `float4(0)`, `(float2)x` | `float4(0.0)`, `float2(x)` |
| `while`, `break`, `discard`, `out` parameters, matrices, arrays | not (yet) part of the language |
