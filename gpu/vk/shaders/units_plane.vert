#version 450
// (Longshot Trinity) gpu_units.h's picture to check: eight pairs of planes over the whole target, one rising to the right and one downwards,
// each pair a little nearer than the one before
layout(location = 0) flat out uint o_plane;
void main() {
    const vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    o_plane = uint(gl_InstanceIndex) & 1u;
    gl_Position = vec4(p * 2.0 - 1.0, 0.1 + 0.4 * (o_plane == 0u ? p.x : p.y) + float(15 - gl_InstanceIndex) * 0.001, 1.0);
}
