#pragma once

#include <SDL_ttf.h>

#include <string>
#include <unordered_map>
#include <vector>

struct SDL_Renderer;
struct SDL_Texture;

namespace dj {

// Renders text with the bundled DSEG fonts (segmented "LCD" look).
//   number() -> DSEG7  (digits, ':', '.', '-') for readouts
//   text()   -> DSEG14 (letters + digits) for labels / buttons
//   tiny()   -> DSEG14 at a small size for knob captions
//   letter() -> DSEG14 at a large size for deck IDs
class TextRenderer {
public:
    TextRenderer() = default;
    ~TextRenderer();

    bool init(SDL_Renderer* r, const std::string& fontDir);
    void shutdown();
    bool ok() const { return ok_; }

    void number(const std::string& s, int x, int y, SDL_Color c);
    void pixelBar(const std::string& s, int x, int y, SDL_Color c);
    void syncBar(const std::string& s, int x, int y, SDL_Color c);
    void text(const std::string& s, int x, int y, SDL_Color c);
    void tiny(const std::string& s, int x, int y, SDL_Color c);
    void mid(const std::string& s, int x, int y, SDL_Color c);
    void letter(const std::string& s, int x, int y, SDL_Color c);
    void pixel(const std::string& s, int x, int y, SDL_Color c);

    int numberW(const std::string& s);
    // Ink bounding box of the numeric text (for precise optical centring).
    void numberInk(const std::string& s, int& inkW, int& inkLeft);
    int pixelBarW(const std::string& s);
    void pixelBarInk(const std::string& s, int& inkW, int& inkLeft);
    // Full ink box (for precise optical centring in both axes).
    void pixelBarInkBox(const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                        int& inkH);
    int syncBarW(const std::string& s);
    void syncBarInkBox(const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                       int& inkH);
    int textW(const std::string& s);
    int tinyW(const std::string& s);
    int midW(const std::string& s);
    int letterW(const std::string& s);
    int pixelW(const std::string& s);
    int numberH() const;
    int pixelBarH() const;
    int syncBarH() const;
    int textH() const;
    int tinyH() const;
    int midH() const;
    int letterH() const;
    int pixelH() const;

    // Binary coverage mask (1 byte per pixel) of the pixel-font text, used to
    // draw the title text inverted over the waveform.
    bool pixelMask(const std::string& s, std::vector<unsigned char>& out, int& w, int& h);

private:
    enum Face { Num = 0, Txt = 1, Small = 2, Big = 3, Mid = 4, Pixel = 5, PixelBar = 6, SyncBar = 7, FaceCount = 8 };

    void put(int face, const std::string& s, int x, int y, SDL_Color c);
    void measure(int face, const std::string& s, int& w, int& h);
    void inkBox(int face, const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                int& inkH);
    SDL_Texture* acquire(int face, const std::string& s, SDL_Color c, int& w, int& h);
    void clearCache();

    SDL_Renderer* ren_ = nullptr;
    TTF_Font* fonts_[FaceCount] = {nullptr, nullptr, nullptr, nullptr};
    std::unordered_map<std::string, SDL_Texture*> cache_;
    bool ok_ = false;
};

} // namespace dj
