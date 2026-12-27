// (Longshot Trinity) What units_where.comp and .frag have in common (gpu_units.h): which of the GPU's units ran each wave, and for how long.
// gl_CoreIDARM is the console driver's HW_REG_HW_ID1 as it is (ps5/mesa-patches/0007)
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_ARM_shader_core_builtins : require
#extension GL_EXT_shader_realtime_clock : require
layout(set = 0, binding = 1) buffer Seen { uint waves, ticks, bad, other; uint unit[4096]; } seen;
layout(push_constant) uniform P { float a, b; uint turns, what; } pc;
vec4 work(vec4 x) {   // (units.comp's and units.frag's own)
    const vec4 a = vec4(pc.a), b = vec4(pc.b);
    vec4 y = x + 0.5;
    for (uint i = 0; i < pc.turns; i++) {
        x = fma(x, a, b), y = fma(y, a, b);
        x = fma(x, a, b), y = fma(y, a, b);
        x = fma(x, a, b), y = fma(y, a, b);
        x = fma(x, a, b), y = fma(y, a, b);
    }
    return x * y;
}
void note(uint from) {
    const uint to = clockRealtime2x32EXT().x;
    if (!subgroupElect()) return;
    atomicAdd(seen.waves, 1u), atomicAdd(seen.ticks, to - from);
    atomicAdd(seen.unit[gl_CoreIDARM >> 8 & 4095u], 1u);
}
