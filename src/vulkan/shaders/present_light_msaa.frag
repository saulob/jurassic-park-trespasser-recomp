#version 450

layout(push_constant) uniform PassPush {
    vec4 pass_rect;
    vec4 pass_uv;
    vec4 pass_color;
    vec4 pass_params;  /* x=depth scale, y=depth floor, z=far, w=contact distance */
    vec4 pass_extra0;  /* xyz=sun in view space, w=strength */
    vec4 pass_extra1;  /* x=tan half x, y=tan half y, z=ambient, w=contact strength */
    vec4 pass_extra2;  /* x=scene width, y=scene height, z=relief strength */
} pc;

layout(set = 0, binding = 0) uniform sampler2D tex0;
layout(set = 0, binding = 1) uniform sampler2D gamma_lut;
layout(set = 0, binding = 2) uniform sampler2DMS depth_tex_ms;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

float depth_at(ivec2 p) {
    ivec2 hi = ivec2(pc.pass_extra2.xy) - 1;
    return texelFetch(depth_tex_ms, clamp(p, ivec2(0), hi), 0).r;
}

float light_z(float d) { return min(pc.pass_params.x / max(d, pc.pass_params.y), pc.pass_params.z); }

vec3 light_position(vec2 uv, float d) {
    float z = light_z(d);
    return vec3((uv.x * 2.0 - 1.0) * pc.pass_extra1.x * z, (1.0 - uv.y * 2.0) * pc.pass_extra1.y * z, z);
}

float light_contact(vec3 P, vec3 n, vec3 L) {
    float dist = length(P), fade = clamp(1.0 - (dist - 2.0) / max(pc.pass_params.w, 1.0), 0.0, 1.0);
    float occl = 0.0;
    if (pc.pass_extra1.w <= 0.0 || fade <= 0.0) return 1.0;
    for (int i = 1; i <= 8; i++) {
        vec3 q = P + L * ((0.45 + 0.06 * dist) * float(i));
        if (q.z <= 0.25) break;
        vec2 suv = vec2(q.x / (q.z * pc.pass_extra1.x) * 0.5 + 0.5, 0.5 - q.y / (q.z * pc.pass_extra1.y) * 0.5);
        if (suv.x <= 0.002 || suv.x >= 0.998 || suv.y <= 0.002 || suv.y >= 0.998) break;
        float sd = depth_at(ivec2(suv * pc.pass_extra2.xy));
        if (sd <= pc.pass_params.y) break;
        float diff = q.z - light_z(sd), thick = 0.35 + q.z * 0.03;
        if (diff > 0.015 + q.z * 0.002 && diff < thick) occl += 1.0 - float(i) / 9.0;
    }
    return clamp(1.0 - occl * 0.22 * pc.pass_extra1.w * clamp(dot(n, L), 0.0, 1.0), 0.0, 1.0);
}

float light_gain(vec2 uv) {
    float d = depth_at(ivec2(uv * pc.pass_extra2.xy));
    if (d <= pc.pass_params.y) return 1.0;
    vec3 P = light_position(uv, d);
    vec3 n = cross(dFdy(P), dFdx(P));
    float len = length(n);
    if (len <= 1e-12) return 1.0;
    n /= len;
    if (dot(n, P) > 0.0) n = -n;
    vec3 L = normalize(pc.pass_extra0.xyz);
    float ndl = dot(n, L);
    float relief = pc.pass_extra2.z * clamp(pc.pass_extra0.w, 0.0, 1.0);
    float gain = clamp(1.0 + (clamp((ndl + 0.35) / 1.35, 0.0, 1.0) - 0.5) * 2.0 * relief, 0.55, 1.35);
    return clamp(gain * light_contact(P, n, L), 0.55, 1.35);
}

void main() {
    vec4 c = clamp(texture(tex0, in_uv), 0.0, 1.0);
    c.rgb = clamp(c.rgb * light_gain(in_uv), 0.0, 1.0);
    ivec3 k = ivec3(round(c.rgb * 255.0));
    float r = texelFetch(gamma_lut, ivec2(k.r, 0), 0).r;
    float g = texelFetch(gamma_lut, ivec2(k.g, 0), 0).g;
    float b = texelFetch(gamma_lut, ivec2(k.b, 0), 0).b;
    out_color = vec4(r, g, b, c.a);
}
