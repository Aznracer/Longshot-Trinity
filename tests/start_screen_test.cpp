// tests/test_start_screen.py's: gpu/vk/start_screen.h drawn as it is, with Dear ImGui and the bundled fonts, into a picture by a small rasterizer of its own (no GPU).
//   start_screen_test <repo> <out folder> <width> <height> <menu size 1-3>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "start_screen.h"
#include "imgui_internal.h"
#include "zstd.h"

namespace mkwvk::i18n { const char* tr(const char* s) { return s; } }
using namespace mkwvk;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static std::vector<unsigned char> file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
struct Canvas {
    int w, h;
    std::vector<float> px;   // (r, g, b of 255)
    Canvas(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_ * 3) {}
    void triangle(const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& c, const ImVec4& clip, ImTextureData* tex) {
        const double area = (double)(b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (double)(b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
        if (area == 0) return;
        const int x0 = std::max({0, (int)clip.x, (int)std::floor(std::min({a.pos.x, b.pos.x, c.pos.x}))}), x1 = std::min({w, (int)clip.z, (int)std::ceil(std::max({a.pos.x, b.pos.x, c.pos.x})) + 1});
        const int y0 = std::max({0, (int)clip.y, (int)std::floor(std::min({a.pos.y, b.pos.y, c.pos.y}))}), y1 = std::min({h, (int)clip.w, (int)std::ceil(std::max({a.pos.y, b.pos.y, c.pos.y})) + 1});
        const ImVec2* p[3] = {&a.pos, &b.pos, &c.pos};
        const auto edge = [&](int i, int j, double x, double y) { return ((double)(p[j]->x - p[i]->x) * (y - p[i]->y) - (double)(p[j]->y - p[i]->y) * (x - p[i]->x)) / area; };
        // (a pixel on an edge two triangles share is one's alone, as a GPU has it)
        const auto mine = [&](int i, int j, double e) { const double dx = (p[j]->x - p[i]->x) * (area > 0 ? 1 : -1), dy = (p[j]->y - p[i]->y) * (area > 0 ? 1 : -1); return e > 0 || (e == 0 && (dy < 0 || (dy == 0 && dx > 0))); };
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                const double u0 = edge(1, 2, x + 0.5, y + 0.5), u1 = edge(2, 0, x + 0.5, y + 0.5), u2 = edge(0, 1, x + 0.5, y + 0.5);
                if (!mine(1, 2, u0) || !mine(2, 0, u1) || !mine(0, 1, u2)) continue;
                double col[4], uv[2] = {a.uv.x * u0 + b.uv.x * u1 + c.uv.x * u2, a.uv.y * u0 + b.uv.y * u1 + c.uv.y * u2};
                for (int i = 0; i < 4; i++) col[i] = (a.col >> 8 * i & 255) * u0 + (b.col >> 8 * i & 255) * u1 + (c.col >> 8 * i & 255) * u2;
                const double fx = uv[0] * tex->Width - 0.5, fy = uv[1] * tex->Height - 0.5;
                const int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
                double t[4] = {};
                for (int k = 0; k < 4; k++) {
                    const int sx = std::clamp(ix + (k & 1), 0, tex->Width - 1), sy = std::clamp(iy + (k >> 1), 0, tex->Height - 1);
                    const double f = ((k & 1) ? fx - ix : 1 - (fx - ix)) * ((k >> 1) ? fy - iy : 1 - (fy - iy));
                    const unsigned char* s = (const unsigned char*)tex->GetPixelsAt(sx, sy);
                    for (int i = 0; i < 4; i++) t[i] += f * (tex->BytesPerPixel == 4 ? s[i] : i == 3 ? s[0] : 255);
                }
                const double al = col[3] / 255 * t[3] / 255;
                float* out = &px[((size_t)y * w + x) * 3];
                for (int i = 0; i < 3; i++) out[i] = (float)(out[i] * (1 - al) + col[i] * t[i] / 255 * al);
            }
    }
    void draw(ImDrawData* dd) {
        for (ImDrawList* l : dd->CmdLists)
            for (const ImDrawCmd& cmd : l->CmdBuffer) {
                ImTextureData* tex = cmd.TexRef._TexData;
                CHECK(tex && tex->Pixels);
                for (unsigned i = 0; i < cmd.ElemCount; i += 3) {
                    const ImDrawIdx* x = &l->IdxBuffer[(int)(cmd.IdxOffset + i)];
                    const ImDrawVert* v = l->VtxBuffer.Data + cmd.VtxOffset;
                    triangle(v[x[0]], v[x[1]], v[x[2]], cmd.ClipRect, tex);
                }
            }
    }
    void save(const std::string& path) const {
        std::ofstream f(path, std::ios::binary);
        f << "P6\n" << w << " " << h << "\n255\n";
        for (const float v : px) f.put((char)(unsigned char)std::clamp(v + 0.5f, 0.0f, 255.0f));
    }
};

int main(int argc, char** argv) {
    CHECK(argc == 6);
    const std::string root = argv[1], out = argv[2];
    const int w = atoi(argv[3]), h = atoi(argv[4]), menu = atoi(argv[5]);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr, io.DisplaySize = ImVec2((float)w, (float)h), io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->TexDesiredFormat = ImTextureFormat_RGBA32;
    ui::Fonts fonts;
    const std::string dir = root + "/third_party/fonts/libertinus/";
    fonts.body = io.Fonts->AddFontFromFileTTF((dir + "LibertinusSans-Regular.ttf").c_str(), 18);
    fonts.strong = io.Fonts->AddFontFromFileTTF((dir + "LibertinusSans-Bold.ttf").c_str(), 18);
    fonts.heading = io.Fonts->AddFontFromFileTTF((dir + "LibertinusSerif-Semibold.ttf").c_str(), 18);
    CHECK(fonts.body && fonts.strong && fonts.heading);
    const auto packed = file(root + "/ps5/art/start_art.rgba.zst");
    std::vector<unsigned char> raw(ZSTD_getFrameContentSize(packed.data(), packed.size()));
    CHECK(ZSTD_decompress(raw.data(), raw.size(), packed.data(), packed.size()) == raw.size());
    uint32_t aw, ah;
    memcpy(&aw, raw.data(), 4), memcpy(&ah, raw.data() + 4, 4);
    CHECK(raw.size() == 8 + (size_t)aw * ah * 4);
    ImTextureData art;
    art.Create(ImTextureFormat_RGBA32, (int)aw, (int)ah);
    memcpy(art.GetPixels(), raw.data() + 8, raw.size() - 8);

    ui::start_screen::State state;
    const auto show = [&](const char* name, const StartupView& view, double seconds, float dt) {
        ImDrawData* dd = nullptr;
        for (double t = 0, n = 0; n == 0 || t < seconds; t += dt, n++) {
            io.DeltaTime = std::max(dt, 0.001f);
            ImGui::NewFrame();
            ui::Ctx c{ImGui::GetForegroundDrawList(), fonts, 1, (float)w, (float)h, 0, false};
            c.s = ui::unit((float)h, menu, &c.safe);
            ui::set_theme(ui::kModernDark);
            ui::start_screen::draw(c, view, art.GetTexRef(), state, dt);
            ImGui::Render();
            dd = ImGui::GetDrawData();
            for (ImTextureData* x : *dd->Textures) if (x->Status != ImTextureStatus_OK && x->Status != ImTextureStatus_Destroyed) x->SetTexID((ImTextureID)1), x->SetStatus(ImTextureStatus_OK);
        }
        // (everything on the screen, but the gradient and the lights: every letter)
        const float words = ui::start_screen::height_of(view, (float)h / 720 * (menu == 1 ? 0.78f : menu == 3 ? 1.2f : 0.9f) * 0.86f);
        CHECK(state.size <= 1 && state.size >= 0.3f && (seconds < 2 || state.words == (words > 0 ? 1.0f : 0.0f)));
        Canvas canvas(w, h);
        canvas.draw(dd);
        canvas.save(out + "/" + name + ".ppm");
        std::printf("%s: size %.3f, words %.2f, %d vertices\n", name, state.size, state.words, dd->TotalVtxCount);
        return state.size;
    };
    StartupView v;
    v.version = "v1.0.0";
    const float first = show("first", v, 0, 0);
    CHECK(first == 1);   // (as the console's own picture)
    v.title = "Loading pipelines", v.fraction = 0.42, v.pct = "42%", v.left = "7,412 / 17,650 pipelines", v.right = "about 6 s left";
    const float warm = show("warm", v, 3, 1 / 30.0f);
    v.title = "Getting the game ready for your console", v.step = "STEP 1 OF 2", v.fraction = 0.63, v.pct = "63%", v.left = "24,450 / 38,809 shaders", v.right = "about 21 min left";
    v.hint = "Longshot is preparing the game's graphics. This happens once, after an install or an update.\n"
             "Done now, the game doesn't have to stop and build them while you play, which uses up memory\n"
             "and can crash it in big areas like Castle Town. The game may restart a few times to free memory\n"
             "and goes on from where it was; when it is done, it starts by itself.\n"
             "You can close it at any time: what is ready is kept.";
    const float build = show("build", v, 3, 1 / 30.0f);
    v.fraction = 0.004, v.pct = "0%", v.right = "";
    show("begins", v, 0.3, 1 / 30.0f);
    v = {}, v.version = "v1.0.0", v.title = "Starting the game";
    const float start = show("start", v, 3, 1 / 30.0f);
    CHECK(build < warm && warm < start && start <= 1 && build > 0.45f);
    std::printf("ok\n");
    return 0;
}
