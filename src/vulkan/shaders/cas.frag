#version 450
/* FidelityFX Contrast Adaptive Sharpening 1.20190610, sharpen-only (MIT, 2017-2019 AMD).
 * UNORM gamma-space input uses the reference square/sqrt approximation. */

layout(push_constant) uniform PassPush {
    vec4 pass_rect;
    vec4 pass_uv;
    vec4 pass_color;
    vec4 pass_params;
} pc;

layout(set = 0, binding = 0) uniform sampler2D tex0;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main() {
    ivec2 size = ivec2(pc.pass_params.zw);
    ivec2 p = clamp(ivec2(floor(in_uv * pc.pass_params.zw)), ivec2(0), size - 1);
    vec3 b = texelFetch(tex0, clamp(p + ivec2(0, -1), ivec2(0), size - 1), 0).rgb;
    vec3 d = texelFetch(tex0, clamp(p + ivec2(-1, 0), ivec2(0), size - 1), 0).rgb;
    vec4 e = texelFetch(tex0, p, 0);
    vec3 f = texelFetch(tex0, clamp(p + ivec2(1, 0), ivec2(0), size - 1), 0).rgb;
    vec3 h = texelFetch(tex0, clamp(p + ivec2(0, 1), ivec2(0), size - 1), 0).rgb;
    b *= b;
    d *= d;
    e.rgb *= e.rgb;
    f *= f;
    h *= h;
    vec3 mn = min(min(min(d, e.rgb), f), min(b, h));
    vec3 mx = max(max(max(d, e.rgb), f), max(b, h));
    vec3 rcp = 1.0 / max(mx, vec3(1.0 / 255.0));
    vec3 amp = clamp(min(mn, vec3(1.0) - mx) * rcp, 0.0, 1.0);
    amp = sqrt(amp);
    float w = amp.g * pc.pass_params.x;
    float rcp_weight = 1.0 / (1.0 + 4.0 * w);
    vec3 color = clamp((b * w + d * w + f * w + h * w + e.rgb) * rcp_weight, 0.0, 1.0);
    out_color = vec4(sqrt(clamp(color, 0.0, 1.0)), e.a);
}
