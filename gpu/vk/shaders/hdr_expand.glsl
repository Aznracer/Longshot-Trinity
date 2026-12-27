// (Longshot Trinity v1.5.0) The SDR picture expanded to HDR10 for a shader that has the colour already (fg_scale.comp's FG_SCALE_HDR): hdr_encode.comp's own
// words for its mode 0, Expanded, at exposure 1 and without the colour vision correction. tests/test_present_one.py holds the two alike. The includer has pc.white,
// pc.peak, pc.knee and pc.contrast
const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
const vec3 Y2020 = vec3(0.2627, 0.6780, 0.0593);
vec3 srgb_to_linear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045)));
}
vec3 pq(vec3 nits) {
    const vec3 l = pow(clamp(nits / 10000.0, 0.0, 1.0), vec3(m1));
    return pow((c1 + c2 * l) / (1.0 + c3 * l), vec3(m2));
}
float grade(float y) { return pow(max(y / 0.18, 0.0), pc.contrast) * 0.18; }
float shoulder(float x, float m, float p) {
    const float k = min(1.0, 0.5 * min(m, p));
    const float s = (m - k) / (p - k);   // (its slope at k in t: above 1 it compresses, below 1 it expands)
    if (x <= k || abs(s - 1.0) < 1e-4) return x;
    const float t = (x - k) / (m - k);
    if (t >= 1.0) return p + (x - m);    // (past the picture's top: rising still; Expanded's peak limit after it)
    const float b = 1.0 / (s - 1.0);     // (s > 1: b > 0; s < 1: b < -1, so t + b is never 0 for t < 1)
    return k + (p - k) * t * (1.0 + b) / (t + b);
}
vec3 hdr_expanded(vec3 c) {
    const vec3 lin = srgb_to_linear(clamp(c, 0.0, 1.0));
    const float light = dot(lin, vec3(0.2126, 0.7152, 0.0722));
    const float over = clamp((light - pc.knee) / max(1.0 - pc.knee, 1e-3), 0.0, 1.0);
    const float gain = 1.0 + (pc.peak / pc.white - 1.0) * over * over;
    const mat3 to2020 = mat3(0.6274, 0.0691, 0.0164, 0.3293, 0.9195, 0.0880, 0.0433, 0.0114, 0.8956);
    vec3 nits = max(to2020 * lin, vec3(0.0)) * pc.white * gain;
    const float y = dot(nits, Y2020) / pc.white;
    if (y > 1e-6 && pc.contrast != 1.0) {
        const float top = pc.peak / pc.white;
        nits *= shoulder(grade(y), grade(top), top) / y;
    }
    const float yn = dot(nits, Y2020);
    if (yn > pc.peak) nits *= pc.peak / yn;
    return pq(max(nits, vec3(0.0)));
}
