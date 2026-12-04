#include "TextRenderer.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace dj {

namespace {

std::string sanitizeNumeric(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if ((ch >= '0' && ch <= '9') || ch == ':' || ch == '.' ||
            ch == '-' || ch == ' ' || ch == '+') {
            out.push_back(ch);
        }
    }
    return out;
}

std::string sanitizeText(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                        std::isspace(static_cast<unsigned char>(ch)) ||
                        std::string(".,:;-_+/()%!?*=<>#").find(ch) != std::string::npos;
        out.push_back(ok ? ch : ' ');
    }
    return out;
}

std::string sanitize(int face, const std::string& s) {
    return (face == 0) ? sanitizeNumeric(s) : sanitizeText(s);
}

} // namespace

TextRenderer::~TextRenderer() { shutdown(); }

bool TextRenderer::init(SDL_Renderer* r, const std::string& fontDir) {
    ren_ = r;
    if (TTF_Init() != 0) {
        std::fprintf(stderr, "TTF_Init failed: %s\n", TTF_GetError());
        return false;
    }

    const std::string num = fontDir + "DSEG7Classic-Bold.ttf";
    const std::string seg = fontDir + "DSEG14Classic-Bold.ttf";
    const std::string px = fontDir + "PressStart2P-Regular.ttf";
    fonts_[Num]   = TTF_OpenFont(num.c_str(), 30);
    fonts_[Txt]   = TTF_OpenFont(seg.c_str(), 18);
    fonts_[Small] = TTF_OpenFont(seg.c_str(), 14);
    fonts_[Big]   = TTF_OpenFont(seg.c_str(), 46);
    fonts_[Mid]   = TTF_OpenFont(seg.c_str(), 34);
    fonts_[Pixel] = TTF_OpenFont(px.c_str(), 16);
    fonts_[PixelBar] = TTF_OpenFont(px.c_str(), 16);
    fonts_[SyncBar] = TTF_OpenFont(px.c_str(), 21);

    ok_ = fonts_[Num] && fonts_[Txt] && fonts_[Small] && fonts_[Big] && fonts_[Mid] &&
          fonts_[PixelBar] && fonts_[SyncBar];
    if (!ok_) {
        std::fprintf(stderr, "font load failed in '%s': %s\n", fontDir.c_str(), TTF_GetError());
    }
    return ok_;
}

void TextRenderer::shutdown() {
    clearCache();
    for (TTF_Font*& f : fonts_) {
        if (f) { TTF_CloseFont(f); f = nullptr; }
    }
    ok_ = false;
}

void TextRenderer::clearCache() {
    for (auto& kv : cache_) SDL_DestroyTexture(kv.second);
    cache_.clear();
}

void TextRenderer::measure(int face, const std::string& s, int& w, int& h) {
    w = 0;
    h = 0;
    TTF_Font* f = fonts_[face];
    if (!f) return;
    const std::string t = sanitize(face, s);
    if (t.empty()) return;
    TTF_SizeUTF8(f, t.c_str(), &w, &h);
}

SDL_Texture* TextRenderer::acquire(int face, const std::string& s, SDL_Color c,
                                   int& w, int& h) {
    w = 0;
    h = 0;
    TTF_Font* f = fonts_[face];
    if (!f || !ren_) return nullptr;
    const std::string t = sanitize(face, s);
    if (t.empty()) return nullptr;

    char keybuf[32];
    std::snprintf(keybuf, sizeof keybuf, "%d:%02x%02x%02x", face, c.r, c.g, c.b);
    std::string key = keybuf;
    key += '|';
    key += t;

    auto it = cache_.find(key);
    if (it != cache_.end()) {
        SDL_QueryTexture(it->second, nullptr, nullptr, &w, &h);
        return it->second;
    }

    if (cache_.size() > 768) clearCache();

    SDL_Surface* surf = TTF_RenderUTF8_Solid(f, t.c_str(), c);
    if (!surf) return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
    w = surf->w;
    h = surf->h;
    SDL_FreeSurface(surf);
    if (tex) cache_[key] = tex;
    return tex;
}

void TextRenderer::put(int face, const std::string& s, int x, int y, SDL_Color c) {
    if (!ok_) return;
    int w = 0, h = 0;
    SDL_Texture* tex = acquire(face, s, c, w, h);
    if (!tex) return;
    SDL_Rect dst{x, y, w, h};
    SDL_RenderCopy(ren_, tex, nullptr, &dst);
}

void TextRenderer::number(const std::string& s, int x, int y, SDL_Color c) { put(Num, s, x, y, c); }
void TextRenderer::pixelBar(const std::string& s, int x, int y, SDL_Color c) { put(PixelBar, s, x, y, c); }
void TextRenderer::syncBar(const std::string& s, int x, int y, SDL_Color c) { put(SyncBar, s, x, y, c); }
void TextRenderer::text(const std::string& s, int x, int y, SDL_Color c) { put(Txt, s, x, y, c); }
void TextRenderer::tiny(const std::string& s, int x, int y, SDL_Color c) { put(Small, s, x, y, c); }
void TextRenderer::mid(const std::string& s, int x, int y, SDL_Color c) { put(Mid, s, x, y, c); }
void TextRenderer::letter(const std::string& s, int x, int y, SDL_Color c) { put(Big, s, x, y, c); }
void TextRenderer::pixel(const std::string& s, int x, int y, SDL_Color c) { put(Pixel, s, x, y, c); }

int TextRenderer::numberW(const std::string& s) { int w, h; measure(Num, s, w, h); return w; }
int TextRenderer::pixelBarW(const std::string& s) { int w, h; measure(PixelBar, s, w, h); return w; }
int TextRenderer::syncBarW(const std::string& s) { int w, h; measure(SyncBar, s, w, h); return w; }

void TextRenderer::pixelBarInk(const std::string& s, int& inkW, int& inkLeft) {
    int inkTop = 0, inkH = 0;
    pixelBarInkBox(s, inkW, inkLeft, inkTop, inkH);
}

void TextRenderer::pixelBarInkBox(const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                                  int& inkH) {
    inkBox(PixelBar, s, inkW, inkLeft, inkTop, inkH);
}

void TextRenderer::syncBarInkBox(const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                                 int& inkH) {
    inkBox(SyncBar, s, inkW, inkLeft, inkTop, inkH);
}

void TextRenderer::inkBox(int face, const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                          int& inkH) {
    inkW = 0;
    inkLeft = 0;
    inkTop = 0;
    inkH = 0;
    TTF_Font* f = fonts_[face];
    if (!f) return;
    const std::string t = sanitize(face, s);
    if (t.empty()) return;
    SDL_Color white{255, 255, 255, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, t.c_str(), white);
    if (!surf) return;
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(surf);
    if (!conv) return;
    if (SDL_LockSurface(conv) == 0) {
        int minx = conv->w, maxx = -1, miny = conv->h, maxy = -1;
        const int pitch = conv->pitch / 4;
        const Uint32* px = static_cast<const Uint32*>(conv->pixels);
        for (int yy = 0; yy < conv->h; ++yy) {
            for (int xx = 0; xx < conv->w; ++xx) {
                const Uint8 a = static_cast<Uint8>((px[yy * pitch + xx] >> 24) & 0xff);
                if (a > 16) {
                    if (xx < minx) minx = xx;
                    if (xx > maxx) maxx = xx;
                    if (yy < miny) miny = yy;
                    if (yy > maxy) maxy = yy;
                }
            }
        }
        SDL_UnlockSurface(conv);
        if (maxx >= minx) {
            inkW = maxx - minx + 1;
            inkLeft = minx;
        }
        if (maxy >= miny) {
            inkH = maxy - miny + 1;
            inkTop = miny;
        }
    }
    SDL_FreeSurface(conv);
}

void TextRenderer::numberInk(const std::string& s, int& inkW, int& inkLeft) {
    inkW = 0;
    inkLeft = 0;
    TTF_Font* f = fonts_[Num];
    if (!f) return;
    const std::string t = sanitize(Num, s);
    if (t.empty()) return;
    SDL_Color white{255, 255, 255, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, t.c_str(), white);
    if (!surf) return;
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(surf);
    if (!conv) return;
    if (SDL_LockSurface(conv) == 0) {
        int minx = conv->w;
        int maxx = -1;
        const int pitch = conv->pitch / 4;
        const Uint32* px = static_cast<const Uint32*>(conv->pixels);
        for (int yy = 0; yy < conv->h; ++yy) {
            for (int xx = 0; xx < conv->w; ++xx) {
                const Uint8 a = static_cast<Uint8>((px[yy * pitch + xx] >> 24) & 0xff);
                if (a > 16) {
                    if (xx < minx) minx = xx;
                    if (xx > maxx) maxx = xx;
                }
            }
        }
        SDL_UnlockSurface(conv);
        if (maxx >= minx) {
            inkW = maxx - minx + 1;
            inkLeft = minx;
        }
    }
    SDL_FreeSurface(conv);
}
int TextRenderer::textW(const std::string& s) { int w, h; measure(Txt, s, w, h); return w; }
int TextRenderer::tinyW(const std::string& s) { int w, h; measure(Small, s, w, h); return w; }
int TextRenderer::midW(const std::string& s) { int w, h; measure(Mid, s, w, h); return w; }
int TextRenderer::letterW(const std::string& s) { int w, h; measure(Big, s, w, h); return w; }
int TextRenderer::pixelW(const std::string& s) { int w, h; measure(Pixel, s, w, h); return w; }
int TextRenderer::numberH() const { return TTF_FontHeight(fonts_[Num]); }
int TextRenderer::pixelBarH() const { return fonts_[PixelBar] ? TTF_FontHeight(fonts_[PixelBar]) : 16; }
int TextRenderer::syncBarH() const { return fonts_[SyncBar] ? TTF_FontHeight(fonts_[SyncBar]) : 26; }
int TextRenderer::textH() const { return TTF_FontHeight(fonts_[Txt]); }
int TextRenderer::tinyH() const { return TTF_FontHeight(fonts_[Small]); }
int TextRenderer::midH() const { return TTF_FontHeight(fonts_[Mid]); }
int TextRenderer::letterH() const { return TTF_FontHeight(fonts_[Big]); }
int TextRenderer::pixelH() const { return fonts_[Pixel] ? TTF_FontHeight(fonts_[Pixel]) : 16; }

bool TextRenderer::pixelMask(const std::string& s, std::vector<unsigned char>& out, int& w,
                             int& h) {
    out.clear();
    w = 0;
    h = 0;
    TTF_Font* f = fonts_[Pixel];
    if (!f || !ren_) return false;
    const std::string t = sanitize(Pixel, s);
    if (t.empty()) return false;
    SDL_Color white{255, 255, 255, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, t.c_str(), white);
    if (!surf) return false;
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(surf);
    if (!conv) return false;
    w = conv->w;
    h = conv->h;
    out.assign(static_cast<size_t>(w) * h, 0);
    if (SDL_LockSurface(conv) == 0) {
        const int pitch = conv->pitch / 4;
        const Uint32* px = static_cast<const Uint32*>(conv->pixels);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const Uint8 a = static_cast<Uint8>((px[y * pitch + x] >> 24) & 0xff);
                if (a > 110) out[static_cast<size_t>(y) * w + x] = 1;
            }
        }
        SDL_UnlockSurface(conv);
    }
    SDL_FreeSurface(conv);
    return true;
}

} // namespace dj
