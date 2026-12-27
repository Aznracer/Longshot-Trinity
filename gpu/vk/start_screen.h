// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.0.0) The screen while the shaders are prepared and the game starts, as the title's own background (ps5/sce_sys/pic0.dds): the red knot, the words under it, the dark
// red glow behind. The console shows that picture while the title is launched, so the first frame here is the same one; then the picture draws up and makes room for what is going on, with
// the bar as a tube of the knot's own light. vk_menu.cpp draw_startup draws it on the console; tests/test_start_screen.py draws it here, and compares the first frame with the picture.
//
// ps5/tools/start_art.py cut the knot and the words out of the picture (ps5/art/start_art.rgba.zst, with these kStops): the gradient is drawn at run time, so it has no steps at any size.
#pragma once
#include <algorithm>
#include <cmath>

#include "vk_progress.h"
#include "vk_ui.h"

namespace mkwvk::ui::start_screen {

struct Stop { float at, r, g, b; };   // (the distance from the glow's middle in heights of the screen; the colour, of 255)
inline constexpr Stop kStops[] = {{0, 34, 9, 12},      {0.23f, 30, 8, 12},  {0.343f, 26, 8, 11},    {0.389f, 24, 7.5f, 10.5f}, {0.509f, 19, 6, 9},
                                  {0.579f, 16, 5, 8},  {0.648f, 14, 4.7f, 7.2f}, {0.787f, 12, 4, 6.3f}, {0.926f, 10, 3, 5.2f},  {1.08f, 8, 2, 5}};
/// The picture, in its own 3840 x 2160: the middle of the glow, the art's box, the knot's top and the words' bottom
inline constexpr float kPicture = 2160, kGlowY = 900, kArtX0 = 1060, kArtY0 = 100, kArtX1 = 2780, kArtY1 = 1960, kTop = 190, kBottom = 1872, kWide = 1500;
inline constexpr ImU32 kCream = rgba(243, 233, 226), kPale = rgba(214, 194, 188), kFaint = rgba(166, 140, 138), kRed = rgba(236, 52, 56), kTube = rgba(208, 22, 32);

/// What changes from frame to frame: how large the picture is (1: as the console's own) and how much of the words under it shows
struct State { float size = 1, words = 0, time = 0; };

inline int lines_of(const std::string& t) { return t.empty() ? 0 : 1 + (int)std::count(t.begin(), t.end(), '\n'); }
/// How high the words and the bar are, in pixels (k: pixels a point of theirs)
inline float height_of(const StartupView& v, float k) {
    if (v.title.empty()) return 0;
    float y = 34 * k;
    if (!v.step.empty()) y += 24 * k;
    if (v.fraction >= 0) y += 58 * k;
    else if (!v.left.empty()) y += 26 * k;
    if (const int n = lines_of(v.hint)) y += 10 * k + 23 * k * n;
    return y;
}
/// The picture's size that leaves room for them: never over 1, and not so small that the knot is lost
inline float size_for(float w, float h, float words) {
    const float u = h / 720, art = (kBottom - kTop) / kPicture * h, wide = kWide / kPicture * h;
    const float fit = words > 0 ? (h - (40 + 30 + 46) * u - words) / art : 1;
    return std::clamp(std::min(fit, 0.96f * w / wide), 0.3f, 1.0f);
}

inline ImU32 colour(float r, float g, float b, float a = 255) { return rgba((int)(r + 0.5f), (int)(g + 0.5f), (int)(b + 0.5f), (int)(a + 0.5f)); }
/// Rings of a colour each round a middle, blended between them
template <class Ring>
void rings(ImDrawList* d, ImVec2 mid, int count, Ring ring) {
    constexpr int kSides = 96;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    d->PrimReserve((count - 1) * kSides * 6, count * kSides);
    const unsigned first = d->_VtxCurrentIdx;
    for (int i = 0; i < count; i++) {
        float radius;
        ImU32 col;
        ring(i, radius, col);
        for (int k = 0; k < kSides; k++) {
            const float a = 6.2831853f * (float)k / kSides;
            d->PrimWriteVtx(ImVec2(mid.x + radius * std::cos(a), mid.y + radius * std::sin(a)), uv, col);
        }
    }
    for (int i = 0; i + 1 < count; i++)
        for (int k = 0; k < kSides; k++) {
            const unsigned a = first + (unsigned)(i * kSides + k), b = first + (unsigned)(i * kSides + (k + 1) % kSides), c = a + kSides, e = b + kSides;
            for (const unsigned x : {a, c, e, a, e, b}) d->PrimWriteIdx((ImDrawIdx)x);
        }
}

/// The bar: a dark tube, lit in the knot's red as far as it is done, the light line along it as the knot has, a gleam now and then so that it is seen to be at work
inline void bar(Ctx& c, float x0, float x1, float y0, float h, float done, float time, float show) {
    const float r = h * 0.5f, k = h / 13;
    ImDrawList* d = c.d;
    d->AddRectFilled(ImVec2(x0 - 3 * k, y0 - 3 * k), ImVec2(x1 + 3 * k, y0 + h + 3 * k), rgba(5, 1, 2, (int)(190 * show)), r + 3 * k);
    d->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + h), alpha(rgba(44, 10, 15), show), r);
    d->AddRect(ImVec2(x0, y0), ImVec2(x1, y0 + h), alpha(rgba(120, 30, 38), 0.8f * show), r, 0, std::max(1.0f, k));
    const float x = x0 + h + (x1 - x0 - h) * std::clamp(done, 0.0f, 1.0f);   // (never less than a round drop of light)
    if (done <= 0) return;
    for (int i = 7; i >= 1; i--) d->AddRectFilled(ImVec2(x0 - i * 1.6f * k, y0 - i * 1.6f * k), ImVec2(x + i * 1.6f * k, y0 + h + i * 1.6f * k), rgba(255, 34, 44, (int)(9 * show)), r + i * 1.6f * k);
    d->AddRectFilled(ImVec2(x0, y0), ImVec2(x, y0 + h), alpha(kTube, show), r);
    const int rows = std::max(4, (int)h - 2);
    for (int i = 0; i < rows; i++) {   // (its roundness: lighter above the middle, dark towards the edges, as the knot's)
        const float t = ((float)i + 0.5f) / rows, off = (t - 0.36f) / (t < 0.36f ? 0.36f : 0.64f), lit = 1 - off * off;
        const float yy = y0 + 1 + (h - 2) * i / rows, yn = y0 + 1 + (h - 2) * (i + 1) / rows, dy = std::fabs((yy + yn) * 0.5f - (y0 + r)), in = r - std::sqrt(std::max(0.0f, r * r - dy * dy)) + 1;
        if (x - in > x0 + in) d->AddRectFilled(ImVec2(x0 + in, yy), ImVec2(x - in, yn), alpha(colour(104 + 148 * lit, 6 + 46 * lit, 14 + 40 * lit), show));
    }
    const float ly = y0 + h * 0.33f, lh = std::max(1.0f, h * 0.075f), a = x0 + r, b = x - r;
    if (b > a) {
        d->AddRectFilled(ImVec2(a, ly - lh * 2), ImVec2(b, ly + lh * 2), alpha(rgba(255, 130, 120), 0.5f * show), lh * 2);
        d->AddRectFilled(ImVec2(a, ly - lh), ImVec2(b, ly + lh), alpha(rgba(255, 232, 224), show), lh);
        const float span = 70 * k, at = a + (b - a + 2 * span) * std::fmod(time / 2.6f, 1.0f) - span;
        d->PushClipRect(ImVec2(a, y0 + 1), ImVec2(b, y0 + h - 1), true);
        const ImU32 none = rgba(255, 220, 210, 0), some = rgba(255, 220, 210, (int)(96 * show));
        d->AddRectFilledMultiColor(ImVec2(at - span, y0), ImVec2(at, y0 + h), none, some, some, none);
        d->AddRectFilledMultiColor(ImVec2(at, y0), ImVec2(at + span, y0 + h), some, none, none, some);
        d->PopClipRect();
    }
}

/// One frame. art: the knot and the words (start_art), drawn over the gradient. dt: seconds since the last one
inline void draw(Ctx& c, const StartupView& v, ImTextureRef art, State& st, float dt) {
    const float w = c.w, h = c.h, u = h / 720, cx = w * 0.5f, k = c.s * 0.86f;
    const float words = height_of(v, k), target = size_for(w, h, words);
    dt = std::clamp(dt, 0.0f, 0.1f), st.time += dt;
    st.size += (target - st.size) * (1 - std::exp(-dt * 5));
    if (std::fabs(target - st.size) < 0.0005f) st.size = target;
    const bool room = words > 0 && st.size < target + 0.02f;   // (the words come once there is room for them)
    st.words = std::clamp(st.words + (room ? dt : -dt) * 4, 0.0f, 1.0f);

    // (a point of the picture on the screen: the knot's top goes from where it is to 40 points as the picture gets smaller, so that nothing jumps)
    const float p = h / kPicture * st.size, top = (40 + (kTop / 3 - 40) * std::clamp((st.size - 0.5f) / 0.5f, 0.0f, 1.0f)) * u;
    const auto at = [&](float px, float py) { return ImVec2(cx + (px - 1920) * p, top + (py - kTop) * p); };
    const ImVec2 mid = at(1920, kGlowY);
    constexpr int kCount = (int)(sizeof kStops / sizeof *kStops);
    c.d->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), colour(kStops[kCount - 1].r, kStops[kCount - 1].g, kStops[kCount - 1].b));
    rings(c.d, mid, kCount, [&](int i, float& radius, ImU32& col) { radius = kStops[i].at * h, col = colour(kStops[i].r, kStops[i].g, kStops[i].b); });
    // (the glow breathes, once the console's picture has become this one)
    const float breath = std::min(1.0f, st.time / 3) * (0.5f - 0.5f * std::cos(st.time * 1.3f));
    rings(c.d, mid, 5, [&](int i, float& radius, ImU32& col) { radius = 1000 * p * i / 4, col = colour(214, 20, 32, 30 * breath * (1 - i / 4.0f) * (1 - i / 4.0f)); });
    c.d->AddImage(art, at(kArtX0, kArtY0), at(kArtX1, kArtY1));

    if (st.words > 0 && words > 0) {
        const float show = st.words * st.words * (3 - 2 * st.words);
        float y = at(0, kBottom).y + 30 * u + (1 - show) * 10 * u;
        if (!v.step.empty()) {   // ("STEP 2 OF 2" as "Step 2 of 2")
            std::string step = v.step;
            for (size_t i = 1; i < step.size(); i++) step[i] = (char)tolower((unsigned char)step[i]);
            text_centre(c, c.f.body, 15 * k, ImVec2(cx, y), alpha(kRed, show), step.c_str());
            y += 24 * k;
        }
        text_centre(c, c.f.heading, 25 * k, ImVec2(cx, y), alpha(kCream, show), v.title.c_str());
        y += 34 * k;
        const float px = 16.5f * k, x0 = cx - 280 * k, x1 = cx + 280 * k;
        if (v.fraction >= 0) {
            bar(c, x0, x1, y + 8 * k, 13 * k, (float)v.fraction, st.time, show);
            y += 32 * k;
            text(c, c.f.body, px, ImVec2(x0, y), alpha(kPale, show), v.left.c_str());
            text_centre(c, c.f.strong, 17 * k, ImVec2(cx, y), alpha(kCream, show), v.pct.c_str());
            if (!v.right.empty()) text(c, c.f.body, px, ImVec2(x1 - size_of(c.f.body, px, v.right.c_str()).x, y), alpha(kPale, show), v.right.c_str());
            y += 26 * k;
        } else if (!v.left.empty()) {
            text_centre(c, c.f.body, px, ImVec2(cx, y), alpha(kPale, show), v.left.c_str());
            y += 26 * k;
        }
        y += 10 * k;
        for (size_t from = 0; from < v.hint.size();) {   // (one line or several, each centred: '\n' between them)
            const size_t nl = std::min(v.hint.find('\n', from), v.hint.size());
            text_centre(c, c.f.body, 15.5f * k, ImVec2(cx, y), alpha(kFaint, show), v.hint.substr(from, nl - from).c_str());
            y += 23 * k, from = nl + 1;
        }
    }
    const float vpx = 13 * k, vx = w - c.safe - 14 * u - size_of(c.f.body, vpx, v.version.c_str()).x, vy = h - c.safe - 14 * u - vpx;
    text(c, c.f.body, vpx, ImVec2(vx, vy), alpha(kFaint, 0.85f * std::min(1.0f, st.time)), v.version.c_str());
}

}   // namespace mkwvk::ui::start_screen
