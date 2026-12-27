#version 450
#extension GL_GOOGLE_include_directive : require
// (Longshot Trinity) The same arithmetic by a pixel shader, and which units did it (gpu_units.h)
#include "units_where.glsl"
layout(early_fragment_tests) in;
layout(location = 0) out vec4 o_color;
void main() {
    const uint from = clockRealtime2x32EXT().x, clock = clock2x32ARB().x;
    o_color = work(vec4(gl_FragCoord.xyx, 2.0) * 0.001);
    note(from, clock);
}
