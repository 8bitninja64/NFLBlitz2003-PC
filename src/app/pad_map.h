// The player's controller buttons (settings.ini [controls] pad_*; the launcher's Controller buttons page)
// applied to Aurora's gamepad mapping. A control that is not set keeps the pad's own default. GameCube pads
// (adapter, NSO pad) are never remapped: they have the game's real buttons.
#pragma once

#include "settings.h"

#include <dolphin/pad.h>

struct SDL_Gamepad;

namespace padmap {

// Once per frame, before PADRead: maps new pads, and all pads again when the settings changed.
void apply();
// After PADRead: controls the player put on a trigger (Aurora maps triggers only to L and R).
void mergeTriggers(int port, PADStatus& status);
bool menuPressed(SDL_Gamepad* gp);

// The button the player chose for a control, or None when the pad's default counts.
settings::PadButton source(settings::PadControl c);
settings::PadButton source(PADButton b);
settings::PadButton menuButton();  // Back unless changed

bool isGameCubePad(SDL_Gamepad* gp);
int sdlButton(settings::PadButton b);  // SDL_GamepadButton, -1 for the triggers and None

}  // namespace padmap
