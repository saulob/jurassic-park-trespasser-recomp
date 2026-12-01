#version 450

layout(push_constant) uniform PassPush {
    vec4 pass_rect;
    vec4 pass_uv;
    vec4 pass_color;
    vec4 pass_params;
} pc;

layout(set = 0, binding = 0) uniform sampler2D scene_color;
layout(set = 0, binding = 1) uniform sampler2D water_mask;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(scene_color, pixel, 0);
    vec4 mask = texelFetch(water_mask, pixel, 0);
    if (mask.w <= 0.0) {
        out_color = base;
        return;
    }
    vec2 inv = pc.pass_color.xy;
    vec2 uv = (gl_FragCoord.xy + mask.xy / mask.w) * inv;
    if (any(lessThan(uv, pc.pass_params.xy)) || any(greaterThan(uv, pc.pass_params.zw))) {
        out_color = base;
        return;
    }
    ivec2 tap = ivec2(floor(uv / inv - 0.5));
    ivec2 last = ivec2(round(1.0 / inv)) - 1;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            vec4 sample_mask = texelFetch(water_mask, clamp(tap + ivec2(x, y), ivec2(0), last), 0);
            if (sample_mask.w < 0.999 || abs(sample_mask.z - mask.z / mask.w) > 0.001) {
                out_color = base;
                return;
            }
        }
    }
    out_color = vec4(mix(base.rgb, texture(scene_color, uv).rgb, clamp(mask.w, 0.0, 1.0)), base.a);
}
