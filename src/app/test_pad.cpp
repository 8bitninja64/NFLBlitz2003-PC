// Test hook: a virtual SDL gamepad of a chosen type, driven by a timed plan (no hardware needed).
//   BLITZ_VPAD=xbox360|xboxone|ps4|ps5|switch|generic
//   BLITZ_VPAD_PLAN="secs:tap|down|up:button,..."  buttons: south east west north back start lb rb ls rs
//   up down left right, and the triggers lt rt (axis). Seconds count from the first main-loop iteration.
#include "test_pad.h"

#include "log.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_joystick.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace testpad {

namespace {

struct Step {
  double at;
  int action;  // 0 down, 1 up
  int button;  // SDL_GamepadButton, or 100 + axis for a trigger
};
std::vector<Step> g_steps;
size_t g_next = 0;
SDL_Joystick* g_joy = nullptr;
std::chrono::steady_clock::time_point g_start;

int buttonId(const std::string& n) {
  static const struct {
    const char* name;
    int id;
  } k[] = {{"south", SDL_GAMEPAD_BUTTON_SOUTH},
           {"east", SDL_GAMEPAD_BUTTON_EAST},
           {"west", SDL_GAMEPAD_BUTTON_WEST},
           {"north", SDL_GAMEPAD_BUTTON_NORTH},
           {"back", SDL_GAMEPAD_BUTTON_BACK},
           {"start", SDL_GAMEPAD_BUTTON_START},
           {"lb", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
           {"rb", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
           {"ls", SDL_GAMEPAD_BUTTON_LEFT_STICK},
           {"rs", SDL_GAMEPAD_BUTTON_RIGHT_STICK},
           {"up", SDL_GAMEPAD_BUTTON_DPAD_UP},
           {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN},
           {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT},
           {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
           {"lt", 100 + SDL_GAMEPAD_AXIS_LEFT_TRIGGER},
           {"rt", 100 + SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}};
  for (const auto& e : k)
    if (n == e.name) return e.id;
  return -1;
}

void apply(const Step& s) {
  const bool down = s.action == 0;
  if (s.button >= 100) SDL_SetJoystickVirtualAxis(g_joy, s.button - 100, down ? 32767 : -32768);  // a trigger rests at the minimum
  else SDL_SetJoystickVirtualButton(g_joy, s.button, down);
  LOG_INFO("vpad: %s %d", down ? "down" : "up", s.button);
}

}  // namespace

void init() {
  const char* type = getenv("BLITZ_VPAD");
  if (!type) return;
  SDL_VirtualJoystickDesc d;
  SDL_INIT_INTERFACE(&d);
  d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  d.naxes = SDL_GAMEPAD_AXIS_COUNT;
  d.nbuttons = SDL_GAMEPAD_BUTTON_MISC1;  // the standard buttons, indices = SDL_GamepadButton
  d.button_mask = (1u << SDL_GAMEPAD_BUTTON_MISC1) - 1;
  d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
  std::string t = type;
  if (t == "xbox360") d.vendor_id = 0x045E, d.product_id = 0x028E, d.name = "Test Xbox 360 pad";
  else if (t == "xboxone") d.vendor_id = 0x045E, d.product_id = 0x02EA, d.name = "Test Xbox One pad";
  else if (t == "ps4") d.vendor_id = 0x054C, d.product_id = 0x09CC, d.name = "Test PS4 pad";
  else if (t == "ps5") d.vendor_id = 0x054C, d.product_id = 0x0CE6, d.name = "Test PS5 pad";
  else if (t == "switch") d.vendor_id = 0x057E, d.product_id = 0x2009, d.name = "Test Switch Pro pad";
  else d.name = "Test generic pad";
  const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
  g_joy = id ? SDL_OpenJoystick(id) : nullptr;
  LOG_INFO("vpad: attached '%s' (id %u): %s", d.name, (unsigned)id, g_joy ? "ok" : SDL_GetError());
  if (const char* plan = getenv("BLITZ_VPAD_PLAN")) {
    std::stringstream ss(plan);
    std::string item;
    while (std::getline(ss, item, ',')) {
      size_t a = item.find(':'), b = a == std::string::npos ? a : item.find(':', a + 1);
      if (b == std::string::npos) continue;
      const double at = atof(item.substr(0, a).c_str());
      const std::string act = item.substr(a + 1, b - a - 1);
      const int btn = buttonId(item.substr(b + 1));
      if (btn < 0) continue;
      if (act == "tap") {
        g_steps.push_back({at, 0, btn});
        g_steps.push_back({at + 0.15, 1, btn});
      } else {
        g_steps.push_back({at, act == "up" ? 1 : 0, btn});
      }
    }
    std::stable_sort(g_steps.begin(), g_steps.end(), [](const Step& x, const Step& y) { return x.at < y.at; });
  }
}

void poll() {
  if (!g_joy) return;
  static bool started = false;
  if (!started) {
    started = true;
    g_start = std::chrono::steady_clock::now();
  }
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
  while (g_next < g_steps.size() && g_steps[g_next].at <= t) apply(g_steps[g_next++]);
}

}  // namespace testpad
