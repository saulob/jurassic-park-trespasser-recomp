#version 450
/* SMAA 1x luma edge detection. Port of SMAA.hlsl (MIT, Copyright (C) 2013 Jorge Jimenez et al.). */

layout(push_constant) uniform PassPush {
    vec4 pass_rect;
    vec4 pass_uv;
    vec4 pass_color;
    vec4 pass_params;
} pc;

layout(set = 0, binding = 0) uniform sampler2D tex0;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

const float SMAA_THRESHOLD = 0.1;

void main() {
    vec4 m = pc.pass_params;
    vec4 off0 = vec4(-m.x, 0.0, 0.0, -m.y) + in_uv.xyxy;
    vec4 off1 = vec4( m.x, 0.0, 0.0,  m.y) + in_uv.xyxy;
    vec4 off2 = vec4(-2.0 * m.x, 0.0, 0.0, -2.0 * m.y) + in_uv.xyxy;
    vec3 w = vec3(0.2126, 0.7152, 0.0722);
    float L = dot(textureLod(tex0, in_uv, 0.0).rgb, w);
    float Lleft = dot(textureLod(tex0, off0.xy, 0.0).rgb, w);
    float Ltop = dot(textureLod(tex0, off0.zw, 0.0).rgb, w);
    vec4 delta;
    delta.xy = abs(L - vec2(Lleft, Ltop));
    vec2 edges = step(vec2(SMAA_THRESHOLD), delta.xy);
    if (dot(edges, vec2(1.0, 1.0)) == 0.0) {
        out_color = vec4(0.0);
        return;
    }
    float Lright = dot(textureLod(tex0, off1.xy, 0.0).rgb, w);
    float Lbottom = dot(textureLod(tex0, off1.zw, 0.0).rgb, w);
    delta.zw = abs(L - vec2(Lright, Lbottom));
    vec2 maxDelta = max(delta.xy, delta.zw);
    float Lleftleft = dot(textureLod(tex0, off2.xy, 0.0).rgb, w);
    float Ltoptop = dot(textureLod(tex0, off2.zw, 0.0).rgb, w);
    delta.zw = abs(vec2(Lleft, Ltop) - vec2(Lleftleft, Ltoptop));
    maxDelta = max(maxDelta.xy, delta.zw);
    edges *= step(maxDelta * 0.5, delta.xy);
    out_color = vec4(edges, 0.0, 0.0);
}
