#pragma once

struct SDL_Renderer;

namespace dj {
namespace text {

// Embedded 5x7 bitmap font. Lowercase input is folded to uppercase.
int width(const char* s, int scale);
int height(int scale);

void draw(SDL_Renderer* r, const char* s, int x, int y, int scale,
          int cr, int cg, int cb, int ca);

// Like draw(), but alpha fades to 0 outside [centerX-inner, centerX+inner]
// and reaches 0 at centerX +/- outer (horizontal edge fade for marquees).
void drawFaded(SDL_Renderer* r, const char* s, int x, int y, int scale,
               int cr, int cg, int cb, int centerX, int inner, int outer);

} // namespace text
} // namespace dj
