#version 460
// (Longshot Trinity) The Christmas event's shapes, their colour (festive.vert): into a layer of its own (sRGB, premultiplied), which festive.comp puts over the
// picture. What the scene has in front of them hides them: its depth is read here, at the four texels round the place, so an edge
// is as soft as the depth is coarse.
layout(constant_id = 0) const int KIND = 0;
layout(set = 0, binding = 7) uniform sampler2DArray textures;
layout(set = 0, binding = 8) uniform sampler2DArray sprites;   // (three snowflakes and the bulb)
layout(set = 0, binding = 9) uniform sampler2D depth;
layout(push_constant) uniform P {
    vec4 size;
    vec4 weather;
    uvec4 rooms;
} pc;
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec3 v_uv;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in float v_dist;
layout(location = 4) flat in vec4 v_scene;
layout(location = 0) out vec4 color;

const vec3 kLight = vec3(0.3119, 0.8733, 0.3743);   // (from above, a little to the side: the light Longshot PC gives a mod's models)

float seen() {
    const vec2 at = gl_FragCoord.xy / pc.size.xy * pc.size.zw + v_scene.xy - 0.5;
    const vec2 whole = floor(at), part = at - whole;
    const ivec2 last = ivec2(pc.size.zw) - 1;
    vec4 d;
    d.x = texelFetch(depth, clamp(ivec2(whole), ivec2(0), last), 0).r;
    d.y = texelFetch(depth, clamp(ivec2(whole) + ivec2(1, 0), ivec2(0), last), 0).r;
    d.z = texelFetch(depth, clamp(ivec2(whole) + ivec2(0, 1), ivec2(0), last), 0).r;
    d.w = texelFetch(depth, clamp(ivec2(whole) + ivec2(1, 1), ivec2(0), last), 0).r;
    // (how far the scene is there: device depth = a + b / distance)
    const vec4 den = d - v_scene.z;
    const vec4 inverse = den / v_scene.w;   // (1 / distance; the sky's is 0)
    const float nearest = v_dist - (0.05 + 0.004 * v_dist);
    const vec4 open = vec4(lessThanEqual(inverse * nearest, vec4(1.0)));
    return mix(mix(open.x, open.y, part.x), mix(open.z, open.w, part.x), part.y);
}

void main() {
    vec4 c = v_color;
    float solid = 1.0;   // (how much of what is behind it a shape hides: a glow hides nothing)
    if (KIND == 0) {
        // (the camera goes through the props, the game knows nothing of them: one that near goes, texel by texel, so nothing in it depends on what was drawn first)
        if (smoothstep(0.15, 0.6, v_dist) <= fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))))) discard;
        if (v_uv.z >= 0.0) c.rgb *= texture(textures, v_uv).rgb;
        vec3 n = normalize(v_normal);
        if (!gl_FrontFacing) n = -n;
        c.rgb *= 0.45 + 0.55 * max(dot(n, kLight), 0.0);
    } else if (KIND == 2) {
        const float r2 = dot(v_uv.xy, v_uv.xy);
        const float body = max(abs(v_uv.x), abs(v_uv.y)) < 0.5 ? texture(sprites, vec3(v_uv.xy * vec2(1.0, -1.0) + 0.5, v_uv.z)).a : 0.0;
        const float glow = 0.18 * exp(-3.6 * r2) * clamp(1.0 - r2 / 2.25, 0.0, 1.0);
        const vec3 hot = mix(c.rgb, vec3(1.0), 0.45 * exp(-60.0 * r2));
        c.rgb = hot * body + v_color.rgb * glow * (1.0 - body);
        solid = body;
        if (body + glow < 0.004) discard;
    } else if (KIND == 3) {
        c.a *= texture(sprites, vec3(v_uv.xy * vec2(1.0, -1.0) + 0.5, v_uv.z)).a;
    }
    if (c.a < 0.004) discard;
    c.a *= seen();
    if (c.a < 0.004) discard;
    color = vec4(c.rgb * c.a, c.a * solid);
}
