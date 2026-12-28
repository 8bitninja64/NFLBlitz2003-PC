#include "pad_map.h"

#include "log.h"

#include <SDL3/SDL_gamepad.h>

#include <cstdlib>

namespace padmap {

using settings::PadButton;
using settings::PadControl;

namespace {

constexpr Sint16 kTriggerPressed = 16000;  // about half way

struct Target {
  PadControl control;
  PADButton button;
};
constexpr Target kTargets[] = {
    {PadControl::A, PAD_BUTTON_A},         {PadControl::B, PAD_BUTTON_B},       {PadControl::X, PAD_BUTTON_X},
    {PadControl::Y, PAD_BUTTON_Y},         {PadControl::Z, PAD_TRIGGER_Z},      {PadControl::L, PAD_TRIGGER_L},
    {PadControl::R, PAD_TRIGGER_R},        {PadControl::Start, PAD_BUTTON_START}, {PadControl::Up, PAD_BUTTON_UP},
    {PadControl::Down, PAD_BUTTON_DOWN},   {PadControl::Left, PAD_BUTTON_LEFT}, {PadControl::Right, PAD_BUTTON_RIGHT},
};

PadButton configured(PadControl c) { return settings::get().padButtons[(size_t)c]; }

SDL_Gamepad* gamepadOf(int port) {
  const s32 index = PADGetIndexForPort((u32)port);
  return index < 0 ? nullptr : PADGetSDLGamepadForIndex((u32)index);
}

bool isTrigger(PadButton b) { return b == PadButton::LT || b == PadButton::RT; }

SDL_GamepadAxis triggerAxis(PadButton b) {
  return b == PadButton::LT ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
}

void applyPort(int port) {
  u32 n = 0;
  if (!PADGetButtonMappings((u32)port, &n)) return;  // also makes Aurora load the pad's own mapping first
  // From the defaults every time: Aurora saves the live mapping along with the keyboard's.
  PADRestoreDefaultMapping((u32)port);
  int changed = 0;
  for (const Target& t : kTargets) {
    const PadButton src = source(t.control);
    if (src == PadButton::None) continue;
    changed++;
    const int native = sdlButton(src);
    PADSetButtonMapping((u32)port, {native < 0 ? PAD_NATIVE_BUTTON_INVALID : (u32)native, t.button});
    if (t.control != PadControl::L && t.control != PadControl::R) continue;
    // L and R are analog: a trigger drives them fully, a button as a full press.
    const PADAxis axis = t.control == PadControl::L ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R;
    PADSetAxisMapping((u32)port, {{isTrigger(src) ? (int32_t)triggerAxis(src) : -1, AXIS_SIGN_POSITIVE}, -1, axis});
  }
  if (changed) LOG_INFO("pad %d: %d controls from settings.ini", port + 1, changed);
}

}  // namespace

int sdlButton(PadButton b) {
  switch (b) {
  case PadButton::A: return SDL_GAMEPAD_BUTTON_SOUTH;
  case PadButton::B: return SDL_GAMEPAD_BUTTON_EAST;
  case PadButton::X: return SDL_GAMEPAD_BUTTON_WEST;
  case PadButton::Y: return SDL_GAMEPAD_BUTTON_NORTH;
  case PadButton::LB: return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
  case PadButton::RB: return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
  case PadButton::Back: return SDL_GAMEPAD_BUTTON_BACK;
  case PadButton::Start: return SDL_GAMEPAD_BUTTON_START;
  case PadButton::LS: return SDL_GAMEPAD_BUTTON_LEFT_STICK;
  case PadButton::RS: return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
  case PadButton::DpadUp: return SDL_GAMEPAD_BUTTON_DPAD_UP;
  case PadButton::DpadDown: return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
  case PadButton::DpadLeft: return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
  case PadButton::DpadRight: return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
  default: return -1;
  }
}

PadButton source(PadControl c) {
  const PadButton b = configured(c);
  if (b != PadButton::None) return b;
  // Aurora's defaults for B and X swap places between Xbox and other pads, and the launcher shows the Xbox
  // ones. Once the player sets one of the two, the other is where the launcher shows it on every pad.
  if (c == PadControl::B && configured(PadControl::X) != PadButton::None) return PadButton::X;
  if (c == PadControl::X && configured(PadControl::B) != PadButton::None) return PadButton::B;
  return PadButton::None;
}

PadButton source(PADButton b) {
  for (const Target& t : kTargets)
    if (t.button == b) return source(t.control);
  return PadButton::None;
}

PadButton menuButton() {
  const PadButton b = configured(PadControl::Menu);
  return b == PadButton::None ? PadButton::Back : b;
}

bool isGameCubePad(SDL_Gamepad* gp) {
  const Uint16 vid = SDL_GetGamepadVendor(gp), pid = SDL_GetGamepadProduct(gp);
  return (vid == 0x057E && (pid == 0x0337 || pid == 0x2073)) || SDL_GetGamepadType(gp) == SDL_GAMEPAD_TYPE_GAMECUBE;
}

void apply() {
  static SDL_JoystickID mapped[PAD_MAX_CONTROLLERS] = {};
  static settings::PadButtons last = settings::get().padButtons;
  const bool changed = last != settings::get().padButtons;
  last = settings::get().padButtons;
  for (int port = 0; port < PAD_MAX_CONTROLLERS; port++) {
    SDL_Gamepad* gp = gamepadOf(port);
    const SDL_JoystickID id = gp ? SDL_GetGamepadID(gp) : 0;
    if (id == mapped[port] && !changed) continue;
    mapped[port] = id;
    if (gp && !isGameCubePad(gp)) applyPort(port);
  }
}

void mergeTriggers(int port, PADStatus& status) {
  SDL_Gamepad* gp = gamepadOf(port);
  if (gp && !isGameCubePad(gp)) {
    for (const Target& t : kTargets) {
      if (t.control == PadControl::L || t.control == PadControl::R) continue;
      const PadButton src = source(t.control);
      if (isTrigger(src) && SDL_GetGamepadAxis(gp, triggerAxis(src)) > kTriggerPressed) status.button |= t.button;
    }
  }
  static const bool log = getenv("BLITZ_PAD_LOG") != nullptr;  // tests: what the game gets
  static u16 was[PAD_MAX_CONTROLLERS] = {};
  if (log && status.button != was[port]) {
    was[port] = status.button;
    LOG_INFO("pad %d: buttons %04X L %d R %d", port + 1, status.button, status.triggerLeft, status.triggerRight);
  }
}

bool menuPressed(SDL_Gamepad* gp) {
  const PadButton b = isGameCubePad(gp) ? PadButton::Back : menuButton();
  if (isTrigger(b)) return SDL_GetGamepadAxis(gp, triggerAxis(b)) > kTriggerPressed;
  return SDL_GetGamepadButton(gp, (SDL_GamepadButton)sdlButton(b));
}

}  // namespace padmap
