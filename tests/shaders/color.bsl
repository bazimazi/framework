// Test shader (tests/test_gpu_d3d11.c), ported from the hand-written color.hlsl (task 3-01; 3-03 deleted it):
// pixel coordinates (y down) to clip space through a uniform block; per-instance color.
uniform(0) params {
    float2 target_size;
    float depth;
    float unused;
};

struct vs_in {
    float2 position : attr(0);
    float4 color : attr(1);
};

struct vs_out {
    float4 position : position;
    float4 color;
};

struct ps_out {
    float4 color : target(0);
};

vertex vs_out vs_main(vs_in input) {
    vs_out output;
    output.position = float4(input.position.x / target_size.x * 2.0 - 1.0, 1.0 - input.position.y / target_size.y * 2.0, depth, 1.0);
    output.color = input.color;
    return output;
}

fragment ps_out ps_main(vs_out input) {
    ps_out output;
    output.color = input.color;
    return output;
}
