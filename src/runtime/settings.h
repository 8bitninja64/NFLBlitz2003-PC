// User settings (settings.ini in the user data directory), shared by the runtime and
// the window app. Environment variables override for testing.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace settings {

enum class Hud2D { Centered, Stretched };
// Button prompts in the settings menu: Auto follows the device used last (keyboard or the gamepad's type).
enum class ButtonGlyphs { Auto, Xbox, PlayStation, Nintendo, GameCube, Keyboard };
const char* buttonGlyphsName(ButtonGlyphs g);

struct Settings {
  std::string disc;  // path of the user's disc image (remembered after the first pick)
  std::string discFor;  // the game folder `disc` was chosen for: another copy of the game asks again
  bool skipLogos = true;  // skip the logo movies and the football intro at boot
  uint64_t cheats = 0;    // the game's cheat ids switched on in the F1 menu (bit = id; cheats.h)
  bool updateCheck = true;  // look for a newer release on GitHub at startup (F1 > Update)
  // Display
  bool widescreen = true;      // Hor+ 3D at the window's aspect ratio
  Hud2D hud = Hud2D::Centered;  // in-match 2D (HUD, play select): 4:3 centered or stretched
  bool stretchMenus = true;     // front-end menus fill the screen (whole 4:3 frame stretched, zoomed over the margins)
  bool fullscreen = false;
  bool vsync = false;
  uint32_t msaa = 4;            // 1, 2, 4, 8
  uint32_t anisotropy = 16;     // 1..16
  float resolutionScale = 0.0f;  // 0: render at the window size; N: N x 480 lines (3 = 1440p)
  std::string backend = "auto";  // auto | d3d11 | d3d12 | vulkan
  int windowWidth = 0, windowHeight = 0;  // 0: fit to the display
  bool showFps = false;
  bool texturePacks = true;   // load Dolphin-format packs from <user data>/Textures/GO3E5D
  bool dumpTextures = false;  // write the game's textures out (for pack makers)
  // Controls
  ButtonGlyphs buttonGlyphs = ButtonGlyphs::Auto;
  // Audio
  int volume = 100;  // percent
  bool mute = false;
};

Settings& get();
void load(const std::string& path);  // creates the file with defaults when missing
void save();
const std::string& path();

// Aspect ratio (width / height) of the presented image, updated by the window app.
extern std::atomic<float> g_displayAspect;

}  // namespace settings
