#version 460
// (Longshot Trinity) The Christmas event's shapes (gpu/vk/vk_festive.cpp), all from the pack (ps5/christmas/bake.py) with no vertex buffers: the props, the
// lights' cords, the bulbs and the falling snow, one pipeline each (KIND). They are placed with the scene's own camera, read by the GPU
// where the game has it, its jitter taken out (as Longshot PC's world layer, gpu/vk/shaders/world.vert, places a mod's shapes).
layout(constant_id = 0) const int KIND = 0;   // 0 a prop, 1 a cord, 2 a bulb, 3 a snowflake

struct Instance {
    vec4 r0, r1, r2;   // the world from the model's box: 3 rows of 4
    vec4 tint;         // sRGB; w: 1 in a room
    vec4 ramp;         // metres: its own colours up to x, the whole tint from y
};
struct Room {
    vec4 a;   // its middle x z, its halves
    vec4 b;   // its turn's cos and sin, floor, top
    vec4 c;   // the top for a camera in it; its way in: length, half width
};
layout(std430, set = 0, binding = 0) readonly buffer Vertices { uvec4 vertices[]; };
layout(std430, set = 0, binding = 1) readonly buffer Materials { vec4 materials[]; };   // (a linear colour, its texture's layer or -1)
layout(std430, set = 0, binding = 2) readonly buffer Instances { Instance instances[]; };
layout(std430, set = 0, binding = 3) readonly buffer Points { vec4 points[]; };   // (a map's bulbs: the place, the colour's number; or its cords' pieces: from, to)
layout(std430, set = 0, binding = 4) readonly buffer Rooms { Room rooms[]; };
layout(std430, set = 0, binding = 5) readonly buffer Camera {   // (the game's: rows)
    vec4 view[3];
    vec4 vp[4];
    vec4 proj[4];
} cam;
layout(std430, set = 0, binding = 6) readonly buffer Light { vec4 light; };   // (the picture's mean brightness, eased: festive.comp)
layout(push_constant) uniform P {
    vec4 size;    // the layer's, the scene's (texels)
    vec4 weather; // seconds, how much snow falls (0 to 1), its cards, the lines of the picture / 1080 times the layer's scale
    uvec4 rooms;  // how many
} pc;

layout(location = 0) out vec4 v_color;             // (linear, premultiplied by nothing yet)
layout(location = 1) out vec3 v_uv;                // (z: the layer)
layout(location = 2) out vec3 v_normal;
layout(location = 3) out float v_dist;
layout(location = 4) flat out vec4 v_scene;        // (the jitter in the scene's texels, the depth's a and b)

const float kNear = 0.05;
const vec3 kBox = vec3(18.0, 14.0, 18.0);          // (metres of falling snow round the camera, its middle this far above it)
const float kUp = 3.0, kEdge = 3.5;

vec3 linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045))); }

vec4 project(vec3 p) {
    vec4 c = vec4(dot(cam.vp[0], vec4(p, 1.0)), dot(cam.vp[1], vec4(p, 1.0)), dot(cam.vp[2], vec4(p, 1.0)), dot(cam.vp[3], vec4(p, 1.0)));
    c.xy += vec2(cam.proj[0].z, cam.proj[1].z) * c.w;   // (the projection's third column moves the picture by minus itself)
    return c;
}
vec3 eye() {
    const vec3 t = vec3(cam.view[0].w, cam.view[1].w, cam.view[2].w);
    return -(cam.view[0].xyz * t.x + cam.view[1].xyz * t.y + cam.view[2].xyz * t.z);
}
// (nearer is more, 1 at kNear: nothing is lost far off. What is nearer, or behind the camera, is past the near plane, and the GPU cuts a shape there. So a corner is never put
// anywhere else: moved out of the picture alone, it drew its shape's surface right across it, whenever a part of a prop was behind the camera)
void place(vec4 c, float dist) {
    v_dist = dist;
    gl_Position = vec4(c.xy, kNear, c.w);
}
void nothing() {
    v_color = vec4(0.0), v_uv = vec3(0.0), v_dist = 0.0;
    gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
}
// How bright what is not lit of itself is: the game's picture as it is, dark at night. Out of doors and by day, 1
float lit() { return light.y > 0.0 ? clamp(pow(max(light.x, 1e-4) / 0.16, 0.7), 0.28, 1.0) : 1.0; }   // (y: 0 until a picture was measured)

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void prop() {
    const uvec4 v = vertices[gl_VertexIndex];
    const Instance it = instances[gl_InstanceIndex];
    const vec4 p = vec4(vec3(v.x & 0xffffu, v.x >> 16, v.y & 0xffffu) / 65535.0, 1.0);
    const vec3 w = vec3(dot(it.r0, p), dot(it.r1, p), dot(it.r2, p));
    const vec2 o = unpackSnorm2x16(v.z);
    vec3 n = vec3(o, 1.0 - abs(o.x) - abs(o.y));
    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    v_normal = vec3(dot(it.r0.xyz, n), dot(it.r1.xyz, n), dot(it.r2.xyz, n));
    const vec4 m = materials[v.y >> 16];
    v_uv = vec3(unpackSnorm2x16(v.w) * (32767.0 / 2048.0), m.w);
    // (its own colours near, its map's far off, and a third of itself there: the mod's props/hang.ts. The camera is some way behind Link)
    const float past = max(0.0, length(eye().xz - vec2(it.r0.w, it.r2.w)) - 4.0 - it.ramp.x);
    const float far = clamp(past / (it.ramp.y - it.ramp.x), 0.0, 1.0), faint = clamp(past / (90.0 - it.ramp.x), 0.0, 1.0);
    v_color = vec4(m.rgb * linear(mix(vec3(1.0), it.tint.rgb, far)) * lit(), 1.0 - 0.65 * faint);
    const vec4 c = project(w);
    place(c, c.w);
}

void cord() {
    const vec2 q = kCorners[gl_VertexIndex % 6];
    const int i = gl_VertexIndex / 6 * 2;
    vec4 a = project(points[i].xyz), b = project(points[i + 1].xyz);
    if (a.w < kNear && b.w < kNear) { nothing(); return; }
    if (a.w < kNear) a = mix(a, b, (kNear - a.w) / (b.w - a.w));
    else if (b.w < kNear) b = mix(b, a, (kNear - b.w) / (a.w - b.w));
    vec2 d = (b.xy / b.w - a.xy / a.w) * pc.size.xy * 0.5;
    const float len = length(d);
    d = len > 1e-4 ? d / len : vec2(1.0, 0.0);
    const vec4 c = q.x < 0.0 ? a : b;
    // (6 mm thick, and never under a pixel of 1080 lines: thinner than that it is fainter)
    const float real = 0.006 * cam.proj[1].y / c.w * pc.size.y * 0.5, least = pc.weather.w;
    const float width = max(real, least);
    const vec2 off = (vec2(-d.y, d.x) * q.y + d * q.x) * width * 0.5;
    v_color = vec4(linear(vec3(0.094, 0.133, 0.102)) * lit(), clamp(real / least + 0.35, 0.0, 1.0) * clamp((120.0 - c.w) / 30.0, 0.0, 1.0));
    v_uv = vec3(0.0);
    place(c + vec4(off / (pc.size.xy * 0.5) * c.w, 0.0, 0.0), c.w);
}

void bulb() {
    const vec2 q = kCorners[gl_VertexIndex % 6];
    const vec4 at = points[gl_VertexIndex / 6];
    const vec3 colours[5] = vec3[5](vec3(1.0, 0.165, 0.165), vec3(0.165, 1.0, 0.29), vec3(1.0, 0.753, 0.165), vec3(0.165, 0.478, 1.0), vec3(1.0, 0.478, 0.102));
    const vec4 c = project(at.xyz);
    if (c.w < kNear || c.w > 120.0) { nothing(); return; }
    v_color = vec4(linear(colours[int(at.w) % 5]), clamp((120.0 - c.w) / 25.0, 0.0, 1.0));
    v_uv = vec3(q * 1.5, 3.0);   // (the bulb's picture is the middle third of the card, -0.5 to 0.5: its glow goes on round it)
    place(c + vec4(q * 0.24 * vec2(cam.proj[0].x, cam.proj[1].y), 0.0, 0.0), c.w);
}

uvec3 hashed(uvec3 v) {   // (pcg3d)
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z, v.y += v.z * v.x, v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z, v.y += v.z * v.x, v.z += v.x * v.y;
    return v;
}
vec3 random(uint i, uint k) { return vec3(hashed(uvec3(i, k, 77u)) >> 8) / 16777216.0; }

// How deep in one of the map's rooms a place is, 0 out of them all to 1; with the camera in a room, all above that room is in it too
float roomed(vec3 p, vec3 e) {
    float most = 0.0;
    for (uint i = 0u; i < pc.rooms.x; i++) {
        const Room r = rooms[i];
        const vec2 d = p.xz - r.a.xy, de = e.xz - r.a.xy;
        const vec2 q = vec2(abs(d.x * r.b.x + d.y * r.b.y), -d.x * r.b.y + d.y * r.b.x);
        const vec2 qe = vec2(abs(de.x * r.b.x + de.y * r.b.y), -de.x * r.b.y + de.y * r.b.x);
        float into = min(r.a.z + 0.3 - q.x, r.a.w + 0.3 - abs(q.y));
        bool in_it = min(r.a.z + 0.3 - qe.x, r.a.w + 0.3 - abs(qe.y)) > 0.0;
        if (r.c.y != 0.0) {   // (its way in)
            const float along = q.y * sign(r.c.y), along_e = qe.y * sign(r.c.y), end = r.a.w + abs(r.c.y) + 0.3;
            into = max(into, min(r.c.z + 0.3 - q.x, min(along, end - along)));
            in_it = in_it || min(r.c.z + 0.3 - qe.x, min(along_e, end - along_e)) > 0.0;
        }
        const float top = in_it && e.y > r.b.z - 0.3 && e.y < r.c.x ? 1e6 : r.b.w;
        most = max(most, min(into, min(p.y - r.b.z + 0.3, top - p.y)));
    }
    return clamp(most / 0.35, 0.0, 1.0);
}

void flake() {
    const uint i = uint(gl_VertexIndex) / 6u;
    const vec2 q = kCorners[gl_VertexIndex % 6];
    const float there = clamp(pc.weather.y * pc.weather.z - float(i), 0.0, 1.0);
    if (there <= 0.0) { nothing(); return; }
    const float t = pc.weather.x;
    const vec3 a = random(i, 0u), b = random(i, 1u), d = random(i, 2u);
    const float fall = 0.7 + 1.1 * b.x, sway = 0.15 + 0.35 * b.y, rate = 0.5 + 1.2 * b.z, phase = 6.283 * d.x;
    // (each falls and drifts on its own way through the world, and the box round the camera shows the part of it that is there:
    // the flakes do not follow the camera)
    vec3 way = a * kBox + vec3(0.9 * t, -fall * t, 0.4 * t);
    way.x -= cos(phase + t * rate) * sway / rate;
    way.z += sin(phase * 1.7 + t * rate * 0.8) * sway * 0.75 / rate;
    const vec3 e = eye(), middle = e + vec3(0.0, kUp, 0.0);
    const vec3 rel = (fract((way - middle) / kBox) - 0.5) * kBox;
    const vec3 p = middle + rel;
    const vec3 left = clamp((kBox * 0.5 - abs(rel)) / kEdge, 0.0, 1.0);
    const float near = clamp((length(p - e) - 1.6) / 1.4, 0.0, 1.0);
    float seen = there * left.x * left.y * left.z * near * (0.75 + 0.25 * d.y) * (0.35 + 0.65 * pc.weather.y);
    const vec4 c = project(p);
    if (seen <= 0.004 || c.w < kNear) { nothing(); return; }
    seen *= 1.0 - roomed(p, e);
    if (seen <= 0.004) { nothing(); return; }
    v_color = vec4(linear(vec3(0.902, 0.933, 0.984)) * lit(), seen);
    v_uv = vec3(q * 0.5, float(i % 3u));
    place(c + vec4(q * (0.03 + 0.045 * d.z) * vec2(cam.proj[0].x, cam.proj[1].y), 0.0, 0.0), c.w);
}

void main() {
    v_normal = vec3(0.0, 1.0, 0.0);
    v_scene = vec4(vec2(-cam.proj[0].z, cam.proj[1].z) * 0.5 * pc.size.zw, (1.0 - cam.proj[2].z) * 0.5, cam.proj[2].w * 0.5);
    if (KIND == 0) prop();
    else if (KIND == 1) cord();
    else if (KIND == 2) bulb();
    else flake();
}
