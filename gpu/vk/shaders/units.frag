#version 450
// (Longshot Trinity) How much arithmetic the GPU does in pixel shaders (gpu_units.h): units.comp's, a pixel for a pixel
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform P { float a, b; uint turns; } pc;
void main() {
    const vec4 a = vec4(pc.a), b = vec4(pc.b);
    vec4 x = vec4(gl_FragCoord.xyx, 2.0) * 0.001, y = x + 0.5;
    for (uint i = 0; i < pc.turns; i++) {
        x = fma(x, a, b), y = fma(y, a, b);
        x = fma(x, a, b), y = fma(y, a, b);
        x = fma(x, a, b), y = fma(y, a, b);
        x = fma(x, a, b), y = fma(y, a, b);
    }
    o_color = x * y;
}
