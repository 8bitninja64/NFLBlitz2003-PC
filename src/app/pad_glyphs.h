// Button prompts for the settings menu: what the player physically presses for a GameCube button, drawn as a
// small badge in the style of the device used last (keyboard, Xbox, PlayStation, Nintendo, GameCube).
// Labels come from Aurora's live button mapping, so a remapped pad shows its real buttons.
#pragma once

#include <dolphin/pad.h>

#include <string>

namespace glyphs {

enum class Style { Keyboard, Xbox, PlayStation, Nintendo, GameCube };

// Device tracking for the Auto setting (main_window): a key press, or any change on a gamepad.
void noteKeyboard();
void pollGamepads();  // once per frame: the gamepad whose buttons/sticks changed last becomes active

Style active();    // the button_glyphs setting, or the device used last when it is Auto
Style padStyle();  // the same, but a gamepad style (for gamepad tables while the keyboard is active)
const char* styleName(Style s);
bool xboxPositions();  // padStyle(): the pad uses Aurora's Xbox layout (GC B = the X button, GC X = the B button)

// A text label for a GameCube button in the active style ("A", "Cross", "RB", "LT", "K" ...).
std::string label(PADButton b);
std::string padLabel(PADButton b);  // in padStyle()

// Draws the badge at text height and advances the cursor (no SameLine after it).
void draw(PADButton b);
void drawPad(PADButton b);                // in padStyle()
void drawMenuButton();                    // the gamepad button that opens the menu, in padStyle()
void drawKey(const char* text);           // a key cap with this text
bool hasPad();                            // a gamepad is known (its mapping can be changed)
int activePort();                         // the port of the pad used last, 0 when unknown

}  // namespace glyphs
