#version 450

layout(push_constant) uniform Push {
    vec4 target;
    uvec4 draw_u;
    vec4 fog_color;
    vec4 fx_water;
    vec4 fx_sky;
    vec4 fx_extra;
    vec4 fx_water3;
} pc;

layout(set = 0, binding = 2) uniform sampler2D water_waves;

layout(location = 0) in vec4 in_diffuse;
layout(location = 1) in vec4 in_specular;
layout(location = 2) flat in vec4 in_flat_diffuse;
layout(location = 3) flat in vec4 in_flat_specular;
layout(location = 4) in vec2 in_uv;
layout(location = 5) flat in uint in_layer;
layout(location = 6) noperspective in float in_rhw;

layout(location = 0) out vec4 out_mask;

void main() {
    vec2 waves = texture(water_waves, in_uv).rg;
    vec2 shift = waves * pc.fx_water.z * clamp(in_rhw * pc.fx_extra.y, 0.0, 1.0) * vec2(pc.fx_water.w, 1.0);
    out_mask = vec4(shift * pc.target.xy, pc.fx_extra.z, 1.0);
}
