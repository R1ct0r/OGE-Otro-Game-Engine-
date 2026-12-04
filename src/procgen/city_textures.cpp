// Every texture of the city, painted by code: streets, walls, facades, shop fronts, signs and posters.

#include "procgen/city_assets.hpp"

#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace oge {

using namespace procgen;

namespace {

constexpr int N = kCityTextureSize;
constexpr float kN = static_cast<float>(N);
using V3 = glm::vec3;

struct Image {
    std::vector<glm::vec4> px;
    uint32_t seed;
    Rng rng;
    explicit Image(uint32_t s) : px(static_cast<size_t>(N * N), glm::vec4(1.0f)), seed(s), rng(Hash(static_cast<int32_t>(s), 5, 91u)) {}

    glm::vec4& At(int x, int y) { return px[static_cast<size_t>((y & (N - 1)) * N + (x & (N - 1)))]; }

    template <typename F>
    void Each(F&& f) {
        for (int y = 0; y < N; ++y) {
            for (int x = 0; x < N; ++x) f(At(x, y), static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
        }
    }
    /// Seamless noise: cells per side must be whole.
    float Tile(float x, float y, int cells, uint32_t s) const {
        const float c = static_cast<float>(cells), u = x / kN * c, v = y / kN * c;
        const int iu = static_cast<int>(std::floor(u)), iv = static_cast<int>(std::floor(v));
        auto h = [&](int a, int b) { return Hash01(((a % cells) + cells) % cells, ((b % cells) + cells) % cells, seed * 31u + s); };
        const float fu = Smooth(0, 1, u - static_cast<float>(iu)), fv = Smooth(0, 1, v - static_cast<float>(iv));
        return Lerp(Lerp(h(iu, iv), h(iu + 1, iv), fu), Lerp(h(iu, iv + 1), h(iu + 1, iv + 1), fu), fv);
    }
    float Dirt(float x, float y, uint32_t s) const { return 0.5f * Tile(x, y, 6, s) + 0.3f * Tile(x, y, 17, s + 1) + 0.2f * Tile(x, y, 53, s + 2); }

    void Fill(const V3& c, float dirt = 0.12f, float grain = 0.04f) {
        Each([&](glm::vec4& p, float x, float y) {
            const float k = 1.0f + (Dirt(x, y, 3) - 0.5f) * 2.0f * dirt + (Hash01(static_cast<int>(x), static_cast<int>(y), seed + 7u) - 0.5f) * 2.0f * grain;
            p = glm::vec4(c * k, 1.0f);
        });
    }
    /// Colour < 0 keeps what is below. alpha < 0 keeps the alpha.
    void Rect(float x0, float y0, float x1, float y1, const V3& c, float alpha = 1.0f, float opacity = 1.0f) {
        for (int y = static_cast<int>(std::floor(y0)); y < static_cast<int>(std::ceil(y1)); ++y) {
            for (int x = static_cast<int>(std::floor(x0)); x < static_cast<int>(std::ceil(x1)); ++x) {
                glm::vec4& p = At(x, y);
                p = glm::vec4(glm::mix(V3(p), c, opacity), alpha < 0.0f ? p.a : alpha);
            }
        }
    }
    void Shade(float x0, float y0, float x1, float y1, float k) {
        for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y) {
            for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) At(x, y) = glm::vec4(V3(At(x, y)) * k, At(x, y).a);
        }
    }
    /// Raised (or sunken) frame.
    void Bevel(float x0, float y0, float x1, float y1, float w, float light, float dark) {
        Shade(x0, y0, x1, y0 + w, light);
        Shade(x0, y0, x0 + w, y1, 0.5f * (light + 1.0f));
        Shade(x0, y1 - w, x1, y1, dark);
        Shade(x1 - w, y0, x1, y1, 0.5f * (dark + 1.0f));
    }
    /// Pane with a painted reflection. Its alpha marks the glass for the shader.
    void Glass(float x0, float y0, float x1, float y1, const V3& c = {0.16f, 0.22f, 0.28f}) {
        for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y) {
            for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) {
                const float u = (static_cast<float>(x) - x0) / (x1 - x0), v = (static_cast<float>(y) - y0) / (y1 - y0);
                const float streak = Smooth(0.0f, 0.06f, std::abs(u + v * 0.55f - 0.75f) - 0.10f);
                At(x, y) = glm::vec4(c * (1.35f - 0.6f * v) * (1.25f - 0.25f * streak), 0.5f);
            }
        }
    }
    void Line(glm::vec2 a, glm::vec2 b, float w, const V3& c, float alpha = -1.0f, float opacity = 1.0f) {
        const glm::vec2 lo = glm::min(a, b) - w - 1.0f, hi = glm::max(a, b) + w + 1.0f;
        for (int y = static_cast<int>(lo.y); y <= static_cast<int>(hi.y); ++y) {
            for (int x = static_cast<int>(lo.x); x <= static_cast<int>(hi.x); ++x) {
                const glm::vec2 q(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                const float t = Saturate(glm::dot(q - a, b - a) / std::max(glm::dot(b - a, b - a), 1e-4f));
                const float k = Saturate(w - glm::length(q - a - (b - a) * t) + 0.5f) * opacity;
                if (k <= 0.0f) continue;
                glm::vec4& p = At(x, y);
                p = glm::vec4(glm::mix(V3(p), c, k), alpha < 0.0f ? p.a : Lerp(p.a, alpha, k));
            }
        }
    }
};

// ------------------------------------------------------------------------------------------------------------- Letters

/// Strokes on a 4 x 6 grid: "xy" points, '/' lifts the brush.
const char* Glyph(char c) {
    switch (c) {
    case 'A': return "062046/1434"; case 'B': return "0600304142330333/33444536060"; case 'C': return "4130100105163645"; case 'D': return "060020424426060";
    case 'E': return "40000646/0333"; case 'F': return "400006/0333"; case 'G': return "41301001051636454323"; case 'H': return "0006/4046/0343";
    case 'I': return "2026"; case 'J': return "4045361605"; case 'K': return "0006/400346"; case 'L': return "000646"; case 'M': return "0600234046";
    case 'N': return "06004640"; case 'O': return "103041453616050110"; case 'P': return "06003041423303"; case 'Q': return "103041453616050110/3446";
    case 'R': return "06003041423303/2346"; case 'S': return "413010010213334445361605"; case 'T': return "0040/2026"; case 'U': return "000516364540";
    case 'V': return "002640"; case 'W': return "0016233640"; case 'X': return "0046/4006"; case 'Y': return "002340/2326"; case 'Z': return "00400646";
    case '0': return "103041453616050110"; case '1': return "112026"; case '2': return "011030414206 46"; case '3': return "00402333444536160 5";
    case '4': return "36300444"; case '5': return "4000023243453606"; case '6': return "40100205163645433303"; case '7': return "004016";
    case '8': return "103041423313020110/1304051636454433"; case '9': return "433312010030414516"; case '&': return "4614121030311305163644";
    case '-': return "1333"; case '\'': return "2022"; case '!': return "2024/2626"; case '.': return "2626"; case '%': return "4006/0101/4545"; case '$': return "41100113334516050/2026";
    default: return "";
    }
}

float TextWidth(const std::string& s) {
    float w = 0.0f;
    for (char c : s) w += c == ' ' ? 2.6f : (c == 'I' || c == '\'' || c == '!' || c == '.' || c == '1') ? 3.2f : 5.4f;
    return w - 1.4f;
}

/// Text centred in a rectangle.
void Text(Image& im, const std::string& s, float x0, float y0, float x1, float y1, const V3& c, float weight, float slant = 0.0f, float alpha = -1.0f) {
    const float k = std::min((x1 - x0) / TextWidth(s), (y1 - y0) / 6.0f), kx = std::min(k * 1.25f, (x1 - x0) / TextWidth(s));
    float x = 0.5f * (x0 + x1) - 0.5f * kx * TextWidth(s);
    const float top = 0.5f * (y0 + y1) - 3.0f * k;
    for (char ch : s) {
        const bool thin = ch == 'I' || ch == '\'' || ch == '!' || ch == '.' || ch == '1';
        const float shift = thin ? -1.1f : 0.0f;
        glm::vec2 last(-1.0f);
        bool pen = false;
        std::string g;
        for (const char* q = Glyph(ch); *q; ++q) {
            if (*q != ' ') g += *q;
        }
        for (size_t i = 0; i < g.size();) {
            if (g[i] == '/') {
                pen = false;
                ++i;
                continue;
            }
            if (i + 1 >= g.size() || g[i + 1] == '/') {
                ++i;
                continue;
            }
            const float gx = static_cast<float>(g[i] - '0') + shift, gy = static_cast<float>(g[i + 1] - '0');
            const glm::vec2 p(x + (gx + slant * (3.0f - gy)) * kx, top + gy * k);
            if (pen) im.Line(last, p, weight, c, alpha);
            else im.Line(p, p, weight, c, alpha);
            last = p;
            pen = true;
            i += 2;
        }
        x += kx * (ch == ' ' ? 2.6f : thin ? 3.2f : 5.4f);
    }
}

// --------------------------------------------------------------------------------------------------------------- Walls

void Bricks(Image& im, const V3& c, const V3& mortar, int rows, int cols) {
    const float h = kN / static_cast<float>(rows), w = kN / static_cast<float>(cols);
    im.Each([&](glm::vec4& p, float x, float y) {
        const int r = static_cast<int>(y / h);
        const float sx = x + ((r & 1) ? w * 0.5f : 0.0f);
        const int k = static_cast<int>(sx / w) % cols;
        const float fx = std::fmod(sx, w), fy = std::fmod(y, h);
        const float tone = 0.82f + 0.36f * Hash01(k, r, im.seed + 5u);
        const bool gap = fx < 1.3f || fy < 1.3f;
        V3 col = gap ? mortar : c * tone * (fy > h - 1.5f ? 0.82f : 1.0f);
        col *= 0.88f + 0.24f * im.Dirt(x, y, 9);
        p = glm::vec4(col, 1.0f);
    });
}

void Siding(Image& im, const V3& c, float h) {
    im.Fill(c, 0.07f, 0.02f);
    for (float y = 0; y < kN - 1; y += h) {
        im.Shade(0, y, kN, y + 1, 1.1f);
        im.Shade(0, y + h - 2.0f, kN, y + h, 0.74f);
    }
}

void Stains(Image& im, int count) { // Rain marks running down
    for (int i = 0; i < count; ++i) {
        const float x = im.rng.Range(0, kN), y = im.rng.Range(0, kN), l = im.rng.Range(20, 90), w = im.rng.Range(1.0f, 4.0f);
        for (int s = 0; s < static_cast<int>(l); ++s) {
            for (int k = 0; k < static_cast<int>(w) + 1; ++k) {
                glm::vec4& p = im.At(static_cast<int>(x) + k, static_cast<int>(y) + s);
                p = glm::vec4(V3(p) * (1.0f - 0.16f * (1.0f - static_cast<float>(s) / l)), p.a);
            }
        }
    }
}

struct Window {
    float w = 0.42f, h = 0.56f, y = 0.18f; // Part of the bay
    V3 frame{0.86f, 0.86f, 0.82f};
    V3 glass{0.16f, 0.22f, 0.28f};
    int cols = 2, rows = 2;
    float border = 4.0f;
    bool sill = true, lintel = false, shutters = false, arch = false, balcony = false, curtain = true, conditioner = false;
    V3 extra{0.3f, 0.38f, 0.3f};
};

void PutWindows(Image& im, const Window& q) {
    const float bay = kN * 0.5f;
    for (int by = 0; by < 2; ++by) {
        for (int bx = 0; bx < 2; ++bx) {
            const float x0 = (static_cast<float>(bx) + 0.5f - q.w * 0.5f) * bay, x1 = x0 + q.w * bay;
            const float y0 = (static_cast<float>(by) + q.y) * bay, y1 = y0 + q.h * bay;
            im.Shade(x0 - q.border - 2, y0 - q.border, x1 + q.border + 4, y1 + q.border + 4, 0.80f); // Painted shadow
            if (q.shutters) {
                for (float s : {-1.0f, 1.0f}) {
                    const float a = s < 0 ? x0 - 20 : x1 + 4, b = a + 16;
                    im.Rect(a, y0 - 2, b, y1 + 2, q.extra);
                    for (float y = y0; y < y1; y += 5) im.Shade(a + 2, y, b - 2, y + 2, 0.7f);
                }
            }
            im.Rect(x0 - q.border, y0 - q.border, x1 + q.border, y1 + q.border, q.frame);
            im.Bevel(x0 - q.border, y0 - q.border, x1 + q.border, y1 + q.border, 1.5f, 1.08f, 0.72f);
            im.Glass(x0, y0, x1, y1, q.glass);
            if (q.curtain && ((bx + by) & 1)) { // Half-drawn curtain
                for (int y = static_cast<int>(y0); y < static_cast<int>(y0 + (y1 - y0) * 0.42f); ++y) {
                    for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) {
                        im.At(x, y) = glm::vec4(V3(0.56f, 0.54f, 0.48f) * (0.82f + 0.14f * std::sin(static_cast<float>(x) * 1.3f)), 0.62f);
                    }
                }
            }
            for (int k = 1; k < q.cols; ++k) {
                const float x = Lerp(x0, x1, static_cast<float>(k) / static_cast<float>(q.cols));
                im.Rect(x - 1.5f, y0, x + 1.5f, y1, q.frame * 0.92f);
            }
            for (int k = 1; k < q.rows; ++k) {
                const float y = Lerp(y0, y1, static_cast<float>(k) / static_cast<float>(q.rows));
                im.Rect(x0, y - 1.5f, x1, y + 1.5f, q.frame * 0.85f);
            }
            im.Shade(x0, y0, x1, y0 + 3, 0.6f);
            if (q.lintel) {
                im.Rect(x0 - 9, y0 - 15, x1 + 9, y0 - 4, q.frame * 0.95f);
                im.Bevel(x0 - 9, y0 - 15, x1 + 9, y0 - 4, 2.0f, 1.12f, 0.66f);
            }
            if (q.sill) {
                im.Rect(x0 - 8, y1 + 3, x1 + 8, y1 + 9, q.frame);
                im.Shade(x0 - 8, y1 + 9, x1 + 8, y1 + 13, 0.66f);
            }
            if (q.conditioner && ((bx + by) & 1) == 0) {
                im.Rect(x0 + 8, y1 - 17, x1 - 8, y1 + 4, V3(0.62f, 0.62f, 0.58f));
                for (float y = y1 - 14; y < y1; y += 3) im.Shade(x0 + 11, y, x1 - 11, y + 1, 0.55f);
            }
            if (q.balcony) {
                const float f = (static_cast<float>(by) + 0.86f) * bay;
                im.Rect(x0 - 16, f, x1 + 16, f + 8, q.frame * 0.82f);
                im.Shade(x0 - 16, f + 8, x1 + 16, f + 15, 0.55f);
                im.Rect(x0 - 16, f - 26, x1 + 16, f - 23, q.extra);
                for (float x = x0 - 16; x <= x1 + 14; x += 6) im.Rect(x, f - 24, x + 1.6f, f, q.extra);
            }
        }
    }
}

void Grid(Image& im, float step, const V3& c, float w, float off = 0.0f) {
    for (float k = off; k < kN; k += step) {
        im.Rect(k, 0, k + w, kN, c);
        im.Rect(0, k, kN, k + w, c);
    }
}

// --------------------------------------------------------------------------------------------------------------- Signs

struct SignText { const char* text; V3 back, ink; int style; };
constexpr V3 kRed{0.72f, 0.10f, 0.09f}, kCream{0.95f, 0.90f, 0.74f}, kNavy{0.10f, 0.16f, 0.38f}, kGreen{0.08f, 0.38f, 0.20f}, kYellow{0.97f, 0.78f, 0.16f},
    kBlack{0.07f, 0.07f, 0.08f}, kWhite{0.96f, 0.96f, 0.94f}, kPink{1.0f, 0.36f, 0.66f}, kCyan{0.32f, 0.90f, 0.96f}, kPurple{0.30f, 0.10f, 0.40f}, kOrange{0.95f, 0.45f, 0.10f};

const SignText kSignList[56] = {
    // Food
    {"BURGER LOCO", kRed, kYellow, 0}, {"PIZZA TITO", kGreen, kCream, 1}, {"CAFE LUNA", {0.28f, 0.17f, 0.10f}, kCream, 1}, {"DONAS MAX", kPink, kWhite, 0},
    {"TACOS EL REY", kYellow, kRed, 0}, {"POLLO FELIZ", kOrange, kWhite, 0}, {"PANADERIA", kCream, {0.45f, 0.22f, 0.08f}, 1}, {"HELADOS SUR", kCyan, kNavy, 1},
    {"BAR EL FARO", kBlack, kCyan, 2}, {"SUSHI KITO", kBlack, kRed, 0}, {"LA PARRILLA", kRed, kCream, 1}, {"24 HORAS", kGreen, kWhite, 0},
    // Shops
    {"MODA URBANA", kBlack, kWhite, 0}, {"ZAPATOS RON", kNavy, kYellow, 0}, {"DISCOS VINIL", kPurple, kPink, 2}, {"LIBRERIA", kGreen, kCream, 1},
    {"FERRETERIA", kOrange, kBlack, 0}, {"JUGUETES", kYellow, kNavy, 0}, {"ELECTRO SOL", kNavy, kCyan, 0}, {"FLORES ANA", kCream, kPink, 1},
    {"JOYERIA ORO", kBlack, kYellow, 1}, {"MUEBLES", kCream, kRed, 0}, {"DEPORTES", kRed, kWhite, 0}, {"MASCOTAS", kGreen, kYellow, 0},
    // Services
    {"FARMACIA", kWhite, kGreen, 0}, {"BARBERIA", kNavy, kWhite, 1}, {"LAVANDERIA", kCyan, kNavy, 0}, {"TATUAJES", kBlack, kRed, 1},
    {"GIMNASIO", kBlack, kYellow, 0}, {"TALLER", kRed, kWhite, 0}, {"EMPENOS", kYellow, kBlack, 0}, {"DENTISTA", kWhite, kNavy, 0},
    // Hotels and casinos
    {"HOTEL REAL", kNavy, kYellow, 1}, {"MOTEL", kRed, kCyan, 2}, {"HOTEL PALMA", kGreen, kPink, 2}, {"GRAN HOTEL", kBlack, kCream, 1},
    {"CASINO", kPurple, kYellow, 2}, {"LUCKY 7", kRed, kYellow, 2}, {"CLUB NEON", kBlack, kPink, 2}, {"EL DORADO", kPurple, kOrange, 2},
    // Offices and factories
    {"BANCO", kNavy, kWhite, 0}, {"SEGUROS", kWhite, kNavy, 0}, {"OGE TOWER", kBlack, kCyan, 0}, {"RADIO 99.5", kRed, kWhite, 0},
    {"METAL SUR", {0.5f, 0.5f, 0.48f}, kBlack, 0}, {"LOGISTICA", kNavy, kOrange, 0}, {"CARGAS", kYellow, kBlack, 0}, {"QUIMICOS", kWhite, kRed, 0},
    // Public buildings
    {"HOSPITAL", kWhite, kRed, 0}, {"POLICIA", kNavy, kWhite, 0}, {"ESCUELA", kCream, kNavy, 1}, {"BOMBEROS", kRed, kWhite, 0},
    {"CAPILLA", {0.36f, 0.28f, 0.2f}, kCream, 1}, {"MERCADO", kGreen, kYellow, 0}, {"GASOLINA", kRed, kYellow, 0}, {"PARKING", kNavy, kWhite, 0}};

void PaintSigns(Image& im, int page) {
    for (int k = 0; k < 4; ++k) {
        const SignText& s = kSignList[page * 4 + k];
        const float y = static_cast<float>(k) * 64.0f;
        im.Rect(0, y, kN, y + 64, s.back);
        for (int i = 0; i < 64; ++i) im.Shade(0, y + static_cast<float>(i), kN, y + static_cast<float>(i) + 1, 1.12f - 0.28f * static_cast<float>(i) / 64.0f);
        im.Rect(0, y, kN, y + 3, s.ink * 0.8f);
        im.Rect(0, y + 61, kN, y + 64, s.ink * 0.6f);
        im.Rect(0, y, 3, y + 64, s.ink * 0.7f);
        im.Rect(kN - 3, y, kN, y + 64, s.ink * 0.7f);
        const float w = s.style == 2 ? 2.6f : s.style == 1 ? 3.0f : 4.2f, slant = s.style == 1 ? 0.16f : 0.0f;
        Text(im, s.text, 16, y + 15, kN - 14, y + 52, s.back * 0.35f, w + 0.6f, slant);
        Text(im, s.text, 14, y + 12, kN - 16, y + 49, s.ink, w, slant);
        if (s.style == 2) Text(im, s.text, 14, y + 12, kN - 16, y + 49, glm::mix(s.ink, kWhite, 0.65f), 1.0f, slant);
    }
}

void PaintBillboards(Image& im, int page) {
    struct Poster { const char *big, *small; V3 a, b, ink; };
    static const Poster kPosters[6] = {
        {"COLA FRIA", "SIEMPRE HELADA", {0.75f, 0.10f, 0.10f}, {0.35f, 0.02f, 0.05f}, kWhite}, {"AUTO SOL", "0% DE INTERES", {0.98f, 0.62f, 0.18f}, {0.65f, 0.16f, 0.22f}, kWhite},
        {"FM 88", "LA RADIO DE TU BARRIO", {0.16f, 0.08f, 0.34f}, {0.75f, 0.16f, 0.50f}, kCyan}, {"VIAJA YA", "PLAYAS DESDE $99", {0.36f, 0.76f, 0.90f}, {0.10f, 0.40f, 0.66f}, kYellow},
        {"SNEAKERS", "CORRE MAS", {0.92f, 0.92f, 0.88f}, {0.62f, 0.64f, 0.66f}, kBlack}, {"EL FILME", "ESTE VERANO", {0.05f, 0.06f, 0.10f}, {0.34f, 0.10f, 0.08f}, kOrange}};
    for (int k = 0; k < 2; ++k) {
        const Poster& p = kPosters[page * 2 + k];
        const float y = static_cast<float>(k) * 128.0f;
        for (int i = 0; i < 128; ++i) im.Rect(0, y + static_cast<float>(i), kN, y + static_cast<float>(i) + 1, glm::mix(p.a, p.b, static_cast<float>(i) / 128.0f));
        const glm::vec2 sun(200, y + 46);
        for (int yy = 0; yy < 128; ++yy) {
            for (int x = 0; x < N; ++x) {
                const float d = glm::length(glm::vec2(static_cast<float>(x), y + static_cast<float>(yy)) - sun);
                const float band = yy > 46 && (yy / 5) % 2 ? 0.0f : 1.0f;
                glm::vec4& q = im.At(x, static_cast<int>(y) + yy);
                q = glm::vec4(glm::mix(V3(q), p.ink, 0.30f * Saturate(34.0f - d) * band), 1.0f);
            }
        }
        Text(im, p.big, 14, y + 26, 242, y + 78, p.b * 0.4f, 6.0f, 0.12f);
        Text(im, p.big, 11, y + 22, 239, y + 74, p.ink, 5.0f, 0.12f);
        Text(im, p.small, 24, y + 92, 232, y + 112, p.ink, 1.8f);
        im.Rect(0, y, kN, y + 4, V3(0.8f));
        im.Rect(0, y + 124, kN, y + 128, V3(0.6f));
    }
}

// ----------------------------------------------------------------------------------------------------------- One layer

void RoadBase(Image& im) {
    im.Fill(V3(0.255f, 0.255f, 0.262f), 0.16f, 0.09f);
    for (int i = 0; i < 5; ++i) { // Sealed cracks
        glm::vec2 p(im.rng.Range(0, kN), im.rng.Range(0, kN));
        for (int s = 0; s < 7; ++s) {
            const glm::vec2 q = p + glm::vec2(im.rng.Range(-14, 14), im.rng.Range(6, 22));
            im.Line(p, q, 0.9f, V3(0.13f), -1.0f, 0.7f);
            p = q;
        }
    }
}

void RoadLane(Image& im, bool avenue) {
    // u = 0 centre of the street, u = 1 curb
    const float wide = avenue ? 7.6f : 5.6f, px = kN / wide;
    im.Each([&](glm::vec4& p, float x, float) { // Polished by the wheels, oil between them
        const float m = x / px;
        float k = 1.0f;
        for (float c : {1.8f, 5.3f}) {
            if (c > 3.0f && !avenue) continue;
            k *= 1.0f + 0.10f * std::exp(-6.0f * (std::abs(m - c) - 0.8f) * (std::abs(m - c) - 0.8f)) - 0.14f * std::exp(-5.0f * (m - c) * (m - c));
        }
        p = glm::vec4(V3(p) * k, 1.0f);
    });
    const V3 yellow(0.80f, 0.62f, 0.16f), white(0.78f, 0.78f, 0.75f);
    auto paint = [&](float m0, float m1, float y0, float y1, const V3& c) {
        for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y) {
            for (int x = static_cast<int>(m0 * px); x < static_cast<int>(std::ceil(m1 * px)); ++x) {
                const float wear = Smooth(0.25f, 0.5f, im.Dirt(static_cast<float>(x), static_cast<float>(y), 21));
                glm::vec4& p = im.At(x, y);
                p = glm::vec4(glm::mix(V3(p), c, 0.35f + 0.6f * wear), 1.0f);
            }
        }
    };
    if (avenue) {
        paint(0.08f, 0.22f, 0, kN, yellow);
        paint(3.50f, 3.62f, 20, 130, white);
    } else {
        paint(0.0f, 0.08f, 20, 140, yellow);
        paint(3.35f, 3.45f, 0, 70, white); // Parking places
    }
    im.Rect(kN - 0.34f * px, 0, kN, kN, V3(0.42f, 0.42f, 0.40f), 1.0f, 0.75f); // Gutter
    im.Shade(kN - 0.10f * px, 0, kN, kN, 0.6f);
}

void PaintFloor(Image& im, float step, const V3& c, float vary, float gap) {
    im.Each([&](glm::vec4& p, float x, float y) {
        const int a = static_cast<int>(x / step), b = static_cast<int>(y / step);
        const float fx = std::fmod(x, step), fy = std::fmod(y, step);
        const bool seam = fx < gap || fy < gap;
        p = glm::vec4(c * (1.0f - vary * 0.5f + vary * Hash01(a, b, im.seed)) * (0.9f + 0.2f * im.Dirt(x, y, 4)) * (seam ? 0.66f : 1.0f), 1.0f);
    });
}

} // namespace

int CitySign(CitySignGroup group, uint32_t pick, glm::vec4& outUv) {
    static const glm::ivec2 kRange[static_cast<int>(CitySignGroup::Count)] = {{0, 12}, {12, 12}, {24, 8}, {32, 4}, {36, 4}, {40, 4}, {44, 4}};
    const glm::ivec2 r = kRange[static_cast<int>(group)];
    const int k = r.x + static_cast<int>(pick % static_cast<uint32_t>(r.y));
    const float v = static_cast<float>(k % 4) * 0.25f;
    outUv = glm::vec4(0.0f, v, 1.0f, v + 0.25f);
    return kCtSigns + k / 4;
}

int CityCivicSign(CityCivic what, glm::vec4& outUv) {
    const int k = 48 + static_cast<int>(what);
    const float v = static_cast<float>(k % 4) * 0.25f;
    outUv = glm::vec4(0.0f, v, 1.0f, v + 0.25f);
    return kCtSigns + k / 4;
}

int CityBillboard(uint32_t pick, glm::vec4& outUv) {
    const int k = static_cast<int>(pick % 6u);
    const float v = static_cast<float>(k % 2) * 0.5f;
    outUv = glm::vec4(0.0f, v, 1.0f, v + 0.5f);
    return kCtBillboards + k / 2;
}

std::vector<uint8_t> PaintCityLayer(int layer) {
    Image im(static_cast<uint32_t>(layer) + 1u);
    const V3 paper(0.80f, 0.79f, 0.76f); // Neutral walls: every building gives them its colour
    switch (layer) {
    case kCtPlain: im.Fill(V3(0.94f), 0.05f, 0.02f); break;
    case kCtAsphalt: RoadBase(im); break;
    case kCtStreet: RoadBase(im); RoadLane(im, false); break;
    case kCtAvenue: RoadBase(im); RoadLane(im, true); break;
    case kCtCrosswalk:
    case kCtStopLine: {
        // v = 0 next to the crossing
        RoadBase(im);
        auto worn = [&](float x0, float y0, float x1, float y1) {
            for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y) {
                for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) {
                    const float wear = Smooth(0.22f, 0.5f, im.Dirt(static_cast<float>(x), static_cast<float>(y), 23));
                    im.At(x, y) = glm::vec4(glm::mix(V3(im.At(x, y)), V3(0.80f, 0.80f, 0.77f), 0.3f + 0.65f * wear), 1.0f);
                }
            }
        };
        for (float x = 8; x < kN - 24; x += 41.0f) worn(x, 14, x + 22, 170);
        if (layer == kCtStopLine) worn(6, 206, kN - 14, 232);
        im.Rect(kN - 14, 0, kN, kN, V3(0.42f, 0.42f, 0.40f), 1.0f, 0.75f);
        break;
    }
    case kCtPavement:
        PaintFloor(im, 64.0f, V3(0.62f, 0.60f, 0.56f), 0.12f, 1.6f);
        for (int i = 0; i < 26; ++i) { // Chewing gum
            const glm::vec2 p(im.rng.Range(0, kN), im.rng.Range(0, kN));
            im.Line(p, p, im.rng.Range(1.0f, 2.2f), V3(0.36f), -1.0f, 0.6f);
        }
        break;
    case kCtLawn:
        im.Fill(V3(0.60f, 0.66f, 0.42f), 0.2f, 0.05f);
        for (int i = 0; i < 2600; ++i) {
            const glm::vec2 p(im.rng.Range(0, kN), im.rng.Range(0, kN));
            im.Line(p, p + glm::vec2(im.rng.Range(-4, 4), im.rng.Range(-9, -3)), 0.8f, V3(0.62f, 0.70f, 0.40f) * im.rng.Range(0.65f, 1.3f), -1.0f, 0.8f);
        }
        break;
    case kCtPaving: {
        PaintFloor(im, 32.0f, V3(0.70f, 0.62f, 0.52f), 0.2f, 1.4f);
        for (int b = 0; b < 8; ++b) {
            for (int a = 0; a < 8; ++a) {
                if ((a + b) % 4 == 0) im.Shade(static_cast<float>(a) * 32 + 2, static_cast<float>(b) * 32 + 2, static_cast<float>(a) * 32 + 32, static_cast<float>(b) * 32 + 32, 0.74f);
            }
        }
        break;
    }
    case kCtConcrete: im.Fill(V3(0.60f, 0.59f, 0.56f), 0.2f, 0.05f); Grid(im, 128.0f, V3(0.42f), 1.6f); Stains(im, 12); break;
    case kCtDirt: im.Fill(V3(0.50f, 0.40f, 0.29f), 0.35f, 0.12f); break;
    case kCtParking: // One place: 2.6 m by 5.2 m
        RoadBase(im);
        im.Rect(0, 0, 8, 210, V3(0.78f, 0.78f, 0.74f), 1.0f, 0.75f);
        im.Rect(kN - 4, 0, kN, 210, V3(0.78f, 0.78f, 0.74f), 1.0f, 0.75f);
        im.Rect(60, 10, 196, 24, V3(0.58f), 1.0f, 0.85f);
        break;
    case kCtCourt: {
        im.Fill(V3(0.20f, 0.36f, 0.32f), 0.12f, 0.03f);
        im.Bevel(0, 0, kN, kN, 5.0f, 2.6f, 2.6f);
        im.Rect(0, 126, kN, 130, V3(0.85f));
        for (float cy : {0.0f, 128.0f, 256.0f}) {
            for (int a = 0; a < 48; ++a) {
                const float t = static_cast<float>(a) * 0.1309f;
                const glm::vec2 p(128 + std::cos(t) * (cy == 128.0f ? 34.0f : 92.0f), cy + std::sin(t) * (cy == 128.0f ? 24.0f : 62.0f));
                if (p.y > 3 && p.y < kN - 3) im.Line(p, p, 2.2f, V3(0.85f));
            }
        }
        im.Rect(88, 4, 168, 60, V3(0.52f, 0.24f, 0.16f));
        im.Rect(88, 196, 168, 252, V3(0.52f, 0.24f, 0.16f));
        break;
    }
    case kCtRoofTar:
        im.Fill(V3(0.40f, 0.39f, 0.38f), 0.25f, 0.08f);
        for (float k = 0; k < kN; k += 64) im.Shade(k, 0, k + 2, kN, 0.75f);
        Stains(im, 10);
        break;
    case kCtShingle:
        im.Each([&](glm::vec4& p, float x, float y) {
            const int r = static_cast<int>(y / 16.0f), c = static_cast<int>((x + ((r & 1) ? 11 : 0)) / 21.34f) % 12;
            const float fy = std::fmod(y, 16.0f), fx = std::fmod(x + ((r & 1) ? 11.0f : 0.0f), 21.34f);
            p = glm::vec4(V3(0.66f) * (0.72f + 0.5f * Hash01(c, r, 3u)) * (fy > 13.0f ? 0.6f : 1.0f) * (fx < 1.5f ? 0.7f : 1.0f), 1.0f);
        });
        break;
    case kCtRoofTile:
        im.Each([&](glm::vec4& p, float x, float y) {
            const float fx = std::fmod(x, 32.0f) / 32.0f, fy = std::fmod(y, 32.0f) / 32.0f;
            const float tone = 0.8f + 0.35f * Hash01(static_cast<int>(x / 32), static_cast<int>(y / 32), 5u);
            p = glm::vec4(V3(0.72f, 0.38f, 0.24f) * tone * (0.55f + 0.6f * std::sin(fx * 3.14159f)) * (fy > 0.86f ? 0.6f : 1.0f), 1.0f);
        });
        break;
    case kCtSiding: Siding(im, paper, 16); break;
    case kCtStucco: im.Fill(paper, 0.10f, 0.05f); Stains(im, 14); break;
    case kCtBrick: Bricks(im, V3(0.78f, 0.72f, 0.68f), V3(0.60f, 0.58f, 0.54f), 32, 12); break;
    case kCtMetal:
        im.Each([&](glm::vec4& p, float x, float y) { p = glm::vec4(V3(0.72f, 0.73f, 0.73f) * (0.82f + 0.22f * std::sin(x / kN * 6.28318f * 24.0f)) * (0.88f + 0.2f * im.Dirt(x, y, 6)), 1.0f); });
        Stains(im, 30);
        break;
    case kCtPanel: im.Fill(paper, 0.10f, 0.03f); Grid(im, 128.0f, V3(0.5f), 2.0f); Stains(im, 16); break;
    case kCtWood:
        im.Each([&](glm::vec4& p, float x, float y) {
            const int c = static_cast<int>(x / 32.0f);
            p = glm::vec4(V3(0.66f, 0.50f, 0.34f) * (0.8f + 0.3f * Hash01(c, 0, 9u)) * (std::fmod(x, 32.0f) < 2.0f ? 0.5f : 1.0f) * (0.85f + 0.3f * im.Tile(x, y * 0.25f, 40, 8)), 1.0f);
        });
        break;

    case kCtFHouse: { Siding(im, paper, 16); Window w; w.lintel = true; PutWindows(im, w); break; }
    case kCtFStucco: { im.Fill(paper, 0.10f, 0.05f); Stains(im, 12); Window w; w.shutters = true; w.w = 0.36f; PutWindows(im, w); break; }
    case kCtFBrickOld: {
        Bricks(im, V3(0.78f, 0.72f, 0.68f), V3(0.60f, 0.58f, 0.54f), 32, 12);
        Window w; w.w = 0.36f; w.h = 0.62f; w.y = 0.2f; w.lintel = true; w.frame = V3(0.80f, 0.76f, 0.68f); w.conditioner = true; w.cols = 1;
        PutWindows(im, w);
        break;
    }
    case kCtFBrick: {
        Bricks(im, V3(0.80f, 0.74f, 0.70f), V3(0.60f), 32, 12);
        Window w; w.w = 0.58f; w.h = 0.46f; w.y = 0.26f; w.cols = 3; w.rows = 1; w.frame = V3(0.36f);
        PutWindows(im, w);
        im.Rect(0, 0, kN, 7, V3(0.72f)); im.Rect(0, 128, kN, 135, V3(0.72f)); im.Shade(0, 7, kN, 11, 0.7f); im.Shade(0, 135, kN, 139, 0.7f);
        break;
    }
    case kCtFApartment: {
        im.Fill(paper, 0.10f, 0.04f);
        Stains(im, 18);
        Window w; w.w = 0.5f; w.h = 0.62f; w.y = 0.2f; w.cols = 2; w.rows = 1; w.balcony = true; w.sill = false; w.frame = V3(0.7f); w.extra = V3(0.22f);
        PutWindows(im, w);
        break;
    }
    case kCtFOffice: {
        im.Fill(paper, 0.08f, 0.03f);
        Window w; w.w = 0.70f; w.h = 0.58f; w.y = 0.2f; w.cols = 2; w.rows = 1; w.curtain = false; w.sill = false; w.border = 2; w.frame = V3(0.42f);
        PutWindows(im, w);
        for (float k : {0.0f, 128.0f}) { im.Shade(0, k, kN, k + 3, 1.15f); im.Shade(k, 0, k + 4, kN, 1.12f); im.Shade(k + 4, 0, k + 7, kN, 0.75f); }
        break;
    }
    case kCtFGlass:
    case kCtFGlassDark: {
        const bool dark = layer == kCtFGlassDark;
        im.Fill(dark ? V3(0.20f) : V3(0.62f, 0.66f, 0.70f), 0.04f, 0.01f);
        for (int b = 0; b < 4; ++b) {
            for (int a = 0; a < 4; ++a) {
                const float x = static_cast<float>(a) * 64, y = static_cast<float>(b) * 64, t = 0.85f + 0.3f * Hash01(a, b, 77u);
                im.Glass(x + 3, y + ((b & 1) ? 3.0f : 10.0f), x + 64, y + 64, (dark ? V3(0.10f, 0.12f, 0.15f) : V3(0.20f, 0.34f, 0.46f)) * t);
            }
        }
        break;
    }
    case kCtFStrip:
        im.Fill(paper, 0.08f, 0.03f);
        for (float y : {30.0f, 158.0f}) {
            im.Glass(0, y, kN, y + 62, V3(0.14f, 0.19f, 0.22f));
            for (float x = 0; x < kN; x += 32) im.Rect(x, y, x + 2.5f, y + 62, V3(0.30f));
            im.Shade(0, y, kN, y + 5, 0.6f);
            im.Shade(0, y + 62, kN, y + 67, 0.72f);
        }
        break;
    case kCtFDeco: {
        im.Fill(V3(0.86f, 0.85f, 0.82f), 0.06f, 0.02f);
        Window w; w.w = 0.5f; w.h = 0.5f; w.y = 0.24f; w.cols = 3; w.rows = 1; w.curtain = true; w.frame = V3(0.94f);
        PutWindows(im, w);
        for (float k : {0.0f, 128.0f}) {
            im.Rect(0, k + 6, kN, k + 10, V3(0.98f)); im.Rect(0, k + 15, kN, k + 19, V3(0.98f)); im.Shade(0, k + 19, kN, k + 22, 0.7f);
            im.Rect(k, 0, k + 10, kN, V3(0.95f)); im.Shade(k + 10, 0, k + 14, kN, 0.75f);
        }
        break;
    }
    case kCtFFactory: {
        im.Each([&](glm::vec4& p, float x, float y) { p = glm::vec4(V3(0.74f) * (0.84f + 0.2f * std::sin(x / kN * 6.28318f * 24.0f)) * (0.86f + 0.22f * im.Dirt(x, y, 6)), 1.0f); });
        Window w; w.w = 0.62f; w.h = 0.28f; w.y = 0.16f; w.cols = 5; w.rows = 2; w.frame = V3(0.36f, 0.40f, 0.38f); w.curtain = false; w.glass = V3(0.26f, 0.30f, 0.26f);
        PutWindows(im, w);
        Stains(im, 26);
        break;
    }
    case kCtFVictorian: {
        Siding(im, paper, 10.667f);
        Window w; w.w = 0.40f; w.h = 0.62f; w.y = 0.2f; w.cols = 1; w.lintel = true; w.frame = V3(0.97f, 0.96f, 0.92f); w.border = 6;
        PutWindows(im, w);
        for (float k : {0.0f, 128.0f}) {
            im.Rect(0, k, kN, k + 8, V3(0.97f, 0.96f, 0.92f)); im.Shade(0, k + 8, kN, k + 12, 0.6f);
            im.Rect(k, 0, k + 7, kN, V3(0.97f, 0.96f, 0.92f));
        }
        break;
    }

    case kCtShop:
    case kCtShopWide: { // Low wall, show window, door
        im.Fill(V3(0.66f), 0.10f, 0.03f);
        const bool wide = layer == kCtShopWide;
        im.Rect(0, 0, kN, 26, V3(0.30f));
        im.Shade(0, 24, kN, 30, 0.6f);
        const float door = wide ? 206.0f : 168.0f;
        im.Rect(8, 34, door - 10, 206, V3(0.24f));
        im.Glass(12, 38, door - 14, 202, V3(0.24f, 0.24f, 0.22f));
        for (int i = 0; i < (wide ? 9 : 6); ++i) { // Things on show
            const float x = 20 + static_cast<float>(i) * (door - 44) / (wide ? 9.0f : 6.0f), h = im.rng.Range(22, 74);
            im.Rect(x, 200 - h, x + 13, 200, V3(im.rng.Range(0.25f, 0.8f), im.rng.Range(0.2f, 0.6f), im.rng.Range(0.15f, 0.55f)), 0.55f);
        }
        im.Rect(door * 0.5f - 2, 38, door * 0.5f + 2, 202, V3(0.22f));
        im.Rect(door, 32, kN - 12, kN, V3(0.20f));
        im.Glass(door + 7, 44, kN - 19, 236, V3(0.20f, 0.22f, 0.22f));
        im.Rect(door + 10, 140, door + 14, 172, V3(0.8f));
        im.Shade(0, 244, door, kN, 0.6f);
        break;
    }
    case kCtShutter:
        im.Fill(V3(0.6f), 0.08f, 0.02f);
        im.Rect(14, 40, kN - 14, kN, V3(0.56f, 0.57f, 0.56f));
        for (float y = 40; y < kN; y += 9) { im.Shade(14, y, kN - 14, y + 2, 0.66f); im.Shade(14, y + 3, kN - 14, y + 5, 1.12f); }
        for (int i = 0; i < 5; ++i) { // Graffiti
            const V3 c(im.rng.Range(0.2f, 0.9f), im.rng.Range(0.1f, 0.7f), im.rng.Range(0.2f, 0.9f));
            glm::vec2 p(im.rng.Range(40, 190), im.rng.Range(110, 200));
            for (int s = 0; s < 5; ++s) { const glm::vec2 q = p + glm::vec2(im.rng.Range(-12, 30), im.rng.Range(-28, 28)); im.Line(p, q, 3.0f, c, -1.0f, 0.85f); p = q; }
        }
        break;
    case kCtLobby:
        im.Fill(V3(0.52f, 0.50f, 0.47f), 0.08f, 0.02f);
        im.Rect(0, 0, kN, 22, V3(0.74f, 0.70f, 0.62f));
        for (float x = 0; x < kN; x += 64) { im.Glass(x + 8, 30, x + 60, 248, V3(0.20f, 0.23f, 0.25f)); im.Rect(x + 8, 92, x + 60, 96, V3(0.6f, 0.52f, 0.34f)); }
        im.Shade(0, 22, kN, 32, 0.6f);
        break;
    case kCtGarage:
        im.Fill(V3(0.88f), 0.06f, 0.02f);
        for (float y = 10; y < kN; y += 62) for (float x = 8; x < kN; x += 62) { im.Bevel(x, y, x + 54, y + 50, 4, 0.75f, 1.1f); }
        for (float x = 8; x < kN; x += 62) im.Glass(x + 8, 20, x + 46, 50);
        break;
    case kCtDoor:
        im.Fill(V3(0.80f), 0.05f, 0.02f);
        im.Rect(14, 10, kN - 14, kN, V3(0.46f, 0.28f, 0.18f));
        im.Bevel(40, 130, 118, 230, 6, 0.6f, 1.2f); im.Bevel(138, 130, 216, 230, 6, 0.6f, 1.2f);
        im.Glass(44, 30, 212, 110);
        im.Line({200, 140}, {200, 140}, 8, V3(0.85f, 0.7f, 0.3f));
        break;
    case kCtDock:
        im.Fill(V3(0.62f), 0.12f, 0.04f);
        im.Rect(24, 36, kN - 24, 236, V3(0.60f, 0.62f, 0.60f));
        for (float y = 36; y < 236; y += 12) im.Shade(24, y, kN - 24, y + 3, 0.7f);
        for (float x = 0; x < kN; x += 32) { im.Rect(x, 238, x + 16, kN, kYellow * 0.9f); im.Rect(x + 16, 238, x + 32, kN, kBlack); }
        Stains(im, 20);
        break;

    case kCtFence:
        im.Each([&](glm::vec4& p, float x, float y) {
            const float a = std::fmod(x + y, 16.0f), b = std::fmod(x - y + kN, 16.0f);
            const bool wire = a < 2.0f || b < 2.0f || y < 6 || std::fmod(x, 128.0f) < 6;
            p = glm::vec4(V3(0.66f, 0.68f, 0.68f), wire ? 1.0f : 0.0f);
        });
        break;
    case kCtPicket:
        im.Each([&](glm::vec4& p, float x, float y) {
            const float f = std::fmod(x, 32.0f);
            const bool board = f < 20.0f && y > 14.0f + std::abs(f - 10.0f), rail = (y > 70 && y < 92) || (y > 180 && y < 202);
            p = glm::vec4(V3(0.94f) * (board ? (f > 17 ? 0.75f : 1.0f) : 0.7f), board || rail ? 1.0f : 0.0f);
        });
        break;
    case kCtAwning:
        im.Each([&](glm::vec4& p, float x, float y) { p = glm::vec4((std::fmod(x, 64.0f) < 32.0f ? V3(0.95f) : V3(0.5f)) * (0.9f + 0.2f * im.Dirt(x, y, 2)), 1.0f); });
        break;
    case kCtWater:
        im.Each([&](glm::vec4& p, float x, float y) { p = glm::vec4(V3(0.28f, 0.50f, 0.56f) * (0.8f + 0.5f * im.Tile(x, y, 11, 1) * im.Tile(x, y, 23, 2) * 2.0f), 1.0f); });
        break;
    case kCtPalm: // Frond: the stem runs along u
        im.Each([&](glm::vec4& p, float, float) { p = glm::vec4(0.36f, 0.46f, 0.20f, 0.0f); });
        for (float x = 4; x < 236; x += 5.5f) {
            const float l = 118.0f * std::sqrt(std::max(0.0f, 1.0f - (x / 250.0f) * (x / 250.0f))) * Smooth(-10.0f, 40.0f, x);
            for (float s : {-1.0f, 1.0f}) im.Line({x, 128}, {std::min(x + 34.0f, 254.0f), 128 + s * l}, 2.1f, V3(0.42f, 0.54f, 0.22f) * im.rng.Range(0.7f, 1.2f), 1.0f);
        }
        im.Line({0, 128}, {250, 128}, 3.0f, V3(0.52f, 0.50f, 0.26f), 1.0f);
        break;
    case kCtHedge:
        im.Fill(V3(0.28f, 0.36f, 0.20f), 0.2f, 0.1f);
        for (int i = 0; i < 1800; ++i) {
            const glm::vec2 p(im.rng.Range(0, kN), im.rng.Range(0, kN));
            im.Line(p, p + glm::vec2(im.rng.Range(-5, 5), im.rng.Range(-5, 5)), 2.0f, V3(0.52f, 0.62f, 0.34f) * im.rng.Range(0.5f, 1.25f), -1.0f, 0.85f);
        }
        break;
    default:
        if (layer >= kCtBillboards) PaintBillboards(im, layer - kCtBillboards);
        else PaintSigns(im, layer - kCtSigns);
        break;
    }
    std::vector<uint8_t> out(static_cast<size_t>(N * N * 4));
    for (size_t i = 0; i < im.px.size(); ++i) {
        for (int k = 0; k < 4; ++k) out[i * 4 + static_cast<size_t>(k)] = static_cast<uint8_t>(Saturate(im.px[i][k]) * 255.0f + 0.5f);
    }
    return out;
}

} // namespace oge
