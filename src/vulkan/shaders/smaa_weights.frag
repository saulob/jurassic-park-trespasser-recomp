#version 450
/* SMAA 1x blending weight calculation, SMAA_PRESET_HIGH. Port of SMAA.hlsl (MIT, 2013 Jorge Jimenez et al.). */

layout(push_constant) uniform PassPush {
    vec4 pass_rect;
    vec4 pass_uv;
    vec4 pass_color;
    vec4 pass_params;
} pc;

layout(set = 0, binding = 0) uniform sampler2D edges_tex_s;
layout(set = 0, binding = 1) uniform sampler2D area_tex_s;
layout(set = 0, binding = 2) uniform sampler2D search_tex_s;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

const int SMAA_STEPS = 16;
const int SMAA_STEPS_DIAG = 8;

vec2 decode_diag(vec2 e) {
    e.r = e.r * abs(5.0 * e.r - 5.0 * 0.75);
    return round(e);
}

vec4 decode_diag4(vec4 e) {
    e.rb = e.rb * abs(5.0 * e.rb - 5.0 * 0.75);
    return round(e);
}

vec2 area_tex(vec2 dist, vec2 e, float offset) {
    vec2 t = vec2(16.0) * round(4.0 * e) + dist;
    t = t / vec2(160.0, 560.0) + 0.5 / vec2(160.0, 560.0);
    t.y += offset / 7.0;
    return textureLod(area_tex_s, t, 0.0).rg;
}

vec2 area_diag_tex(vec2 dist, vec2 e, float offset) {
    vec2 t = vec2(20.0) * e + dist;
    t = t / vec2(160.0, 560.0) + 0.5 / vec2(160.0, 560.0);
    t.x += 0.5;
    t.y += offset / 7.0;
    return textureLod(area_tex_s, t, 0.0).rg;
}

float search_length(vec2 e, float offset) {
    vec2 scale = vec2(66.0, 33.0) * vec2(0.5, -1.0);
    vec2 bias = vec2(66.0, 33.0) * vec2(offset, 1.0);
    scale += vec2(-1.0, 1.0);
    bias += vec2(0.5, -0.5);
    scale /= vec2(64.0, 16.0);
    bias /= vec2(64.0, 16.0);
    return textureLod(search_tex_s, scale * e + bias, 0.0).r;
}

vec2 search_diag1(vec2 uv, vec2 dir, vec4 m, out vec2 e) {
    vec4 c = vec4(uv, -1.0, 1.0);
    for (int i = 0; i < SMAA_STEPS_DIAG && c.z < float(SMAA_STEPS_DIAG - 1) && c.w > 0.9; i++) {
        c.xyz = vec3(m.xy, 1.0) * vec3(dir, 1.0) + c.xyz;
        e = textureLod(edges_tex_s, c.xy, 0.0).rg;
        c.w = dot(e, vec2(0.5));
    }
    return c.zw;
}

vec2 search_diag2(vec2 uv, vec2 dir, vec4 m, out vec2 e) {
    vec4 c = vec4(uv, -1.0, 1.0);
    c.x += 0.25 * m.x;
    for (int i = 0; i < SMAA_STEPS_DIAG && c.z < float(SMAA_STEPS_DIAG - 1) && c.w > 0.9; i++) {
        c.xyz = vec3(m.xy, 1.0) * vec3(dir, 1.0) + c.xyz;
        e = textureLod(edges_tex_s, c.xy, 0.0).rg;
        e = decode_diag(e);
        c.w = dot(e, vec2(0.5));
    }
    return c.zw;
}

vec2 diag_weights(vec2 uv, vec2 e, vec4 m) {
    vec2 weights = vec2(0.0);
    vec4 d;
    vec2 end;
    if (e.r > 0.0) {
        d.xz = search_diag1(uv, vec2(-1.0, 1.0), m, end);
        d.x += (end.y > 0.9) ? 1.0 : 0.0;
    } else {
        d.xz = vec2(0.0);
    }
    d.yw = search_diag1(uv, vec2(1.0, -1.0), m, end);
    if (d.x + d.y > 2.0) {
        vec4 c = vec4(-d.x + 0.25, d.x, d.y, -d.y - 0.25) * m.xyxy + uv.xyxy;
        vec4 s;
        s.xy = textureLodOffset(edges_tex_s, c.xy, 0.0, ivec2(-1, 0)).rg;
        s.zw = textureLodOffset(edges_tex_s, c.zw, 0.0, ivec2(1, 0)).rg;
        s = decode_diag4(s);
        vec2 cc = 2.0 * s.xz + s.yw;
        if (d.z > 0.9) cc.x = 0.0;
        if (d.w > 0.9) cc.y = 0.0;
        weights += area_diag_tex(d.xy, cc, 0.0);
    }
    d.xz = search_diag2(uv, vec2(-1.0, -1.0), m, end);
    if (textureLodOffset(edges_tex_s, uv, 0.0, ivec2(1, 0)).r > 0.0) {
        d.yw = search_diag2(uv, vec2(1.0, 1.0), m, end);
        d.y += (end.y > 0.9) ? 1.0 : 0.0;
    } else {
        d.yw = vec2(0.0);
    }
    if (d.x + d.y > 2.0) {
        vec4 c = vec4(-d.x, -d.x, d.y, d.y) * m.xyxy + uv.xyxy;
        vec4 s;
        s.x = textureLodOffset(edges_tex_s, c.xy, 0.0, ivec2(-1, 0)).g;
        s.y = textureLodOffset(edges_tex_s, c.xy, 0.0, ivec2(0, -1)).r;
        s.zw = textureLodOffset(edges_tex_s, c.zw, 0.0, ivec2(1, 0)).gr;
        vec2 cc = 2.0 * s.xz + s.yw;
        if (d.z > 0.9) cc.x = 0.0;
        if (d.w > 0.9) cc.y = 0.0;
        weights += area_diag_tex(d.xy, cc, 0.0).gr;
    }
    return weights;
}

float search_x_left(vec2 uv, float end, vec4 m) {
    vec2 e = vec2(0.0, 1.0);
    for (int i = 0; i < SMAA_STEPS && uv.x > end && e.g > 0.8281 && e.r == 0.0; i++) {
        e = textureLod(edges_tex_s, uv, 0.0).rg;
        uv = -vec2(2.0, 0.0) * m.xy + uv;
    }
    float offset = -(255.0 / 127.0) * search_length(e, 0.0) + 3.25;
    return m.x * offset + uv.x;
}

float search_x_right(vec2 uv, float end, vec4 m) {
    vec2 e = vec2(0.0, 1.0);
    for (int i = 0; i < SMAA_STEPS && uv.x < end && e.g > 0.8281 && e.r == 0.0; i++) {
        e = textureLod(edges_tex_s, uv, 0.0).rg;
        uv = vec2(2.0, 0.0) * m.xy + uv;
    }
    float offset = -(255.0 / 127.0) * search_length(e, 0.5) + 3.25;
    return -m.x * offset + uv.x;
}

float search_y_up(vec2 uv, float end, vec4 m) {
    vec2 e = vec2(1.0, 0.0);
    for (int i = 0; i < SMAA_STEPS && uv.y > end && e.r > 0.8281 && e.g == 0.0; i++) {
        e = textureLod(edges_tex_s, uv, 0.0).rg;
        uv = -vec2(0.0, 2.0) * m.xy + uv;
    }
    float offset = -(255.0 / 127.0) * search_length(e.gr, 0.0) + 3.25;
    return m.y * offset + uv.y;
}

float search_y_down(vec2 uv, float end, vec4 m) {
    vec2 e = vec2(1.0, 0.0);
    for (int i = 0; i < SMAA_STEPS && uv.y < end && e.r > 0.8281 && e.g == 0.0; i++) {
        e = textureLod(edges_tex_s, uv, 0.0).rg;
        uv = vec2(0.0, 2.0) * m.xy + uv;
    }
    float offset = -(255.0 / 127.0) * search_length(e.gr, 0.5) + 3.25;
    return -m.y * offset + uv.y;
}

void h_corner(inout vec2 weights, vec4 uv, vec2 d) {
    vec2 lr = step(d.xy, d.yx);
    vec2 rounding = (1.0 - 0.25) * lr / (lr.x + lr.y);
    vec2 factor = vec2(1.0);
    factor.x -= rounding.x * textureLodOffset(edges_tex_s, uv.xy, 0.0, ivec2(0, 1)).r;
    factor.x -= rounding.y * textureLodOffset(edges_tex_s, uv.zw, 0.0, ivec2(1, 1)).r;
    factor.y -= rounding.x * textureLodOffset(edges_tex_s, uv.xy, 0.0, ivec2(0, -2)).r;
    factor.y -= rounding.y * textureLodOffset(edges_tex_s, uv.zw, 0.0, ivec2(1, -2)).r;
    weights *= clamp(factor, 0.0, 1.0);
}

void v_corner(inout vec2 weights, vec4 uv, vec2 d) {
    vec2 lr = step(d.xy, d.yx);
    vec2 rounding = (1.0 - 0.25) * lr / (lr.x + lr.y);
    vec2 factor = vec2(1.0);
    factor.x -= rounding.x * textureLodOffset(edges_tex_s, uv.xy, 0.0, ivec2(1, 0)).g;
    factor.x -= rounding.y * textureLodOffset(edges_tex_s, uv.zw, 0.0, ivec2(1, 1)).g;
    factor.y -= rounding.x * textureLodOffset(edges_tex_s, uv.xy, 0.0, ivec2(-2, 0)).g;
    factor.y -= rounding.y * textureLodOffset(edges_tex_s, uv.zw, 0.0, ivec2(-2, 1)).g;
    weights *= clamp(factor, 0.0, 1.0);
}

void main() {
    vec4 m = pc.pass_params;
    vec2 pix = in_uv * m.zw;
    vec4 off0 = vec4(-0.25, -0.125, 1.25, -0.125) * m.xyxy + in_uv.xyxy;
    vec4 off1 = vec4(-0.125, -0.25, -0.125, 1.25) * m.xyxy + in_uv.xyxy;
    vec4 off2 = vec4(-2.0, 2.0, -2.0, 2.0) * vec4(m.x, m.x, m.y, m.y) * float(SMAA_STEPS) +
                vec4(off0.xz, off1.yw);
    vec4 weights = vec4(0.0);
    vec2 e = textureLod(edges_tex_s, in_uv, 0.0).rg;
    if (e.g > 0.0) {
        weights.rg = diag_weights(in_uv, e, m);
        if (weights.r == -weights.g) {
            vec2 d;
            vec3 c;
            c.x = search_x_left(off0.xy, off2.x, m);
            c.y = off1.y;
            d.x = c.x;
            float e1 = textureLod(edges_tex_s, c.xy, 0.0).r;
            c.z = search_x_right(off0.zw, off2.y, m);
            d.y = c.z;
            d = abs(round(m.zz * d - pix.xx));
            vec2 sd = sqrt(d);
            float e2 = textureLodOffset(edges_tex_s, c.zy, 0.0, ivec2(1, 0)).r;
            weights.rg = area_tex(sd, vec2(e1, e2), 0.0);
            c.y = in_uv.y;
            h_corner(weights.rg, c.xyzy, d);
        } else {
            e.r = 0.0;
        }
    }
    if (e.r > 0.0) {
        vec2 d;
        vec3 c;
        c.y = search_y_up(off1.xy, off2.z, m);
        c.x = off0.x;
        d.x = c.y;
        float e1 = textureLod(edges_tex_s, c.xy, 0.0).g;
        c.z = search_y_down(off1.zw, off2.w, m);
        d.y = c.z;
        d = abs(round(m.ww * d - pix.yy));
        vec2 sd = sqrt(d);
        float e2 = textureLodOffset(edges_tex_s, c.xz, 0.0, ivec2(0, 1)).g;
        weights.ba = area_tex(sd, vec2(e1, e2), 0.0);
        c.x = in_uv.x;
        v_corner(weights.ba, c.xyxz, d);
    }
    out_color = weights;
}
