#version 450
/* SMAA 1x neighbourhood blending. Port of SMAA.hlsl (MIT, 2013 Jorge Jimenez et al.). */

layout(push_constant) uniform PassPush {
    vec4 pass_rect;
    vec4 pass_uv;
    vec4 pass_color;
    vec4 pass_params;
} pc;

layout(set = 0, binding = 0) uniform sampler2D color_tex;
layout(set = 0, binding = 1) uniform sampler2D blend_tex;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 m = pc.pass_params;
    vec4 off = vec4(m.x, 0.0, 0.0, m.y) + in_uv.xyxy;
    vec4 a;
    a.x = textureLod(blend_tex, off.xy, 0.0).a;
    a.y = textureLod(blend_tex, off.zw, 0.0).g;
    a.wz = textureLod(blend_tex, in_uv, 0.0).xz;
    if (dot(a, vec4(1.0)) < 1e-5) {
        out_color = textureLod(color_tex, in_uv, 0.0);
        return;
    }
    bool h = max(a.x, a.z) > max(a.y, a.w);
    vec4 blending_offset = vec4(0.0, a.y, 0.0, a.w);
    vec2 blending_weight = a.yw;
    if (h) {
        blending_offset = vec4(a.x, 0.0, a.z, 0.0);
        blending_weight = a.xz;
    }
    blending_weight /= dot(blending_weight, vec2(1.0));
    vec4 blending_coord = blending_offset * vec4(m.x, m.y, -m.x, -m.y) + in_uv.xyxy;
    vec4 color = blending_weight.x * textureLod(color_tex, blending_coord.xy, 0.0);
    color += blending_weight.y * textureLod(color_tex, blending_coord.zw, 0.0);
    out_color = color;
}
