// Test shader (tests/test_gpu_d3d11.c), ported from the hand-written texture.hlsl (task 3-01; 3-03 deleted it):
// a full-target quad from the vertex index (triangle strip, no vertex buffers) sampling
// texture2d(0) with sampler(0). The HLSL's implicit-level Sample is sample_level at level 0 (one
// mip level: the same texel; 3-02 checks it).
texture2d(0) source;
sampler(0) source_sampler;

struct vs_in {
    uint id : vertex_index;
};

struct vs_out {
    float4 position : position;
    float2 uv;
};

struct ps_out {
    float4 color : target(0);
};

vertex vs_out vs_main(vs_in input) {
    float2 uv = float2(float(input.id & 1u), float(input.id >> 1u));
    vs_out output;
    output.position = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    output.uv = uv;
    return output;
}

fragment ps_out ps_main(vs_out input) {
    ps_out output;
    output.color = sample_level(source, source_sampler, input.uv, 0.0);
    return output;
}
