// The settings menu's look, the same as the launcher's for this game: the palette Recomp Hub builds from
// recomp-hub.toml [theme], the logo of the player's own disc (<user dir>/launcher/logo.png, launcher_art.h)
// and the mug of the "Buy me a coffee" button (assets/ko-fi).
#pragma once

#include <imgui.h>

#include <cstdint>
#include <string>

namespace look {

// 0xRRGGBB, from primary #1D4E9E, accent #F5D020 and background #08132B (Recomp Hub ui_logic.rs palette()).
constexpr uint32_t kBg = 0x08132B, kSurface = 0x162137, kSurface2 = 0x242E44, kFocusSurface = 0x313E5C;
constexpr uint32_t kText = 0xF3F5F8, kMuted = 0xADB1BB, kAccent = 0xF5D020, kAccentFocus = 0xFFE924;
constexpr uint32_t kOnAccent = 0x10141C, kOk = 0x5BD49A, kDanger = 0xFF8A80, kFocus = 0xFFFFFF;

ImVec4 rgb(uint32_t color, float alpha = 1.0f);
inline ImU32 col(uint32_t color, float alpha = 1.0f) { return ImGui::GetColorU32(rgb(color, alpha)); }

struct Picture {
  ImTextureID texture{};
  int width = 0, height = 0;
};

// Each frame the menu is open: starts reading the logo (a missing one is made from the disc, on a worker
// thread) and makes the textures once their pictures are read.
void update(const std::string& userDir);
const Picture* logo();  // null until it is read, and when there is none

// The mug's frame for now, drawn into the square at `at`.
void drawMug(ImDrawList* dl, ImVec2 at, float size);

// The developer's support page, the same as the launcher's button, and its QR code (black on white, with the
// white border phones need) drawn as a square of at most `size`; returns its side.
extern const char* const kCoffeeUrl;
float drawCoffeeQr(ImDrawList* dl, ImVec2 at, float size);

}  // namespace look
