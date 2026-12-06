// Test shader (tests/test_gpu_d3d11.c, gpu.d3d11_flat_varying; task 3-02): a flat varying takes
// the provoking (first) vertex's value on the whole triangle, a smooth one is interpolated. The
// draw2d shader cannot show a lost `flat`: its flat varyings are equal at every vertex of an
// instance. Positions in pixels (y down) for a 64 x 64 target; per-vertex colors.
struct vs_in {
    float2 position : attr(0);
    float4 color : attr(1);
};

struct vs_out {
    float4 position : position;
    float4 smooth_color;
    flat float4 flat_color;
    flat uint corner;
};

struct ps_out {
    float4 color : target(0);
};

vertex vs_out vs_main(vs_in input) {
    vs_out output;
    output.position = float4(input.position.x / 32.0 - 1.0, 1.0 - input.position.y / 32.0, 0.0, 1.0);
    output.smooth_color = input.color;
    output.flat_color = input.color;
    output.corner = input.color.x > 0.5 ? 1u : 2u;
    return output;
}

// Left half of the target: the flat color with the corner id in alpha (1 / 255 for the first
// vertex); right half: the smooth color.
fragment ps_out ps_main(vs_out input) {
    ps_out output;
    float alpha = float(input.corner) / 255.0;
    output.color = input.position.x < 32.0 ? float4(input.flat_color.xyz, alpha) : input.smooth_color;
    return output;
}
