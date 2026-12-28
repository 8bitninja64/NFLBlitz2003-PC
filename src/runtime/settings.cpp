#include "settings.h"

#include "log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

namespace settings {

std::atomic<float> g_displayAspect{4.0f / 3.0f};

static Settings g_settings;
static std::string g_path;

Settings& get() { return g_settings; }
const std::string& path() { return g_path; }

static bool parseBool(const std::string& v) { return v == "1" || v == "true" || v == "on" || v == "yes"; }

static ButtonGlyphs parseButtonGlyphs(const std::string& v) {
  if (v == "xbox") return ButtonGlyphs::Xbox;
  if (v == "playstation") return ButtonGlyphs::PlayStation;
  if (v == "nintendo") return ButtonGlyphs::Nintendo;
  if (v == "gamecube") return ButtonGlyphs::GameCube;
  if (v == "keyboard") return ButtonGlyphs::Keyboard;
  return ButtonGlyphs::Auto;
}

const char* buttonGlyphsName(ButtonGlyphs g) {
  switch (g) {
  case ButtonGlyphs::Xbox: return "xbox";
  case ButtonGlyphs::PlayStation: return "playstation";
  case ButtonGlyphs::Nintendo: return "nintendo";
  case ButtonGlyphs::GameCube: return "gamecube";
  case ButtonGlyphs::Keyboard: return "keyboard";
  default: return "auto";
  }
}

// In the order of PadButton (after None) and PadControl.
static const char* const kPadButtonNames[] = {"a",    "b",     "x",  "y",  "lb",      "rb",        "lt",        "rt",
                                              "back", "start", "ls", "rs", "dpad_up", "dpad_down", "dpad_left", "dpad_right"};
static const char* const kPadControlKeys[] = {"pad_a",     "pad_b",  "pad_x",    "pad_y",    "pad_z",     "pad_l",   "pad_r",
                                              "pad_start", "pad_up", "pad_down", "pad_left", "pad_right", "pad_menu"};
static_assert(std::size(kPadButtonNames) == (size_t)PadButton::DpadRight);
static_assert(std::size(kPadControlKeys) == (size_t)PadControl::Count);

static bool applyPadButton(const std::string& key, const std::string& v) {
  for (size_t c = 0; c < std::size(kPadControlKeys); c++) {
    if (key != kPadControlKeys[c]) continue;
    PadButton b = PadButton::None;
    for (size_t i = 0; i < std::size(kPadButtonNames); i++)
      if (v == kPadButtonNames[i]) b = (PadButton)(i + 1);
    if (b == PadButton::None && !v.empty()) LOG_WARN("settings: %s: unknown button '%s'", key.c_str(), v.c_str());
    g_settings.padButtons[c] = b;
    return true;
  }
  return false;
}

static void applySetting(const std::string& key, const std::string& v) {
  Settings& s = g_settings;
  if (key == "disc") s.disc = v;
  else if (key == "disc_for") s.discFor = v;
  else if (key == "widescreen") s.widescreen = parseBool(v);
  else if (key == "hud") s.hud = v == "stretched" ? Hud2D::Stretched : Hud2D::Centered;
  else if (key == "stretch_menus") s.stretchMenus = parseBool(v);
  else if (key == "fullscreen") s.fullscreen = parseBool(v);
  else if (key == "vsync") s.vsync = parseBool(v);
  else if (key == "msaa") s.msaa = (uint32_t)atoi(v.c_str());
  else if (key == "anisotropy") s.anisotropy = (uint32_t)atoi(v.c_str());
  else if (key == "backend") s.backend = v;
  else if (key == "resolution_scale") s.resolutionScale = (float)atof(v.c_str());
  else if (key == "show_fps") s.showFps = parseBool(v);
  else if (key == "skip_logos") s.skipLogos = parseBool(v);
  else if (key == "cheats") s.cheats = strtoull(v.c_str(), nullptr, 16);
  else if (key == "update_check") s.updateCheck = parseBool(v);
  else if (key == "button_glyphs") s.buttonGlyphs = parseButtonGlyphs(v);
  else if (key == "texture_packs") s.texturePacks = parseBool(v);
  else if (key == "dump_textures") s.dumpTextures = parseBool(v);
  else if (key == "window_width") s.windowWidth = atoi(v.c_str());
  else if (key == "window_height") s.windowHeight = atoi(v.c_str());
  else if (key == "volume") s.volume = atoi(v.c_str());
  else if (key == "mute") s.mute = parseBool(v);
  else if (applyPadButton(key, v)) {}
  else LOG_WARN("settings: unknown key '%s'", key.c_str());
}

static void sanitize() {
  Settings& s = g_settings;
  if (s.msaa != 1 && s.msaa != 2 && s.msaa != 4 && s.msaa != 8) s.msaa = 4;
  if (s.anisotropy < 1) s.anisotropy = 1;
  if (s.anisotropy > 16) s.anisotropy = 16;
  if (s.resolutionScale < 0.0f) s.resolutionScale = 0.0f;
  if (s.resolutionScale > 8.0f) s.resolutionScale = 8.0f;
  if (s.volume < 0) s.volume = 0;
  if (s.volume > 100) s.volume = 100;
}

void load(const std::string& p) {
  g_path = p;
  std::ifstream in(p);
  if (!in) {
    save();
  } else {
    std::string line;
    while (std::getline(in, line)) {
      size_t hash = line.find_first_of("#;");
      if (hash != std::string::npos) line.resize(hash);
      size_t eq = line.find('=');
      if (eq == std::string::npos) continue;
      auto trim = [](std::string t) {
        size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
      };
      std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
      if (!key.empty()) applySetting(key, value);
    }
  }
  // Environment overrides (testing): BLITZ_SET="key=value;key=value"
  if (const char* env = getenv("BLITZ_SET")) {
    std::stringstream ss(env);
    std::string item;
    while (std::getline(ss, item, ';')) {
      size_t eq = item.find('=');
      if (eq != std::string::npos) applySetting(item.substr(0, eq), item.substr(eq + 1));
    }
  }
  sanitize();
  // Rewrite so options added by newer versions show up in the file (BLITZ_SET values too,
  // which is why tests use it sparingly).
  if (!getenv("BLITZ_SET")) save();
}

void save() {
  if (g_path.empty()) return;
  const Settings& s = g_settings;
  std::ofstream out(g_path, std::ios::trunc);
  if (!out) {
    LOG_WARN("settings: cannot write %s", g_path.c_str());
    return;
  }
  // Each comment on a line of its own above its key: the values stay plain (RecompLauncher reads and
  // writes them too).
  out << "# NFL Blitz 2003 PC settings\n"
      << "\n[game]\n"
      << "# your NFL Blitz 2003 (USA) disc image\n"
      << "disc = " << s.disc << "\n"
      << "# the game folder it was chosen for (another folder asks again)\n"
      << "disc_for = " << s.discFor << "\n"
      << "# skip the logo movies and the football intro at boot\n"
      << "skip_logos = " << (s.skipLogos ? "on" : "off") << "\n"
      << "# F1 > Cheats (bit = the game's cheat id)\n"
      << "cheats = " << std::hex << s.cheats << std::dec << "\n"
      << "# look for a new release at startup (F1 > Update)\n"
      << "update_check = " << (s.updateCheck ? "on" : "off") << "\n"
      << "\n[display]\n"
      << "# Hor+ 3D at the window's aspect ratio\n"
      << "widescreen = " << (s.widescreen ? "on" : "off") << "\n"
      << "# in-match HUD/2D: centered | stretched\n"
      << "hud = " << (s.hud == Hud2D::Stretched ? "stretched" : "centered") << "\n"
      << "# menus fill the 16:9 screen\n"
      << "stretch_menus = " << (s.stretchMenus ? "on" : "off") << "\n"
      << "# Alt+Enter / F11 toggles\n"
      << "fullscreen = " << (s.fullscreen ? "on" : "off") << "\n"
      << "vsync = " << (s.vsync ? "on" : "off") << "\n"
      << "# 1 2 4 8\n"
      << "msaa = " << s.msaa << "\n"
      << "# 1..16\n"
      << "anisotropy = " << s.anisotropy << "\n"
      << "# 0 = window size; N = N x 480 lines (3 = 1440p, 4.5 = 2160p)\n"
      << "resolution_scale = " << s.resolutionScale << "\n"
      << "# auto | d3d11 | d3d12 | vulkan\n"
      << "backend = " << s.backend << "\n"
      << "show_fps = " << (s.showFps ? "on" : "off") << "\n"
      << "# Dolphin-format packs in Textures/GO3E5D\n"
      << "texture_packs = " << (s.texturePacks ? "on" : "off") << "\n"
      << "# write the game's textures (pack making)\n"
      << "dump_textures = " << (s.dumpTextures ? "on" : "off") << "\n"
      << "# 0 = fit to the display\n"
      << "window_width = " << s.windowWidth << "\n"
      << "window_height = " << s.windowHeight << "\n"
      << "\n[controls]\n"
      << "# menu button prompts: auto (the device used last) | xbox | playstation | nintendo | gamecube | keyboard\n"
      << "button_glyphs = " << buttonGlyphsName(s.buttonGlyphs) << "\n"
      << "# controller buttons: pad_a pad_b pad_x pad_y pad_z pad_l pad_r pad_start pad_up pad_down pad_left pad_right\n"
      << "# (the GameCube control) and pad_menu (this port's menu) = a b x y lb rb lt rt back start ls rs dpad_up\n"
      << "# dpad_down dpad_left dpad_right (places on an Xbox controller); a missing key is the default\n";
  for (size_t c = 0; c < std::size(kPadControlKeys); c++)
    if (s.padButtons[c] != PadButton::None)
      out << kPadControlKeys[c] << " = " << kPadButtonNames[(size_t)s.padButtons[c] - 1] << "\n";
  out << "\n[audio]\n"
      << "# percent\n"
      << "volume = " << s.volume << "\n"
      << "mute = " << (s.mute ? "on" : "off") << "\n";
}

}  // namespace settings
