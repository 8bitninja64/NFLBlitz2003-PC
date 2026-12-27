// Pictures for the game's launcher (recomp-hub.toml [artwork.prepared]), made from the player's
// own disc: the title screen's art from shell.zip (AttractMode.gtd tiles laid out by AttractMode.wmp).
// Nothing of the game ships; the files are written to <user dir>/launcher.
#pragma once

#include <string>

namespace launcher_art {

// Writes background.png (16:9, the title screen without its logo) and logo.png (the NFL Blitz 2003
// logo) into dir from the open disc (g_disc). False, with nothing written, if the art is not as expected.
bool write(const std::string& dir);

// Both pictures exist in dir.
bool present(const std::string& dir);

}  // namespace launcher_art
