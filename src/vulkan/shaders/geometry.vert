#version 450
layout(location = 0) in vec3 point;
layout(push_constant) uniform Geometry { vec4 clip[4]; } geometry;

void main() {
    vec4 p = vec4(point, 1.0);
    gl_Position = vec4(dot(geometry.clip[0], p), -dot(geometry.clip[1], p),
                       dot(geometry.clip[2], p), dot(geometry.clip[3], p));
}
