#include "View.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "Font.h"
#include "TextRenderer.h"
#include "Theme.h"
#include "core/IAudioEngine.h"

namespace dj {
namespace ui {

namespace {

// Must match kScratchBlock / kDubBlock in App.cpp.
constexpr int kScratchBlockView = 7;
constexpr int kDubBlockView = 1;
constexpr int kBreaksBlockView = 1;

SDL_Color sc(theme::Rgb c) { return SDL_Color{c.r, c.g, c.b, 255}; }

void setColor(SDL_Renderer* r, theme::Rgb c, int a = 255) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, static_cast<Uint8>(a));
}

void fillRect(SDL_Renderer* r, Rect rc, theme::Rgb c) {
    setColor(r, c);
    SDL_Rect s{rc.x, rc.y, rc.w, rc.h};
    SDL_RenderFillRect(r, &s);
}

void drawBorder(SDL_Renderer* r, Rect rc, theme::Rgb c) {
    setColor(r, c);
    SDL_Rect s{rc.x, rc.y, rc.w, rc.h};
    SDL_RenderDrawRect(r, &s);
}

// Thick black cursor box used while navigating the 3x3 grid (before entering
// a block's function).
void drawCursorBox(SDL_Renderer* r, Rect rc) {
    constexpr int t = 3;
    fillRect(r, Rect{rc.x - t, rc.y - t, rc.w + 2 * t, t}, theme::text);
    fillRect(r, Rect{rc.x - t, rc.y + rc.h, rc.w + 2 * t, t}, theme::text);
    fillRect(r, Rect{rc.x - t, rc.y - t, t, rc.h + 2 * t}, theme::text);
    fillRect(r, Rect{rc.x + rc.w, rc.y - t, t, rc.h + 2 * t}, theme::text);
}

// Painter: uses DSEG when available, otherwise the built-in bitmap font.
// Below the watch bar all numbers use DSEG7 and all labels use DSEG14.
struct P {
    SDL_Renderer* r;
    TextRenderer& tr;

    void number(const std::string& s, int x, int y, theme::Rgb c) {
        if (tr.ok()) tr.number(s, x, y, sc(c));
        else text::draw(r, s.c_str(), x, y, 2, c.r, c.g, c.b, 255);
    }
    int numberW(const std::string& s) {
        return tr.ok() ? tr.numberW(s) : text::width(s.c_str(), 2);
    }
    void numberInk(const std::string& s, int& inkW, int& inkLeft) {
        if (tr.ok()) { tr.numberInk(s, inkW, inkLeft); }
        else { inkW = numberW(s); inkLeft = 0; }
    }
    int numberH() { return tr.ok() ? tr.numberH() : 14; }

    // PressStart2P at 16 px: captions in the lower panels.
    void pixel(const std::string& s, int x, int y, theme::Rgb c) {
        if (tr.ok()) tr.pixel(s, x, y, sc(c));
        else text::draw(r, s.c_str(), x, y, 2, c.r, c.g, c.b, 255);
    }
    int pixelW(const std::string& s) {
        return tr.ok() ? tr.pixelW(s) : text::width(s.c_str(), 2);
    }
    int pixelH() { return tr.ok() ? tr.pixelH() : text::height(2); }

    // PressStart2P at 21 px: watch-bar SYNC and the PLAY/CUE/SYNC cells.
    void syncbar(const std::string& s, int x, int y, theme::Rgb c) {
        if (tr.ok()) tr.syncBar(s, x, y, sc(c));
        else text::draw(r, s.c_str(), x, y, 3, c.r, c.g, c.b, 255);
    }
    int syncbarW(const std::string& s) {
        return tr.ok() ? tr.syncBarW(s) : text::width(s.c_str(), 3);
    }
    void syncbarInkBox(const std::string& s, int& inkW, int& inkLeft, int& inkTop,
                       int& inkH) {
        if (tr.ok()) { tr.syncBarInkBox(s, inkW, inkLeft, inkTop, inkH); }
        else { inkW = syncbarW(s); inkLeft = 0; inkTop = 0; inkH = syncbarH(); }
    }
    int syncbarH() { return tr.ok() ? tr.syncBarH() : 26; }
};

std::string fit(P& p, const std::string& s, int maxW) {
    std::string out = s;
    while (!out.empty() && p.pixelW(out) > maxW) out.pop_back();
    return out;
}

std::string fmtDb(float db) {
    if (std::fabs(db) < 0.5f) return "0";
    char b[16];
    std::snprintf(b, sizeof b, "%.0f", db);
    return b;
}

// One metric cell: caption, large DSEG7 readout, and a small indicator bar.
// Cursor = black outline; active/control = full black inversion.
void drawMetricCell(SDL_Renderer* r, P& p, Rect box, const char* label,
                    const std::string& value, float norm, bool bipolar,
                    bool cursor, bool active) {
    const theme::Rgb face  = active ? theme::text : theme::panel;
    const theme::Rgb fg    = active ? theme::bg : theme::text;
    const theme::Rgb sub   = active ? theme::bg : theme::textDim;
    const theme::Rgb track = active ? theme::textDim : theme::slider;

    if (active) {
        fillRect(r, Rect{box.x - 3, box.y - 3, box.w + 6, box.h + 6}, theme::text);
    }
    fillRect(r, box, face);
    drawBorder(r, box, active ? theme::bg : theme::textDim);
    if (cursor && !active) drawCursorBox(r, box);

    const int lw = p.pixelW(label);
    p.pixel(label, box.x + (box.w - lw) / 2, box.y + 3, sub);

    const int vw = p.numberW(value);
    const int vy = box.y + (box.h - p.numberH()) / 2 + 1;
    p.number(value, box.x + (box.w - vw) / 2, vy, fg);

    const int barX = box.x + 8;
    const int barY = box.y + box.h - 13;
    const int barW = box.w - 16;
    const int barH = 6;
    fillRect(r, Rect{barX, barY, barW, barH}, track);

    norm = std::clamp(norm, 0.0f, 1.0f);
    if (bipolar) {
        const int cxp = barX + barW / 2;
        const int hxp = barX + static_cast<int>(norm * (barW - 1));
        const int x0 = std::min(cxp, hxp);
        const int x1 = std::max(cxp, hxp);
        if (x1 > x0) fillRect(r, Rect{x0, barY, x1 - x0, barH}, fg);
        fillRect(r, Rect{cxp - 1, barY - 1, 2, barH + 2}, sub);  // unity tick
    } else {
        const int w = static_cast<int>(norm * barW);
        if (w > 0) fillRect(r, Rect{barX, barY, w, barH}, fg);
    }
}

// Deck B break pad. Hold R3 while this block is selected to loop a random
// tempo-matched jungle break.
void drawBreaksPad(SDL_Renderer* r, P& p, Rect box, bool cursor,
                   const DeckSnapshot& s) {
    const bool playing = s.breakActive;
    const theme::Rgb face = playing ? theme::text : theme::panel;
    const theme::Rgb fg   = playing ? theme::bg : theme::text;
    const theme::Rgb sub  = playing ? theme::bg : theme::textDim;

    fillRect(r, box, face);
    drawBorder(r, box, playing ? theme::bg : theme::textDim);
    if (cursor) drawCursorBox(r, box);

    const char* cap = "BREAKS";
    const int cw = p.pixelW(cap);
    p.pixel(cap, box.x + (box.w - cw) / 2, box.y + 3, sub);

    if (s.breakCount <= 0) {
        const char* m = "EMPTY";
        p.pixel(m, box.x + (box.w - p.pixelW(m)) / 2, box.y + 24, fg);
        const char* n = "ADD FILES";
        p.pixel(n, box.x + (box.w - p.pixelW(n)) / 2, box.y + 44, sub);
        return;
    }
    if (s.breakLoading) {
        const char* m = "LOAD";
        p.pixel(m, box.x + (box.w - p.pixelW(m)) / 2, box.y + 28, fg);
        return;
    }
    if (playing) {
        const char* m = "PLAY";
        p.pixel(m, box.x + (box.w - p.pixelW(m)) / 2, box.y + 20, fg);
        char b[16];
        std::snprintf(b, sizeof b, "%.0f", s.breakBpm);
        const int bw = p.numberW(b);
        p.number(b, box.x + (box.w - bw) / 2, box.y + 38, fg);
        std::string name = s.breakName;
        const size_t dot = name.find_last_of('.');
        if (dot != std::string::npos) name = name.substr(0, dot);
        for (char& c : name) if (c == '_' || c == '-') c = ' ';
        name = fit(p, name, box.w - 8);
        if (!name.empty())
            p.pixel(name, box.x + (box.w - p.pixelW(name)) / 2, box.y + 56, sub);
        return;
    }
    const char* m = "HOLD";
    p.pixel(m, box.x + (box.w - p.pixelW(m)) / 2, box.y + 24, fg);
    const char* n = "R3";
    p.pixel(n, box.x + (box.w - p.pixelW(n)) / 2, box.y + 44, sub);
}

// Filter block: stick left = low-pass, centre = open, right = high-pass.
// The small padlock appears when the filter was latched with L3/R3.
void drawFilterBlock(SDL_Renderer* r, P& p, Rect box, bool cursor, bool active,
                     float filter, float delay, float reverb, bool locked) {
    const theme::Rgb face  = active ? theme::text : theme::panel;
    const theme::Rgb fg    = active ? theme::bg : theme::text;
    const theme::Rgb sub   = active ? theme::bg : theme::textDim;
    const theme::Rgb track = active ? theme::textDim : theme::slider;

    if (active) fillRect(r, Rect{box.x - 3, box.y - 3, box.w + 6, box.h + 6}, theme::text);
    fillRect(r, box, face);
    drawBorder(r, box, active ? theme::bg : theme::textDim);
    if (cursor && !active) drawCursorBox(r, box);

    const char* lbl = "FILTER";
    const int lw = p.pixelW(lbl);
    p.pixel(lbl, box.x + (box.w - lw) / 2, box.y + 3, sub);

    const float f = std::clamp(filter, -1.0f, 1.0f);
    const bool open = std::fabs(f) < 0.01f;
    const char* val = open ? "OPEN" : (f < 0.0f ? "LP" : "HP");
    const int vw = p.pixelW(val);
    p.pixel(val, box.x + (box.w - vw) / 2, box.y + 24, fg);

    // Horizontal filter bar.
    const int barX = box.x + 8;
    const int barY = box.y + box.h - 13;
    const int barW = box.w - 16;
    const int barH = 6;
    fillRect(r, Rect{barX, barY, barW, barH}, track);
    const int cxp = barX + barW / 2;
    if (!open) {
        const float norm = (f + 1.0f) * 0.5f;
        const int hxp = barX + static_cast<int>(norm * (barW - 1));
        const int x0 = std::min(cxp, hxp);
        const int x1 = std::max(cxp, hxp);
        if (x1 > x0) fillRect(r, Rect{x0, barY, x1 - x0, barH}, fg);
    }
    fillRect(r, Rect{cxp - 1, barY - 1, 2, barH + 2}, sub);

    // Vertical delay (up) / reverb (down) bar on the right.
    const int vx = box.x + box.w - 12;
    const int vy0 = box.y + 20, vy1 = box.y + box.h - 18;
    const int vcy = (vy0 + vy1) / 2;
    fillRect(r, Rect{vx, vy0, 5, vy1 - vy0}, track);
    fillRect(r, Rect{vx - 1, vcy - 1, 7, 2}, sub);
    const float d = std::clamp(delay, 0.0f, 1.0f);
    const float rv = std::clamp(reverb, 0.0f, 1.0f);
    const int dh = static_cast<int>(d * (vcy - vy0));
    if (dh > 0) fillRect(r, Rect{vx, vcy - dh, 5, dh}, fg);
    const int rh = static_cast<int>(rv * (vy1 - vcy));
    if (rh > 0) fillRect(r, Rect{vx, vcy, 5, rh}, fg);
    p.pixel("D", vx, vy0 - 14, sub);
    p.pixel("R", vx, vy1 + 1, sub);

    if (locked) {
        const int lx = box.x + box.w - 10, ly = box.y + 1;
        fillRect(r, Rect{lx, ly + 3, 7, 6}, fg);
        fillRect(r, Rect{lx + 1, ly, 2, 3}, fg);
        fillRect(r, Rect{lx + 4, ly, 2, 3}, fg);
        fillRect(r, Rect{lx + 1, ly - 1, 5, 2}, fg);
        fillRect(r, Rect{lx + 3, ly + 4, 1, 2}, face);
    }
}

// Bipolar vertical volume fader. It is a two-row grid block: the active state
// inverts the whole block; cursor state draws a black outline.
void drawDeckFader(SDL_Renderer* r, P& p, Rect hit, float vol, bool cursor,
                   bool active, bool muted) {
    const theme::Rgb face = active ? theme::text : theme::panel;
    fillRect(r, hit, face);
    drawBorder(r, hit, active ? theme::bg : theme::textDim);
    if (cursor && !active) drawCursorBox(r, hit);

    const theme::Rgb edge = active ? theme::bg : theme::textDim;
    const theme::Rgb ink = active ? theme::bg : theme::text;
    const theme::Rgb railFill = active ? theme::textDim : theme::slider;
    const theme::Rgb seg = active ? theme::bg : theme::textDim;
    const theme::Rgb capBody = active ? theme::bg : theme::text;
    const theme::Rgb capGrip = active ? theme::text : theme::bg;

    const char* lbl = muted ? "MUTE" : "VOL";
    const int lw = p.pixelW(lbl);
    p.pixel(lbl, hit.x + (hit.w - lw) / 2, hit.y + 3,
            active ? theme::bg : theme::textDim);

    const int cx = hit.x + hit.w / 2;
    const int top = hit.y + 22;
    const int bot = hit.y + hit.h - 10;
    const int h = bot - top;
    if (h <= 4) return;

    // Slim rail with a centre detent.
    const int railW = 8;
    const Rect rail{cx - railW / 2, top, railW, h};
    fillRect(r, rail, railFill);
    drawBorder(r, rail, edge);

    const int cy = top + h / 2;
    fillRect(r, Rect{cx - 12, cy - 1, 24, 2}, edge);
    fillRect(r, Rect{cx - 12, cy - 4, 2, 8}, edge);
    fillRect(r, Rect{cx + 10, cy - 4, 2, 8}, edge);

    const float v = std::clamp(vol / 2.0f, 0.0f, 1.0f);
    const int capY = top + static_cast<int>((1.0f - v) * (h - 1));

    // Segmented level inside the rail (LCD bargraph feel).
    const int lo = std::min(cy, capY);
    const int hi = std::max(cy, capY);
    for (int y = lo + 3; y + 3 <= hi; y += 7) {
        fillRect(r, Rect{cx - 2, y, 4, 4}, seg);
    }

    // Fader cap: body plus grip slot, small side ears.
    fillRect(r, Rect{cx - 17, capY - 7, 34, 14}, capBody);
    fillRect(r, Rect{cx - 11, capY - 1, 22, 2}, capGrip);
    fillRect(r, Rect{cx - 21, capY - 1, 4, 2}, edge);
    fillRect(r, Rect{cx + 17, capY - 1, 4, 2}, edge);
}

float normDb(float db) { return (db + 12.0f) / 24.0f; }

// Scratch pad block. In control mode a stick flick fires a scratch; the pad
// inverts its centre band and names the gesture while one is sounding.
void drawScratchPad(SDL_Renderer* r, P& p, Rect box, bool cursor, bool active,
                    bool scratching, int dir) {
    const theme::Rgb face = active ? theme::text : theme::panel;
    const theme::Rgb fg   = active ? theme::bg : theme::text;
    const theme::Rgb sub  = active ? theme::bg : theme::textDim;

    if (active) fillRect(r, Rect{box.x - 3, box.y - 3, box.w + 6, box.h + 6}, theme::text);
    fillRect(r, box, face);
    drawBorder(r, box, active ? theme::bg : theme::textDim);
    if (cursor && !active) drawCursorBox(r, box);

    const char* cap = "SCR";
    const int cw = p.pixelW(cap);
    p.pixel(cap, box.x + (box.w - cw) / 2, box.y + 4, sub);

    const char* msg = "FLICK";
    theme::Rgb msgInk = fg;
    if (scratching) {
        static const char* names[4] = {"BABY", "CHIRP", "REV", "FLARE"};
        msg = names[dir & 3];
        const int bandY = box.y + box.h / 2 - 10;
        fillRect(r, Rect{box.x + 6, bandY, box.w - 12, 20},
                 active ? theme::bg : theme::text);
        msgInk = active ? theme::text : theme::bg;
    }
    const int mw = p.pixelW(msg);
    const int my = box.y + box.h / 2 - p.pixelH() / 2;
    p.pixel(msg, box.x + (box.w - mw) / 2, my, msgInk);
}

// Dub siren pad (deck A). Shows the held direction while it sounds.
void drawDubPad(SDL_Renderer* r, P& p, Rect box, bool cursor, bool active,
                bool sounding, int dir) {
    const theme::Rgb face = active ? theme::text : theme::panel;
    const theme::Rgb fg   = active ? theme::bg : theme::text;
    const theme::Rgb sub  = active ? theme::bg : theme::textDim;

    if (active) fillRect(r, Rect{box.x - 3, box.y - 3, box.w + 6, box.h + 6}, theme::text);
    fillRect(r, box, face);
    drawBorder(r, box, active ? theme::bg : theme::textDim);
    if (cursor && !active) drawCursorBox(r, box);

    const char* cap = "DUB";
    const int cw = p.pixelW(cap);
    p.pixel(cap, box.x + (box.w - cw) / 2, box.y + 4, sub);

    const char* msg = "HOLD";
    theme::Rgb msgInk = fg;
    if (sounding) {
        static const char* names[4] = {"UP", "DN", "LF", "RT"};
        msg = names[(dir < 0 ? 0 : dir) & 3];
        const int bandY = box.y + box.h / 2 - 10;
        fillRect(r, Rect{box.x + 6, bandY, box.w - 12, 20},
                 active ? theme::bg : theme::text);
        msgInk = active ? theme::text : theme::bg;
    }
    const int mw = p.pixelW(msg);
    const int my = box.y + box.h / 2 - p.pixelH() / 2;
    p.pixel(msg, box.x + (box.w - mw) / 2, my, msgInk);
}

// Scrolling, zoomed waveform: fixed playhead at the strip centre, waveform
// sliding left->right under it. Mirrored up (top half = deck A) / down (bottom
// half = deck B) from the shared centerline, with beat + downbeat lines.
void drawWave(SDL_Renderer* r, const DeckSnapshot& s, Rect wave, bool top) {
    fillRect(r, wave, theme::knobFace);
    if (!(s.peaks && !s.peaks->empty()) || s.duration <= 0.0) return;

    const double pxPerSec = pxPerAudioSecond(s.tempo) *
                            (static_cast<double>(wave.w) / theme::W);
    const double cx = wave.x + wave.w / 2.0;            // fixed playhead column
    const int base = top ? (wave.y + wave.h) : wave.y;  // shared centerline
    const int span = wave.h - 4;
    const int buckets = static_cast<int>(s.peaks->size());

    static thread_local std::vector<float> peakPx, rmsPx, smooth;
    peakPx.assign(wave.w, 0.0f);
    rmsPx.assign(wave.w, 0.0f);
    for (int px = 0; px < wave.w; ++px) {
        const double t = s.position + (px + 0.5 - wave.w / 2.0) / pxPerSec;
        if (t < 0.0 || t > s.duration) continue;
        long long b = static_cast<long long>(t / s.duration * buckets);
        if (b < 0) b = 0;
        if (b >= buckets) b = buckets - 1;
        const WaveformPeak& p = (*s.peaks)[b];
        peakPx[px] = std::max(std::fabs(p.high), std::fabs(p.low));
        rmsPx[px] = p.rms;
    }

    // Light horizontal smoothing so the envelope reads as a solid shape.
    smooth = peakPx;
    for (int px = 1; px + 1 < wave.w; ++px) {
        smooth[px] = 0.25f * peakPx[px - 1] + 0.5f * peakPx[px] + 0.25f * peakPx[px + 1];
    }

    for (int px = 0; px < wave.w; ++px) {
        if (smooth[px] <= 0.0f && rmsPx[px] <= 0.0f) continue;
        const int x = wave.x + px;
        const int hPeak = std::max(1, static_cast<int>(smooth[px] * span));
        const int hRms = static_cast<int>(rmsPx[px] * span);

        setColor(r, theme::textDim);
        if (top) SDL_RenderDrawLine(r, x, base, x, base - hPeak);
        else     SDL_RenderDrawLine(r, x, base, x, base + hPeak);

        if (hRms > 0) {
            setColor(r, theme::text);
            if (top) SDL_RenderDrawLine(r, x, base, x, base - hRms);
            else     SDL_RenderDrawLine(r, x, base, x, base + hRms);
        }
    }

    if (s.grid && !s.grid->beats.empty()) {
        for (int i = 0; i < static_cast<int>(s.grid->beats.size()); ++i) {
            const double xd = cx + (s.grid->beats[i] - s.position) * pxPerSec;
            if (xd < wave.x || xd >= wave.x + wave.w) continue;
            const int x = static_cast<int>(xd);
            const int px = x - wave.x;
            if (px < 0 || px >= wave.w) continue;
            const int hPeak = std::max(0, static_cast<int>(smooth[px] * span));
            const int lo = wave.y;
            const int hi = wave.y + wave.h - 1;
            // Invert against the waveform: light over the dark peak body, dark
            // over the empty background, so the line stays visible either way.
            if (top) {
                const int darkTop = std::max(lo, base - hPeak);
                const int darkBot = std::min(hi, base);
                setColor(r, theme::bg);
                if (darkTop <= darkBot) SDL_RenderDrawLine(r, x, darkTop, x, darkBot);
                const int lightBot = std::min(hi, base - hPeak - 1);
                setColor(r, theme::text);
                if (lo <= lightBot) SDL_RenderDrawLine(r, x, lo, x, lightBot);
            } else {
                const int darkTop = std::max(lo, base);
                const int darkBot = std::min(hi, base + hPeak);
                setColor(r, theme::bg);
                if (darkTop <= darkBot) SDL_RenderDrawLine(r, x, darkTop, x, darkBot);
                const int lightTop = std::max(lo, base + hPeak + 1);
                setColor(r, theme::text);
                if (lightTop <= hi) SDL_RenderDrawLine(r, x, lightTop, x, hi);
            }
        }
    }

    if (s.hasCue) {
        const double xd = cx + (s.cuePos - s.position) * pxPerSec;
        if (xd >= wave.x && xd < wave.x + wave.w) {
            setColor(r, theme::accentC);
            const int x = static_cast<int>(xd);
            SDL_RenderDrawLine(r, x, wave.y, x, wave.y + wave.h - 1);
        }
    }

    // The L1/L2 (or R1/R2) loop is shown by inverting the waveform colours in
    // that section: green background becomes black, the black peak body becomes
    // green, and the dark-green outer peak stays dark green.
    if (s.loopActive && s.loopEnd > s.loopStart) {
        const double xa = cx + (s.loopStart - s.position) * pxPerSec;
        const double xb = cx + (s.loopEnd - s.position) * pxPerSec;
        int x0 = static_cast<int>(std::lround(xa));
        int x1 = static_cast<int>(std::lround(xb));
        const int rx0 = std::max(wave.x, x0);
        const int rx1 = std::min(wave.x + wave.w - 1, x1);
        if (xb >= wave.x && xa < wave.x + wave.w && rx1 >= rx0) {
            const int lw = rx1 - rx0 + 1;
            SDL_Rect clip{rx0, wave.y, lw, wave.h};
            SDL_RenderSetClipRect(r, &clip);
            fillRect(r, Rect{rx0, wave.y, lw, wave.h}, theme::text);
            for (int x = rx0; x <= rx1; ++x) {
                const int px = x - wave.x;
                if (px < 0 || px >= wave.w) continue;
                if (smooth[px] <= 0.0f && rmsPx[px] <= 0.0f) continue;
                const int hPeak = std::max(1, static_cast<int>(smooth[px] * span));
                const int hRms = static_cast<int>(rmsPx[px] * span);
                setColor(r, theme::textDim);
                if (top) SDL_RenderDrawLine(r, x, base, x, base - hPeak);
                else     SDL_RenderDrawLine(r, x, base, x, base + hPeak);
                if (hRms > 0) {
                    setColor(r, theme::bg);
                    if (top) SDL_RenderDrawLine(r, x, base, x, base - hRms);
                    else     SDL_RenderDrawLine(r, x, base, x, base + hRms);
                }
            }
            SDL_RenderSetClipRect(r, nullptr);
        }
    }
}

// Per-column waveform peak height (in pixels), used to decide which parts of the
// title text sit over the dark waveform and must be drawn light.
std::vector<int> columnPeaks(const DeckSnapshot& s, Rect wave) {
    std::vector<int> h(wave.w, 0);
    if (!(s.peaks && !s.peaks->empty()) || s.duration <= 0.0) return h;
    const double pxPerSec = pxPerAudioSecond(s.tempo) *
                            (static_cast<double>(wave.w) / theme::W);
    const int span = wave.h - 4;
    const int buckets = static_cast<int>(s.peaks->size());
    std::vector<float> peak(wave.w, 0.0f);
    for (int px = 0; px < wave.w; ++px) {
        const double t = s.position + (px + 0.5 - wave.w / 2.0) / pxPerSec;
        if (t < 0.0 || t > s.duration) continue;
        long long b = static_cast<long long>(t / s.duration * buckets);
        if (b < 0) b = 0;
        if (b >= buckets) b = buckets - 1;
        const WaveformPeak& p = (*s.peaks)[b];
        peak[px] = std::max(std::fabs(p.high), std::fabs(p.low));
    }
    std::vector<float> smooth = peak;
    for (int px = 1; px + 1 < wave.w; ++px) {
        smooth[px] = 0.25f * peak[px - 1] + 0.5f * peak[px] + 0.25f * peak[px + 1];
    }
    for (int px = 0; px < wave.w; ++px) {
        h[px] = std::max(0, static_cast<int>(smooth[px] * span));
    }
    return h;
}

// Bottom-middle slip-roll pad. While L3/R3 is held the audio rolls and the
// live playhead keeps moving; releasing catches back up to it.
void drawSlipPad(SDL_Renderer* r, P& p, Rect box, bool cursor, bool active,
                 bool rolling) {
    const theme::Rgb face = active ? theme::text : theme::panel;
    const theme::Rgb fg   = active ? theme::bg : theme::text;
    const theme::Rgb sub  = active ? theme::bg : theme::textDim;

    fillRect(r, box, face);
    drawBorder(r, box, active ? theme::bg : theme::textDim);
    if (cursor && !active) drawCursorBox(r, box);

    const char* cap = "SLIP";
    const int cw = p.pixelW(cap);
    p.pixel(cap, box.x + (box.w - cw) / 2, box.y + 3, sub);

    const char* m = rolling ? "ROLL" : "HOLD";
    p.pixel(m, box.x + (box.w - p.pixelW(m)) / 2, box.y + 22, fg);
    const char* d = "L3/R3";
    p.pixel(d, box.x + (box.w - p.pixelW(d)) / 2, box.y + 42, sub);
    const char* n = rolling ? "1/8 1/4 1/2 1" : "STICK = LENGTH";
    if (p.pixelW(n) <= box.w - 6)
        p.pixel(n, box.x + (box.w - p.pixelW(n)) / 2, box.y + 58, sub);
}

void drawDeck(SDL_Renderer* r, P& p, const DeckSnapshot& s, const DeckLayout& L,
              int idx, int cursorBlock, bool active, bool muted) {
    drawWave(r, s, L.wave, idx == 0);

    const std::string values[3] = {fmtDb(s.eqLow), fmtDb(s.eqMid), fmtDb(s.eqHigh)};
    const char* labels[3] = {"LOW", "MID", "HIGH"};
    const float norms[3] = {normDb(s.eqLow), normDb(s.eqMid), normDb(s.eqHigh)};

    auto drawBlock = [&](Rect box, int block, int band) {
        const bool blockActive = active && cursorBlock == block;
        const bool blockCursor = !active && cursorBlock == block;
        if (band >= 0) {
            drawMetricCell(r, p, box, labels[band], values[band], norms[band],
                           band < 3, blockCursor, blockActive);
        } else {
            fillRect(r, box, blockActive ? theme::text : theme::panel);
            drawBorder(r, box, blockActive ? theme::bg : theme::textDim);
            if (blockCursor) drawCursorBox(r, box);
        }
    };

    // Layout: left column HIGH / MID / LOW, centre FILTER, right fader.
    drawBlock(L.cell[0], 0, 2);     // HIGH
    if (idx == 0) {
        drawDubPad(r, p, L.cell[1], !active && cursorBlock == kDubBlockView,
                   active && cursorBlock == kDubBlockView,
                   s.dubActive, s.dubDir);
    } else {
        drawBreaksPad(r, p, L.cell[1],
                      !active && cursorBlock == kBreaksBlockView, s);
    }
    drawBlock(L.cell[2], 3, 1);     // MID
    drawFilterBlock(r, p, L.cell[3], !active && cursorBlock == 4,
                    active && cursorBlock == 4, s.filter, s.delay, s.reverb,
                    s.filterLocked);
    drawBlock(L.footer[0], 5, 0);   // LOW
    drawSlipPad(r, p, L.footer[1], !active && cursorBlock == 6,
                active && cursorBlock == 6, s.slipActive);
    drawScratchPad(r, p, L.footer[2],
                   !active && cursorBlock == kScratchBlockView,
                   active && cursorBlock == kScratchBlockView,
                   s.scratching, s.scratchDir);

    drawDeckFader(r, p, L.volFader, s.volume, !active && cursorBlock == 2,
                  active && cursorBlock == 2, muted);
}

} // namespace

void draw(SDL_Renderer* r, const DeckSnapshot& deckA, const DeckSnapshot& deckB,
          Layout& L, TextRenderer& tr, float outputLevel, bool limiting,
          const std::string& error, int cursorA, bool activeA, int cursorB,
          bool activeB, bool muteA, bool muteB) {
    setColor(r, theme::bg);
    SDL_RenderClear(r);

    P p{r, tr};
    const DeckSnapshot* decks[2] = {&deckA, &deckB};

    // One strip: deck A on the top half, deck B on the bottom half, mirrored
    // about the split so together they read as a single waveform.
    drawDeck(r, p, deckA, L.deck[0], 0, cursorA, activeA, muteA);
    drawDeck(r, p, deckB, L.deck[1], 1, cursorB, activeB, muteB);

    // Full-width watch bar: current time | A:B BPM | current time.
    {
        const int barY = 160, barH = 46;
        fillRect(r, Rect{0, barY, theme::W, barH}, theme::text);

        const int th = p.numberH();
        const int ty = barY + (barH - th) / 2;

        char times[2][16], bpms[2][16];
        for (int i = 0; i < 2; ++i) {
            const DeckSnapshot& s = *decks[i];
            const int cur = static_cast<int>(s.position);
            std::snprintf(times[i], sizeof times[i], "%d:%02d", cur / 60, cur % 60);
            if (s.loaded && s.grid) {
                std::snprintf(bpms[i], sizeof bpms[i], "%.2f", s.bpm * s.tempo);
            } else {
                std::snprintf(bpms[i], sizeof bpms[i], "--");
            }
        }

        int t0W = 0, t0L = 0, t1W = 0, t1L = 0;
        p.numberInk(times[0], t0W, t0L);
        p.numberInk(times[1], t1W, t1L);
        p.number(times[0], 8 - t0L, ty, theme::bg);
        p.number(times[1], (theme::W - 8) - (t1L + t1W), ty, theme::bg);

        int aW = 0, aL = 0, cW = 0, cL = 0, bW = 0, bL = 0;
        p.numberInk(bpms[0], aW, aL);
        p.numberInk(":", cW, cL);
        p.numberInk(bpms[1], bW, bL);

        const int gap = 6;
        const int cDrawX = theme::W / 2 - cW / 2 - cL; // colon ink centred at x=320
        p.number(":", cDrawX, ty, theme::bg);

        const int aDrawX = (cDrawX + cL - gap) - aW - aL;
        p.number(bpms[0], aDrawX, ty, theme::bg);

        const int bDrawX = (cDrawX + cL + cW + gap) - bL;
        p.number(bpms[1], bDrawX, ty, theme::bg);

        // SYNC buttons sit in the gap between each side's time and its BPM,
        // drawn at the same size as the BPM digits.
        const int leftGapMid = ((8 + t0W) + (aDrawX + aL)) / 2;
        const int rightGapMid = ((bDrawX + bL + bW) + (theme::W - 8 - t1W)) / 2;
        const char* syncLbl = "SYNC";
        int sw = 0, sl = 0, st = 0, sh = 0;
        p.syncbarInkBox(syncLbl, sw, sl, st, sh);
        const int sy = barY + (barH - sh) / 2 - st;  // centre the visible ink
        const int mids[2] = {leftGapMid, rightGapMid};
        for (int i = 0; i < 2; ++i) {
            const int sx = mids[i] - sl - sw / 2;  // centre the visible ink on the gap
            const bool on = decks[i]->synced;
            if (on) {
                fillRect(r, Rect{sx + sl - 6, sy + st - 2, sw + 12, sh + 4}, theme::bg);
                p.syncbar(syncLbl, sx, sy, theme::text);
            } else {
                p.syncbar(syncLbl, sx, sy, theme::bg);
            }
            L.barSync[i] = Rect{sx + sl - 8, barY, sw + 16, barH};
        }
    }

    // Fixed center playhead spanning the whole strip.
    setColor(r, theme::text);
    SDL_RenderDrawLine(r, theme::W / 2, 0, theme::W / 2, L.waveStrip.h - 1);
    SDL_RenderDrawLine(r, theme::W / 2 + 1, 0, theme::W / 2 + 1, L.waveStrip.h - 1);

    // Title text: drawn directly over the waveform (no solid band) using the
    // pixel-font glyph mask. Glyph pixels over the dark waveform are drawn green
    // and those over the green background are drawn black, so the name inverts
    // whatever is behind it instead of covering it.
    {
        const int bandH = 20;
        struct MaskCache {
            std::string name;
            std::vector<unsigned char> px;
            int w = 0, h = 0;
        };
        static MaskCache mcache[2];
        for (int i = 0; i < 2; ++i) {
            const DeckSnapshot& s = *decks[i];
            if (!s.loaded) continue;
            const std::string& nm = s.name;
            MaskCache& mc = mcache[i];
            if (mc.name != nm || mc.px.empty()) {
                mc.name = nm;
                mc.px.clear();
                mc.w = mc.h = 0;
                std::vector<unsigned char> m;
                int w = 0, h = 0;
                if (tr.ok() && tr.pixelMask(nm, m, w, h) && w > 0 && h > 0) {
                    mc.px = std::move(m);
                    mc.w = w;
                    mc.h = h;
                }
            }
            if (mc.px.empty()) continue;
            const int tw = mc.w;
            const int th = mc.h;
            const int by = (i == 0) ? 0 : (160 - bandH);
            const int ty = by + (bandH - th) / 2;
            const int gap = 64;
            const int period = tw + gap;
            const double secs = SDL_GetTicks() / 1000.0;
            const int off = static_cast<int>(std::fmod(secs * 40.0, static_cast<double>(period)));
            const int base = theme::W / 2 - tw / 2;
            const std::vector<int> heights = columnPeaks(s, L.deck[i].wave);
            const int splitBase = 80;  // shared centreline of the whole strip

            for (int k = 0; k < 2; ++k) {
                const int ox = base + off - k * period;
                for (int mx = 0; mx < tw; ++mx) {
                    const int sx = ox + mx;
                    if (sx < 0 || sx >= theme::W) continue;
                    const int hgt = heights[sx];
                    const unsigned char* col = mc.px.data() + mx;
                    int my = 0;
                    while (my < th) {
                        while (my < th && !col[static_cast<size_t>(my) * tw]) ++my;
                        if (my >= th) break;
                        const int r0 = my;
                        while (my < th && col[static_cast<size_t>(my) * tw]) ++my;
                        const int r1 = my - 1;
                        const int y0 = ty + r0;
                        const int y1 = ty + r1;
                        if (i == 0) {
                            const int thr = splitBase - hgt;  // wave spans [thr, 80]
                            const int gStart = std::max(y0, thr);
                            if (gStart <= y1) {
                                setColor(r, theme::bg);
                                SDL_RenderDrawLine(r, sx, gStart, sx, y1);
                            }
                            const int bEnd = std::min(y1, thr - 1);
                            if (y0 <= bEnd) {
                                setColor(r, theme::text);
                                SDL_RenderDrawLine(r, sx, y0, sx, bEnd);
                            }
                        } else {
                            const int thr = splitBase + hgt;  // wave spans [80, thr]
                            const int gEnd = std::min(y1, thr);
                            if (y0 <= gEnd) {
                                setColor(r, theme::bg);
                                SDL_RenderDrawLine(r, sx, y0, sx, gEnd);
                            }
                            const int bStart = std::max(y0, thr + 1);
                            if (bStart <= y1) {
                                setColor(r, theme::text);
                                SDL_RenderDrawLine(r, sx, bStart, sx, y1);
                            }
                        }
                    }
                }
            }
        }
    }

    // Master output meter: full-width strip flush with the bottom edge.
    {
        const float lv = std::clamp(outputLevel, 0.0f, 1.0f);

        fillRect(r, L.meter, theme::slider);
        int fw = static_cast<int>(L.meter.w * lv);
        if (limiting) fw = L.meter.w;
        if (fw > 0) {
            fillRect(r, Rect{L.meter.x, L.meter.y, fw, L.meter.h}, theme::text);
        }
        drawBorder(r, L.meter, limiting ? theme::text : theme::textDim);

        const int ty = L.meter.y + (L.meter.h - p.pixelH()) / 2;
        const char* outLbl = "OUT";
        p.pixel(outLbl, L.meter.x + 6, ty, theme::bg);

        if (limiting) {
            const char* lim = "LIMIT";
            const int lw = p.pixelW(lim);
            p.pixel(lim, L.meter.x + L.meter.w - lw - 6, ty, theme::bg);
        }
    }

    if (!error.empty()) {
        const std::string err = fit(p, error, L.error.w);
        p.pixel(err, L.error.x, L.error.y, theme::text);
    }
}

} // namespace ui
} // namespace dj
