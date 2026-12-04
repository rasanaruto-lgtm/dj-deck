#pragma once

namespace dj {
namespace theme {

struct Rgb {
    unsigned char r, g, b;
};

constexpr int W = 640;
constexpr int H = 480;

// Monochrome "green digital watch" palette, exact hex from the Lospec
// "Nintendo Gameboy (bgb)" palette:
//   #081820  #346856  #88c070  #e0f8d0
// Green background with near-black elements.
constexpr Rgb bg        {0x88, 0xc0, 0x70}; // green screen
constexpr Rgb panel     {0x88, 0xc0, 0x70};
constexpr Rgb panelEdge {0x08, 0x18, 0x20}; // black
constexpr Rgb text      {0x08, 0x18, 0x20}; // black digits / elements
constexpr Rgb textDim   {0x34, 0x68, 0x56}; // dark green
constexpr Rgb accentA   {0x08, 0x18, 0x20};
constexpr Rgb accentB   {0x08, 0x18, 0x20};
constexpr Rgb accentC   {0x08, 0x18, 0x20};
constexpr Rgb knob      {0x08, 0x18, 0x20};
constexpr Rgb knobFace  {0x88, 0xc0, 0x70};
constexpr Rgb slider    {0x34, 0x68, 0x56};
constexpr Rgb sliderFill{0x08, 0x18, 0x20};
constexpr Rgb play      {0x08, 0x18, 0x20};
constexpr Rgb stop      {0x08, 0x18, 0x20};

} // namespace theme
} // namespace dj
