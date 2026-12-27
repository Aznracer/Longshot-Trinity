// (Longshot Trinity) What units_where.comp and .frag have in common (gpu_units.h): the arithmetic, and which of the GPU's units ran each wave, with how many lanes and for how long.
// gl_CoreIDARM is the console driver's HW_REG_HW_ID1 as it is (ps5/mesa-patches/0007); clock2x32ARB is the GPU's own clock, of which 20 bits count
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_ballot : require
#extension GL_ARM_shader_core_builtins : require
#extension GL_EXT_shader_realtime_clock : require
#extension GL_ARB_shader_clock : require
layout(set = 0, binding = 1) buffer Seen { uint waves, lanes, ticks, clocks; uint unit[4096]; } seen;
layout(push_constant) uniform P { float a, b; uint turns, small; } pc;
vec4 work(vec4 x) {   // (32 multiply-adds a turn. Two constants to each make an instruction of eight bytes; with nothing but the wave's own numbers, added up in place, it has four)
    vec4 y = x + 0.5;
    if (pc.small == 0) {
        const vec4 a = vec4(pc.a), b = vec4(pc.b);
        for (uint i = 0; i < pc.turns; i++) {
            x = fma(x, a, b), y = fma(y, a, b);
            x = fma(x, a, b), y = fma(y, a, b);
            x = fma(x, a, b), y = fma(y, a, b);
            x = fma(x, a, b), y = fma(y, a, b);
        }
    } else {
        const vec4 a = vec4(x.x * pc.b);   // (a wave's own number; and each line goes by the one before it, so none can be worked out ahead)
        for (uint i = 0; i < pc.turns; i++) {
            x = fma(a, y, x), y = fma(a, x, y);
            x = fma(a, y, x), y = fma(a, x, y);
            x = fma(a, y, x), y = fma(a, x, y);
            x = fma(a, y, x), y = fma(a, x, y);
        }
    }
    return x * y;
}
void note(uint from, uint clock) {
    const uint to = clockRealtime2x32EXT().x, end = clock2x32ARB().x;
    const uint lanes = subgroupBallotBitCount(subgroupBallot(true));
    if (!subgroupElect()) return;
    atomicAdd(seen.waves, 1u), atomicAdd(seen.lanes, lanes), atomicAdd(seen.ticks, to - from), atomicAdd(seen.clocks, (end - clock & 0xfffffu) >> 6);
    atomicAdd(seen.unit[gl_CoreIDARM >> 8 & 4095u], 1u);
}
