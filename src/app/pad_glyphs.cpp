#include "pad_glyphs.h"

#include "pad_map.h"
#include "settings.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_scancode.h>
#include <imgui.h>

#include <cmath>
#include <cstring>
#include <map>

namespace glyphs {

namespace {

SDL_JoystickID g_lastPad = 0;  // 0: none
bool g_keyboardLast = true;
bool g_seeded = false;
std::map<SDL_JoystickID, unsigned long long> g_padState;  // buttons + stick/trigger directions

Style styleOf(SDL_Gamepad* gp) {
  if (!gp) return Style::Keyboard;
  const Uint16 vid = SDL_GetGamepadVendor(gp), pid = SDL_GetGamepadProduct(gp);
  if (vid == 0x057E && (pid == 0x0337 || pid == 0x2073)) return Style::GameCube;  // adapter, NSO GameCube pad
  switch (SDL_GetGamepadType(gp)) {
  case SDL_GAMEPAD_TYPE_PS3:
  case SDL_GAMEPAD_TYPE_PS4:
  case SDL_GAMEPAD_TYPE_PS5: return Style::PlayStation;
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Style::Nintendo;
  case SDL_GAMEPAD_TYPE_GAMECUBE: return Style::GameCube;
  default: return Style::Xbox;  // Xbox pads and unknown/standard ones (the most common on PC)
  }
}

SDL_GamepadType typeFor(Style s) {
  switch (s) {
  case Style::PlayStation: return SDL_GAMEPAD_TYPE_PS5;
  case Style::Nintendo: return SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
  case Style::GameCube: return SDL_GAMEPAD_TYPE_GAMECUBE;
  default: return SDL_GAMEPAD_TYPE_XBOXONE;
  }
}

SDL_Gamepad* lastGamepad() { return g_lastPad ? SDL_GetGamepadFromID(g_lastPad) : nullptr; }

// Aurora's default positions when no pad is known (pad.cpp g_defaultButtons*): Xbox layouts put GC B on
// WEST and GC X on EAST, the others are positional.
int defaultNative(PADButton b, Style s) {
  const bool xbox = s == Style::Xbox;
  switch (b) {
  case PAD_BUTTON_A: return SDL_GAMEPAD_BUTTON_SOUTH;
  case PAD_BUTTON_B: return xbox ? SDL_GAMEPAD_BUTTON_WEST : SDL_GAMEPAD_BUTTON_EAST;
  case PAD_BUTTON_X: return xbox ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_WEST;
  case PAD_BUTTON_Y: return SDL_GAMEPAD_BUTTON_NORTH;
  case PAD_TRIGGER_Z: return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
  case PAD_BUTTON_START: return SDL_GAMEPAD_BUTTON_START;
  case PAD_BUTTON_UP: return SDL_GAMEPAD_BUTTON_DPAD_UP;
  case PAD_BUTTON_DOWN: return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
  case PAD_BUTTON_LEFT: return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
  case PAD_BUTTON_RIGHT: return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
  default: return -1;  // L/R: the analog triggers
  }
}

// The SDL button the player presses for a GC button: the live mapping of the active pad when there is one.
int nativeFor(PADButton b, Style s) {
  const int port = activePort();
  u32 n = 0;
  if (PADButtonMapping* m = lastGamepad() ? PADGetButtonMappings((u32)port, &n) : nullptr) {
    for (u32 i = 0; i < n; i++)
      if (m[i].padButton == b) return m[i].nativeButton == PAD_NATIVE_BUTTON_INVALID ? -1 : (int)m[i].nativeButton;
    return -1;
  }
  return defaultNative(b, s);
}

const char* keyName(PADButton b) {
  u32 n = 0;
  if (PADKeyButtonBinding* k = PADGetKeyButtonBindings(0, &n))
    for (u32 i = 0; i < n; i++)
      if (k[i].padButton == b && k[i].scancode > 0) return SDL_GetScancodeName((SDL_Scancode)k[i].scancode);
  return "-";
}

enum Shape { kCircle, kPill, kCross, kRing, kSquare, kTriangle, kKey };
struct Glyph {
  std::string text;
  ImU32 fill;
  Shape shape;
  ImU32 ink = IM_COL32(255, 255, 255, 255);
};

constexpr ImU32 kGrey = IM_COL32(70, 76, 92, 255), kDark = IM_COL32(30, 34, 46, 255);

Glyph faceGlyph(Style s, SDL_GamepadButtonLabel lab) {
  const bool xbox = s == Style::Xbox;
  switch (lab) {
  case SDL_GAMEPAD_BUTTON_LABEL_A: return {"A", xbox ? IM_COL32(60, 170, 70, 255) : kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_LABEL_B: return {"B", xbox ? IM_COL32(210, 50, 50, 255) : kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_LABEL_X: return {"X", xbox ? IM_COL32(40, 110, 220, 255) : kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_LABEL_Y: return {"Y", xbox ? IM_COL32(230, 180, 30, 255) : kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return {"Cross", kDark, kCross, IM_COL32(120, 160, 255, 255)};
  case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return {"Circle", kDark, kRing, IM_COL32(255, 95, 95, 255)};
  case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return {"Square", kDark, kSquare, IM_COL32(240, 130, 210, 255)};
  case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return {"Triangle", kDark, kTriangle, IM_COL32(80, 210, 170, 255)};
  default: return {"?", kGrey, kCircle};
  }
}

Glyph nativeGlyph(Style s, int native) {
  if (native < 0) return {"-", kGrey, kPill};
  const SDL_GamepadButton btn = (SDL_GamepadButton)native;
  SDL_Gamepad* gp = lastGamepad();
  const SDL_GamepadButtonLabel lab =
      gp && styleOf(gp) == s ? SDL_GetGamepadButtonLabel(gp, btn) : SDL_GetGamepadButtonLabelForType(typeFor(s), btn);
  if (lab != SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN) return faceGlyph(s, lab);
  const bool ps = s == Style::PlayStation, nin = s == Style::Nintendo;
  switch (btn) {
  case SDL_GAMEPAD_BUTTON_SOUTH: return {"South", kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_EAST: return {"East", kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_WEST: return {"West", kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_NORTH: return {"North", kGrey, kCircle};
  case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return {ps ? "R1" : nin ? "R" : "RB", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return {ps ? "L1" : nin ? "L" : "LB", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_START: return {ps ? "Options" : nin ? "+" : "Menu", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_BACK: return {ps ? "Share" : nin ? "-" : "View", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_LEFT_STICK: return {ps ? "L3" : nin ? "L stick" : "LS", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return {ps ? "R3" : nin ? "R stick" : "RS", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_DPAD_UP: return {"D-pad up", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return {"D-pad down", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return {"D-pad left", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return {"D-pad right", kGrey, kPill};
  case SDL_GAMEPAD_BUTTON_GUIDE: return {ps ? "PS" : nin ? "Home" : "Guide", kGrey, kPill};
  default: {
    const char* name = PADGetNativeButtonName((u32)native);
    return {name ? name : "?", kGrey, kPill};
  }
  }
}

Glyph triggerGlyph(Style s, bool left) {
  const char* t = s == Style::PlayStation ? (left ? "L2" : "R2") : s == Style::Nintendo ? (left ? "ZL" : "ZR") : (left ? "LT" : "RT");
  return {t, kGrey, kPill};
}

Glyph chosenGlyph(Style s, settings::PadButton b) {  // a button the player chose (pad_map)
  if (b == settings::PadButton::LT || b == settings::PadButton::RT) return triggerGlyph(s, b == settings::PadButton::LT);
  return nativeGlyph(s, padmap::sdlButton(b));
}

Glyph gcGlyph(PADButton b) {
  switch (b) {
  case PAD_BUTTON_A: return {"A", IM_COL32(40, 175, 120, 255), kCircle};
  case PAD_BUTTON_B: return {"B", IM_COL32(215, 45, 55, 255), kCircle};
  case PAD_BUTTON_X: return {"X", IM_COL32(150, 155, 170, 255), kCircle};
  case PAD_BUTTON_Y: return {"Y", IM_COL32(150, 155, 170, 255), kCircle};
  case PAD_TRIGGER_Z: return {"Z", IM_COL32(110, 70, 190, 255), kPill};
  case PAD_TRIGGER_L: return {"L", kGrey, kPill};
  case PAD_TRIGGER_R: return {"R", kGrey, kPill};
  case PAD_BUTTON_START: return {"Start", kGrey, kPill};
  case PAD_BUTTON_UP: return {"D-pad up", kGrey, kPill};
  case PAD_BUTTON_DOWN: return {"D-pad down", kGrey, kPill};
  case PAD_BUTTON_LEFT: return {"D-pad left", kGrey, kPill};
  case PAD_BUTTON_RIGHT: return {"D-pad right", kGrey, kPill};
  default: return {"?", kGrey, kPill};
  }
}

Glyph glyphFor(PADButton b, Style s) {
  if (s == Style::Keyboard) return {keyName(b), IM_COL32(225, 228, 236, 255), kKey, IM_COL32(20, 24, 36, 255)};
  if (s == Style::GameCube) return gcGlyph(b);
  if (const settings::PadButton own = padmap::source(b); own != settings::PadButton::None) return chosenGlyph(s, own);
  const int native = nativeFor(b, s);
  if (native < 0 && (b == PAD_TRIGGER_L || b == PAD_TRIGGER_R))
    return triggerGlyph(s, b == PAD_TRIGGER_L);  // digital L/R come from the analog triggers
  return nativeGlyph(s, native);
}

void drawGlyph(const Glyph& g) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float h = ImGui::GetTextLineHeight();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 ts = ImGui::CalcTextSize(g.text.c_str());
  float w = h;
  if (g.shape == kPill || g.shape == kKey) w = std::fmax(h, ts.x + h * 0.6f);
  else if (g.shape == kCircle && ts.x > h * 0.8f) w = ts.x + h * 0.5f;  // a long label in a circle style
  const ImVec2 c(p.x + w * 0.5f, p.y + h * 0.5f);
  const float r = h * 0.5f;
  switch (g.shape) {
  case kCircle:
    if (w > h) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), g.fill, r);
    else dl->AddCircleFilled(c, r, g.fill);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), g.ink, g.text.c_str());
    break;
  case kPill:
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), g.fill, r);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), g.ink, g.text.c_str());
    break;
  case kKey:
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), g.fill, h * 0.2f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), IM_COL32(120, 126, 140, 255), h * 0.2f);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), g.ink, g.text.c_str());
    break;
  default: {  // PlayStation face buttons: a dark disc with the symbol drawn as lines
    dl->AddCircleFilled(c, r, g.fill);
    const float k = r * 0.48f, t = std::fmax(1.5f, h * 0.09f);
    if (g.shape == kCross) {
      dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), g.ink, t);
      dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), g.ink, t);
    } else if (g.shape == kRing) {
      dl->AddCircle(c, k * 1.1f, g.ink, 0, t);
    } else if (g.shape == kSquare) {
      dl->AddRect(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), g.ink, 0, 0, t);
    } else {
      dl->AddTriangle(ImVec2(c.x, c.y - k * 1.15f), ImVec2(c.x + k * 1.1f, c.y + k * 0.8f),
                      ImVec2(c.x - k * 1.1f, c.y + k * 0.8f), g.ink, t);
    }
  }
  }
  ImGui::Dummy(ImVec2(w, h));
}

}  // namespace

void noteKeyboard() { g_keyboardLast = true; }

void pollGamepads() {
  int n = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&n);
  bool lastFound = false;
  for (int i = 0; ids && i < n; i++) {
    SDL_Gamepad* gp = SDL_GetGamepadFromID(ids[i]);
    if (!gp) continue;
    unsigned long long st = 0;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 40; b++)
      if (SDL_GetGamepadButton(gp, (SDL_GamepadButton)b)) st |= 1ull << b;
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT && a < 12; a++) {
      const Sint16 v = SDL_GetGamepadAxis(gp, (SDL_GamepadAxis)a);
      if (v > 16000) st |= 1ull << (40 + a * 2);
      if (v < -16000) st |= 1ull << (41 + a * 2);
    }
    auto it = g_padState.find(ids[i]);
    if (it != g_padState.end() && it->second != st && st != 0) {
      g_lastPad = ids[i];
      g_keyboardLast = false;
    }
    g_padState[ids[i]] = st;
    if (!g_seeded) {  // at start: a connected pad is the likely controller
      g_lastPad = ids[i];
      g_keyboardLast = false;
      g_seeded = true;
    }
    lastFound |= ids[i] == g_lastPad;
  }
  if (!lastFound && g_lastPad) {  // the pad used last was unplugged
    g_lastPad = n > 0 && ids ? ids[0] : 0;
    if (!g_lastPad) g_keyboardLast = true;
  }
  if (ids) SDL_free(ids);
}

Style active() {
  switch (settings::get().buttonGlyphs) {
  case settings::ButtonGlyphs::Xbox: return Style::Xbox;
  case settings::ButtonGlyphs::PlayStation: return Style::PlayStation;
  case settings::ButtonGlyphs::Nintendo: return Style::Nintendo;
  case settings::ButtonGlyphs::GameCube: return Style::GameCube;
  case settings::ButtonGlyphs::Keyboard: return Style::Keyboard;
  default: break;
  }
  if (g_keyboardLast) return Style::Keyboard;
  SDL_Gamepad* gp = lastGamepad();
  return gp ? styleOf(gp) : Style::Keyboard;
}

const char* styleName(Style s) {
  switch (s) {
  case Style::Keyboard: return "keyboard";
  case Style::Xbox: return "Xbox";
  case Style::PlayStation: return "PlayStation";
  case Style::Nintendo: return "Nintendo";
  case Style::GameCube: return "GameCube";
  }
  return "?";
}

bool hasPad() { return lastGamepad() != nullptr; }

int activePort() {
  SDL_Gamepad* gp = lastGamepad();
  const int port = gp ? SDL_GetGamepadPlayerIndex(gp) : -1;
  return port >= 0 && port < PAD_MAX_CONTROLLERS ? port : 0;
}

bool xboxPositions() {
  const Style s = padStyle();
  if (s == Style::GameCube) return false;
  const auto place = [s](PADButton b) {
    const settings::PadButton own = padmap::source(b);
    return own == settings::PadButton::None ? nativeFor(b, s) : padmap::sdlButton(own);
  };
  return place(PAD_BUTTON_B) == SDL_GAMEPAD_BUTTON_WEST && place(PAD_BUTTON_X) == SDL_GAMEPAD_BUTTON_EAST;
}

Style padStyle() {
  const Style s = active();
  if (s != Style::Keyboard) return s;
  if (settings::get().buttonGlyphs == settings::ButtonGlyphs::Keyboard) return Style::Xbox;
  SDL_Gamepad* gp = lastGamepad();
  return gp ? styleOf(gp) : Style::Xbox;
}

std::string label(PADButton b) { return glyphFor(b, active()).text; }
std::string padLabel(PADButton b) { return glyphFor(b, padStyle()).text; }
void drawPad(PADButton b) { drawGlyph(glyphFor(b, padStyle())); }
void draw(PADButton b) { drawGlyph(glyphFor(b, active())); }
void drawMenuButton() {
  const Style s = padStyle();
  drawGlyph(chosenGlyph(s == Style::GameCube ? Style::Xbox : s, padmap::menuButton()));
}
void drawKey(const char* text) { drawGlyph({text, IM_COL32(225, 228, 236, 255), kKey, IM_COL32(20, 24, 36, 255)}); }

}  // namespace glyphs
