// Coverage fixture (task 3-01): every construct and intrinsic of the bmf shader language at least
// once, so the front end's AST dump (tests/shaders/expected/coverage.ast) and later each back end's
// output (3-02, 3-04b, 3-05) are checked on all of them. Not a pipeline the engine draws with.
uniform(1) coverage_frame {
    float4 tint;
    float2 scale;
    int bias;
    uint mask;
    float3 axis;
    float amount;
};
texture2d(2) image;
sampler(1) image_sampler;

const int COUNT = 4;
const uint SHIFT = 3u;
const float HALF = 0.5;
const float2 ORIGIN = float2(-1.0, 1.0);
const int MIXED = (COUNT * 3 - 2) / 2 % 3;   // folded: 2
const bool ENABLED = true;

struct vs_in {
    float2 position : attr(0);
    float4 color : attr(2);
    uint flags : attr(3);
    float weight : attr(5);
    float3 normal : attr(6);
    uint vertex_id : vertex_index;
};

struct vs_out {
    float4 position : position;
    float4 color;
    flat int index;
    flat uint flags;
    float weight;
};

struct ps_out {
    float4 color : target(0);
};

struct pair {
    float first;
    int2 second;
};

pair make_pair(float value, int2 other) {
    pair result;
    result.first = value;
    result.second = other;
    return result;
}

float shape(float x) {
    float y = abs(x) + saturate(x) + sqrt(x) + sin(x) + cos(x) + floor(x) + ceil(x) + fract(x) + sign(x) + step(HALF, x);
    return clamp(y, 0.0, 1.0);
}

// Precedence and associativity (C's table); the grouping of each line is in coverage.ast.
uint precedence(uint a, uint b, uint c, bool p, bool q) {
    uint x = a + b << c;                         // (a + b) << c
    uint y = a << b + c;                         // a << (b + c)
    uint z = a & b | c ^ a;                      // (a & b) | (c ^ a)
    uint u = a * b + c % a - b / c;              // ((a * b) + (c % a)) - (b / c)
    uint t = a - b - c;                          // (a - b) - c
    bool w = a < b == b < c;                     // (a < b) == (b < c)
    bool v = a == b && b != c || c > a && p;     // ((a == b) && (b != c)) || ((c > a) && p)
    uint s = v ? a : w ? b : c;                  // v ? a : (w ? b : c)
    uint r = ~a >> 1u & b;                       // ((~a) >> 1) & b
    return q ? x + y + z + u + t + s + r : 0u;
}

vertex vs_out vs_main(vs_in input) {
    vs_out output;
    const float2 local_scale = scale * HALF;
    float2 p = input.position * local_scale + ORIGIN;
    int total = 0;
    for (int i = 0; i < COUNT; i++) {
        total += i;
    }
    for (uint k = 8u; k > 0u; k -= 2u) total -= int(k);
    for (int j = 3; j >= 0; j--) {
        if (j <= 1) total += j;
    }
    int2 ints = int2(total, -bias);
    ints *= 2;
    int index = abs(ints.x) % 7 + min(ints.y, 3) - max(-ints.x, 1);
    uint bits = (input.flags << SHIFT | mask) ^ ~input.vertex_id;
    bits >>= 1u;
    bits &= 0xFFFFu;
    bits |= 1u;
    bits ^= 2u;
    bits <<= 1u;
    bits %= 1000u;
    bool2 switches = bool2(ENABLED, !ENABLED);
    bool either = switches.x || switches.y && index != 0 && total >= -5;
    bits += precedence(bits, 3u, 5u, either, true);
    float w = either ? lerp(0.0, 1.0, input.weight) : float(bits) / 1e3;
    w /= 2.0;
    w -= HALF * 0.25;
    w = max(w, length(input.normal) + dot(input.normal, axis));
    pair both = make_pair(w, ints);
    output.position = float4(p, 0.0, 1.0);
    output.position.z = both.first - floor(both.first);
    output.color = input.color.bgra * tint;
    output.color *= -float4(1.0, 1.0, 1.0, -1.0);
    output.index = both.second.y + MIXED;
    output.flags = bits + uint(index) + clamp(input.flags, 1u, 9u);
    output.weight = shape(w);
    if (index < 0) {
        output.weight = 0.0;
    } else if (index > 100) {
        output.weight = 1.0;
    }
    return output;
}

fragment ps_out ps_main(vs_out input) {
    ps_out output;
    float4 texel = sample_level(image, image_sampler, input.color.xy, 0.0);
    float2 halves = unpack_half2(input.flags);
    output.color = texel * input.weight * amount + float4(halves, float(input.index), 1.0);
    if (input.index == 3) return output;
    output.color.w = 1.0;
    return output;
}
