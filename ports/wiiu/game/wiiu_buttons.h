// The pads' buttons in the game's texts, messages and menus: the Wii U's own (A, B, X, Y, L, R, ZL, ZR, plus, minus, the sticks, the
// D-pad), each picture drawn by us (ports/wiiu/icons).
//
// The game's font has ten characters that are pictures of the PS2's buttons (0x10 Cross .. 0x19 the left stick), and names the others
// with words (START, SELECT, R3). Here a character stands for what a button does in the game, and its picture is the pads' button that
// does it, by the controls as they are now (Options > Controls > Buttons changes both). Five characters the font leaves empty are the
// buttons it has no picture for.
//
// Nothing is written in the game's memory: the glyph tables with the five characters, and the texts with a picture in place of a word,
// are copies above its 32 MB (host_layout::WIIU_BUTTONS). With RAC1_HD_TEXT=0 (the disc's own font) all is as on the PS2.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace rac::host_input {
struct Bindings;
}
namespace rac1::gs {
struct TexImage;
}

namespace rac1::wiiu_buttons {

// the strip's pictures, in its order (ports/wiiu/icons/pack.py); L to ZR are 24 wide, the others 16
enum Picture : int { kA, kB, kX, kY, kL, kR, kZL, kZR, kLeftStick, kRightStick, kLeftPress, kRightPress, kPlus, kMinus, kDpad, kPictures };
constexpr int width(int picture) { return picture >= kL && picture <= kZR ? 24 : 16; }

// the characters: the original's ten, then ours
enum Glyph : uint8_t { kCross = 0x10, kCircle, kTriangle, kSquare, kL1, kR1, kL2, kR2, kRight, kLeft, kStart, kSelect, kL3, kR3, kDirections, kEnd };

// where the font's sheet (256 x 128) has a character's picture: 24 x 16, a picture of 16 in its middle
struct Cell {
    int x, y;
};
constexpr Cell cell(int glyph) {
    if (glyph <= kR2) {  // (the original's order there: Cross, Square, Triangle, Circle, L1, L2, R1, R2)
        constexpr int column[] = {0, 3, 2, 1, 4, 6, 5, 7};
        return {column[glyph - kCross] * 24, 96};
    }
    if (glyph <= kLeft) return {208 + (glyph - kRight) * 24, 96};
    return {208 + (glyph - kStart) % 2 * 24, (glyph - kStart) / 2 * 16};  // (free: right of the letters)
}

// each game frame: the pictures follow the controls. `version` changes with them
void follow(const ::rac::host_input::Bindings& bindings);
uint32_t version();
Picture picture(int glyph);
bool assigned(int glyph);  // a button of the pads does it now (else its picture is the default controls')
// the pictures' entries of a glyph table (0x10 .. 0x1e: u, v, y offset, advance)
void entries(uint8_t (*table)[4]);

// The game's text functions (text_width, text_draw, text_draw_f, text_box): `s`, its first `n` characters (-1: all) and the glyph
// table `t` become the ones to draw
void text(uint32_t& s, int32_t& n, uint32_t& t);

// A text of our own pages, in any of their languages: its buttons' names become the characters ("Select + X", "L1 / R1", "Croix : ..")
std::string names(std::string_view s);

// The GamePad from the front (ports/wiiu/icons/gamepad.svg), what Help > Controls shows in the place of the disc's PS2 pad: drawn as a
// flat rectangle with this note (ui/atlas.h ui_atlas::first), over which the 2D reader puts the picture. `pixels`: how wide it is drawn
inline constexpr int kGamePad = 240;
const std::shared_ptr<const gs::TexImage>& gamepad(int pixels);

}  // namespace rac1::wiiu_buttons
