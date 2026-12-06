// Names fixture (task 3-02): identifiers that are words of HLSL or WGSL (keywords, reserved
// words, builtins the back ends write, the entry point names), which the back ends rename to
// "_" + name. build test compiles the generated HLSL with d3dcompiler (test shader names) and
// shader.emit compares both outputs with tests/shaders/expected/names.{hlsl,wgsl}. Not a pipeline
// the engine draws with.
uniform(0) filter {
    float4 sample;
    float2 target;
    float line;
    float point;
};
texture2d(0) texture;
sampler(0) select;

const float mix = 0.25;

struct vs_in {
    float2 position : attr(0);
    uint vertex_id : vertex_index;
};

struct vs_out {
    float4 position : position;
    float2 vec2f;
    flat uint f32;
};

struct ps_out {
    float4 color : target(0);
};

struct frac {
    float lerp_amount;
    float smooth;
};

// A helper with the vertex entry point's name: renamed, the entry point keeps vs_main.
float vs_main(float precise, float shared) {
    return precise * mix + shared;
}

frac f16tof32(float half_value) {
    frac result;
    result.lerp_amount = half_value;
    result.smooth = vs_main(half_value, 1.0);
    return result;
}

vertex vs_out entry_vertex(vs_in input) {
    vs_out output;
    float pass = point + line;
    frac technique = f16tof32(pass);
    output.position = float4(input.position * target, technique.smooth, 1.0);
    output.vec2f = input.position;
    output.f32 = input.vertex_id;
    return output;
}

fragment ps_out entry_fragment(vs_out input) {
    ps_out output;
    float4 texel = sample_level(texture, select, input.vec2f, 0.0);
    output.color = texel * sample;
    return output;
}
