#pragma once

#include <string>

#include "Layout.h"

struct SDL_Renderer;

namespace dj {

class TextRenderer;
struct DeckSnapshot;

namespace ui {

// Pure view: depends only on plain snapshots. The engine is sampled once per
// frame by the caller, so the audio thread sees minimal UI mutex contention.
void draw(SDL_Renderer* r, const DeckSnapshot& a, const DeckSnapshot& b, Layout& layout,
          TextRenderer& tr, float outputLevel, bool limiting, const std::string& error,
          int cursorA, bool activeA, int cursorB, bool activeB, bool muteA, bool muteB);

} // namespace ui
} // namespace dj
