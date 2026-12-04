#include "Font.h"

#include <SDL.h>
#include <cstdint>
#include <cstring>

namespace {

constexpr int GW = 5;
constexpr int GH = 7;

// Each glyph is 5 columns; bit 0 is the top row. Values are the classic
// 5x7 glcdfont shapes for the character subset the UI needs.
bool glyph(char c, uint8_t out[GW]) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');

#define G(a, b, cc, d, e) { const uint8_t g[5] = {a, b, cc, d, e}; std::memcpy(out, g, 5); return true; }
    switch (c) {
        case ' ': G(0x00, 0x00, 0x00, 0x00, 0x00)
        case '!': G(0x00, 0x00, 0x5F, 0x00, 0x00)
        case '%': G(0x62, 0x64, 0x08, 0x13, 0x23)
        case '(': G(0x00, 0x1C, 0x22, 0x41, 0x00)
        case ')': G(0x00, 0x41, 0x22, 0x1C, 0x00)
        case '+': G(0x08, 0x08, 0x3E, 0x08, 0x08)
        case ',': G(0x00, 0x50, 0x30, 0x00, 0x00)
        case '-': G(0x08, 0x08, 0x08, 0x08, 0x08)
        case '.': G(0x00, 0x60, 0x60, 0x00, 0x00)
        case '/': G(0x20, 0x10, 0x08, 0x04, 0x02)
        case ':': G(0x00, 0x36, 0x36, 0x00, 0x00)
        case '?': G(0x02, 0x01, 0x51, 0x09, 0x06)

        case '0': G(0x3E, 0x51, 0x49, 0x45, 0x3E)
        case '1': G(0x00, 0x42, 0x7F, 0x40, 0x00)
        case '2': G(0x42, 0x61, 0x51, 0x49, 0x46)
        case '3': G(0x21, 0x41, 0x45, 0x4B, 0x31)
        case '4': G(0x18, 0x14, 0x12, 0x7F, 0x10)
        case '5': G(0x27, 0x45, 0x45, 0x45, 0x39)
        case '6': G(0x3C, 0x4A, 0x49, 0x49, 0x30)
        case '7': G(0x01, 0x71, 0x09, 0x05, 0x03)
        case '8': G(0x36, 0x49, 0x49, 0x49, 0x36)
        case '9': G(0x06, 0x49, 0x49, 0x29, 0x1E)

        case 'A': G(0x7E, 0x11, 0x11, 0x11, 0x7E)
        case 'B': G(0x7F, 0x49, 0x49, 0x49, 0x36)
        case 'C': G(0x3E, 0x41, 0x41, 0x41, 0x22)
        case 'D': G(0x7F, 0x41, 0x41, 0x22, 0x1C)
        case 'E': G(0x7F, 0x49, 0x49, 0x49, 0x41)
        case 'F': G(0x7F, 0x09, 0x09, 0x09, 0x01)
        case 'G': G(0x3E, 0x41, 0x49, 0x49, 0x7A)
        case 'H': G(0x7F, 0x08, 0x08, 0x08, 0x7F)
        case 'I': G(0x00, 0x41, 0x7F, 0x41, 0x00)
        case 'J': G(0x20, 0x40, 0x41, 0x3F, 0x01)
        case 'K': G(0x7F, 0x08, 0x14, 0x22, 0x41)
        case 'L': G(0x7F, 0x40, 0x40, 0x40, 0x40)
        case 'M': G(0x7F, 0x02, 0x0C, 0x02, 0x7F)
        case 'N': G(0x7F, 0x04, 0x08, 0x10, 0x7F)
        case 'O': G(0x3E, 0x41, 0x41, 0x41, 0x3E)
        case 'P': G(0x7F, 0x09, 0x09, 0x09, 0x06)
        case 'Q': G(0x3E, 0x41, 0x51, 0x21, 0x5E)
        case 'R': G(0x7F, 0x09, 0x19, 0x29, 0x46)
        case 'S': G(0x46, 0x49, 0x49, 0x49, 0x31)
        case 'T': G(0x01, 0x01, 0x7F, 0x01, 0x01)
        case 'U': G(0x3F, 0x40, 0x40, 0x40, 0x3F)
        case 'V': G(0x1F, 0x20, 0x40, 0x20, 0x1F)
        case 'W': G(0x3F, 0x40, 0x38, 0x40, 0x3F)
        case 'X': G(0x63, 0x14, 0x08, 0x14, 0x63)
        case 'Y': G(0x07, 0x08, 0x70, 0x08, 0x07)
        case 'Z': G(0x61, 0x51, 0x49, 0x45, 0x43)

        default: return false;
    }
#undef G
}

} // namespace

namespace dj {
namespace text {

int height(int scale) { return GH * scale; }

int width(const char* s, int scale) {
    if (!s || !*s) return 0;
    const int n = static_cast<int>(std::strlen(s));
    return n * GW * scale + (n - 1) * scale;
}

void draw(SDL_Renderer* r, const char* s, int x, int y, int scale,
          int cr, int cg, int cb, int ca) {
    if (!s) return;
    SDL_SetRenderDrawColor(r, static_cast<Uint8>(cr), static_cast<Uint8>(cg),
                           static_cast<Uint8>(cb), static_cast<Uint8>(ca));
    int cx = x;
    for (const char* p = s; *p; ++p) {
        uint8_t g[GW];
        if (glyph(*p, g)) {
            for (int col = 0; col < GW; ++col) {
                for (int row = 0; row < GH; ++row) {
                    if (g[col] & (1 << row)) {
                        SDL_Rect px{cx + col * scale, y + row * scale, scale, scale};
                        SDL_RenderFillRect(r, &px);
                    }
                }
            }
        }
        cx += GW * scale + scale;
    }
}

void drawFaded(SDL_Renderer* r, const char* s, int x, int y, int scale,
               int cr, int cg, int cb, int centerX, int inner, int outer) {
    if (!s || outer <= inner) return;
    int cx = x;
    for (const char* p = s; *p; ++p) {
        uint8_t g[GW];
        if (glyph(*p, g)) {
            for (int col = 0; col < GW; ++col) {
                for (int row = 0; row < GH; ++row) {
                    if (g[col] & (1 << row)) {
                        const int px = cx + col * scale;
                        const int d = (px > centerX) ? (px - centerX) : (centerX - px);
                        int a;
                        if (d <= inner) {
                            a = 255;
                        } else if (d >= outer) {
                            a = 0;
                        } else {
                            a = 255 * (outer - d) / (outer - inner);
                        }
                        if (a <= 0) continue;
                        SDL_SetRenderDrawColor(r, static_cast<Uint8>(cr),
                                               static_cast<Uint8>(cg),
                                               static_cast<Uint8>(cb),
                                               static_cast<Uint8>(a));
                        SDL_Rect pr{px, y + row * scale, scale, scale};
                        SDL_RenderFillRect(r, &pr);
                    }
                }
            }
        }
        cx += GW * scale + scale;
    }
}

} // namespace text
} // namespace dj
