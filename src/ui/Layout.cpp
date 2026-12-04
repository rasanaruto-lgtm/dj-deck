#include "Layout.h"

#include "Theme.h"

namespace dj {

namespace {

// Shared geometry for both deck panels. The screen is split into two equal
// 300 px panels with a 16 px central gutter (12 px outer margins).
constexpr int kMargin    = 12;
constexpr int kGutter    = 16;
constexpr int kDeckW     = 300;
constexpr int kContentY  = 210;
constexpr int kMeterH    = 18;
constexpr int kColGap    = 9;
constexpr int kRowGap    = 8;
constexpr int kGridBottomMargin = 8; // gap between the grid and the meter
constexpr int kCellW     = (kDeckW - 2 * kColGap) / 3;          // 94
constexpr int kRowH      = (theme::H - kMeterH - kContentY -
                            kGridBottomMargin - 2 * kRowGap) / 3; // 76

DeckLayout deckLayout(int index) {
    DeckLayout d;

    // Fixed waveform halves (top = deck A, bottom = deck B). Never redesigned.
    d.wave = (index == 0) ? Rect{0, 0, theme::W, 80} : Rect{0, 80, theme::W, 80};

    const int px = kMargin + index * (kDeckW + kGutter);
    const int pw = kDeckW;

    // Name and elapsed time already live in the fixed waveform/watch strip, so
    // the lower area starts straight into a 3x3 control grid. The fader is the
    // only control that spans two rows vertically.
    const int top = kContentY;
    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        d.cell[i] = Rect{px + col * (kCellW + kColGap),
                         top + row * (kRowH + kRowGap), kCellW, kRowH};
    }

    d.volFader = Rect{px + 2 * (kCellW + kColGap), top,
                      kCellW, 2 * kRowH + kRowGap};

    for (int i = 0; i < 3; ++i) {
        d.footer[i] = Rect{px + i * (kCellW + kColGap),
                           top + 2 * (kRowH + kRowGap), kCellW, kRowH};
    }
    return d;
}

} // namespace

Layout computeLayout() {
    Layout l;
    l.deck[0] = deckLayout(0);
    l.deck[1] = deckLayout(1);

    l.waveStrip = Rect{0, 0, theme::W, 160};

    // Master output meter is flush with the left, right and bottom edges.
    l.meter = Rect{0, theme::H - kMeterH, theme::W, kMeterH};
    // Status/error line sits just above the meter.
    l.error = Rect{kMargin, l.meter.y - 18, theme::W - 2 * kMargin, 16};
    return l;
}

} // namespace dj
