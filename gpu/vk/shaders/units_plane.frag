#version 450
// (Longshot Trinity) where a pixel is, and which plane it is of (units_plane.vert, units_check.comp)
layout(location = 0) flat in uint i_plane;
layout(location = 0) out vec4 o_color;
void main() {
    const uvec2 p = uvec2(gl_FragCoord.xy);
    o_color = vec4(uvec4(p.x & 255u, p.y & 255u, p.x >> 8 | p.y >> 8 << 4, i_plane == 0u ? 85u : 170u)) / 255.0;
}
