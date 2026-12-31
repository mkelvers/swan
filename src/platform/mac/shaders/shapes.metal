#include <metal_stdlib>
using namespace metal;

// renderer.m has this struct too.
struct Quad {
    float4 box;
    float4 source;
    float4 color;
    uint kind;
    uint padding[3];
};

struct Corner {
    float4 position [[position]];
    float2 source;
    float4 color [[flat]];
    uint kind [[flat]];
};

vertex Corner corner(uint vertex_index [[vertex_id]], uint quad_index [[instance_id]],
                     constant Quad *quads [[buffer(0)]], constant float2 &size [[buffer(1)]]) {
    Quad quad = quads[quad_index];
    float2 unit = float2(vertex_index & 1, vertex_index >> 1);
    float2 point = quad.box.xy + unit * quad.box.zw;
    Corner out;
    out.position = float4(point.x / size.x * 2 - 1, 1 - point.y / size.y * 2, 0, 1);
    out.source = quad.source.xy + unit * quad.source.zw;
    out.color = quad.color;
    out.kind = quad.kind;

    return out;
}

fragment float4 shade(Corner in [[stage_in]], texture2d<float> masks [[texture(0)]],
                      texture2d<float> colors [[texture(1)]]) {
    uint2 pixel = uint2(in.source);

    if (in.kind == 1) {
        return in.color * masks.read(pixel).r;
    }

    if (in.kind == 2) {
        return colors.read(pixel);
    }

    return in.color;
}
