#include "overlay.h"

#include "cheats.h"
#include "pad_glyphs.h"
#include "settings.h"
#include "update_check.h"
#include "launcher_link.h"
#include "menu_look.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_scancode.h>
#include <dolphin/pad.h>
#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cctype>
#include <string>

namespace overlay {

namespace {

Actions g_actions{};
bool g_open = false;

struct ResolutionChoice {
  const char* label;
  float scale;
};
constexpr ResolutionChoice kResolutions[] = {
    {"Match window", 0.0f}, {"960p (2x)", 2.0f},  {"1440p (3x)", 3.0f},
    {"1920p (4x)", 4.0f},   {"2160p (4.5x)", 4.5f}, {"2880p (6x)", 6.0f},
};

int resolutionIndex(float scale) {
  for (int i = 0; i < (int)(sizeof(kResolutions) / sizeof(kResolutions[0])); i++)
    if (std::fabs(kResolutions[i].scale - scale) < 0.01f) return i;
  return 0;
}

void drawFps(float fps, unsigned long long frame) {
  ImGui::SetNextWindowPos(ImVec2(8, 8), ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.45f);
  ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                           ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
  static const bool frameNo = getenv("BLITZ_FRAMENO") != nullptr;  // debugging: match screenshots to dumps
  if (ImGui::Begin("##fps", nullptr, flags)) {
    if (frameNo) ImGui::Text("%.0f fps  frame %llu", fps, frame);
    else ImGui::Text("%.0f fps", fps);
  }
  ImGui::End();
}

// --- look ---------------------------------------------------------------------------
// The launcher's look for this game (menu_look.h): its palette, rounded plates, capital letters.
const ImVec4 kGold = look::rgb(look::kAccent);  // values, highlights
const ImVec4 kRed = look::rgb(look::kDanger);   // problems
const ImVec4 kGreen = look::rgb(look::kOk);
ImFont* g_fontBody = nullptr;
ImFont* g_fontTitle = nullptr;
// Rasterized at several sizes; the next larger one is scaled down a little (scaling far down loses thin strokes).
constexpr float kFontPx[] = {22, 33, 50, 75};
constexpr int kFontSizes = 4;
ImFont* g_bodies[kFontSizes] = {};
ImFont* g_titles[kFontSizes] = {};
float g_unit = 1.0f;              // the launcher's unit: 1/800 of the window's height, less in narrow windows

void applyStyle(float u) {
  using namespace look;
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowRounding = s.ChildRounding = s.PopupRounding = 20 * u;
  s.FrameRounding = s.GrabRounding = 8 * u;
  s.ScrollbarRounding = 5 * u;
  s.WindowBorderSize = 0;
  s.ChildBorderSize = s.PopupBorderSize = s.FrameBorderSize = 1;
  s.WindowPadding = ImVec2(18 * u, 16 * u);
  s.FramePadding = ImVec2(12 * u, 7 * u);
  s.ItemSpacing = ImVec2(12 * u, 10 * u);
  s.ItemInnerSpacing = ImVec2(10 * u, 6 * u);
  s.CellPadding = ImVec2(6 * u, 4 * u);
  s.ScrollbarSize = 12 * u;
  s.GrabMinSize = 16 * u;
  ImVec4* c = s.Colors;
  c[ImGuiCol_WindowBg] = rgb(kBg, 0.94f);
  c[ImGuiCol_ChildBg] = rgb(kSurface);
  c[ImGuiCol_PopupBg] = rgb(kSurface);
  c[ImGuiCol_ModalWindowDimBg] = rgb(kBg, 0.7f);
  c[ImGuiCol_Border] = rgb(kText, 0.14f);
  c[ImGuiCol_Text] = rgb(kText);
  c[ImGuiCol_TextDisabled] = rgb(kMuted);
  c[ImGuiCol_FrameBg] = rgb(kSurface2);
  c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_FrameBgActive] = rgb(kFocusSurface);
  c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = rgb(kAccent);
  c[ImGuiCol_SliderGrabActive] = rgb(kAccentFocus);
  c[ImGuiCol_Button] = rgb(kSurface2);
  c[ImGuiCol_ButtonHovered] = c[ImGuiCol_ButtonActive] = rgb(kFocusSurface);
  c[ImGuiCol_Header] = rgb(kSurface2);
  c[ImGuiCol_HeaderHovered] = c[ImGuiCol_HeaderActive] = rgb(kFocusSurface);
  c[ImGuiCol_Separator] = rgb(kText, 0.14f);
  c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ScrollbarGrab] = rgb(kFocusSurface);
  c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = rgb(kMuted);
  c[ImGuiCol_NavCursor] = rgb(kFocus);  // the launcher's white focus ring
  c[ImGuiCol_PlotHistogram] = rgb(kAccent);
  c[ImGuiCol_TableHeaderBg] = rgb(kSurface2);
  c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_TableRowBgAlt] = rgb(kText, 0.03f);
}

// A button as the launcher draws it: a rounded plate; focused, a lighter plate with a glow in the accent.
enum class Plate { Normal, Primary, Current, Leave };
bool plate(const char* label, ImVec2 size, Plate kind = Plate::Normal) {
  using namespace look;
  const float u = g_unit;
  const bool primary = kind == Plate::Primary;
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 16 * u);
  ImGui::PushStyleColor(ImGuiCol_Button, rgb(primary ? kAccent : kind == Plate::Current ? kSurface2 : kSurface, primary ? 1.0f : 0.92f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, rgb(primary ? kAccentFocus : kFocusSurface));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, rgb(primary ? kAccentFocus : kFocusSurface));
  ImGui::PushStyleColor(ImGuiCol_Text, rgb(primary ? kOnAccent : kind == Plate::Current ? kAccent : kText));
  ImGui::PushStyleColor(ImGuiCol_Border, kind == Plate::Leave ? rgb(kDanger) : kind == Plate::Current ? rgb(kAccent, 0.6f) : rgb(kText, 0.14f));
  const bool pressed = ImGui::Button(label, size);
  ImGui::PopStyleColor(5);
  ImGui::PopStyleVar();
  if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) {
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    for (int i = 1; i <= 3; i++) {
      const float g = (1.0f + 1.5f * i) * u;
      ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), col(kAccent, 0.36f / i), 16 * u + g, 0, 2 * u);
    }
  }
  return pressed;
}

std::string capitals(const char* text) {
  std::string s(text);
  for (char& c : s) c = (char)toupper((unsigned char)c);
  return s;
}

void mutedText(const char* text) {  // wrapped, unlike TextDisabled
  ImGui::PushStyleColor(ImGuiCol_Text, look::rgb(look::kMuted));
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

// --- controls ---------------------------------------------------------------------
const char* buttonLabel(PADButton b) {
  switch (b) {
  case PAD_BUTTON_LEFT: return "D-pad left";
  case PAD_BUTTON_RIGHT: return "D-pad right";
  case PAD_BUTTON_DOWN: return "D-pad down";
  case PAD_BUTTON_UP: return "D-pad up";
  case PAD_TRIGGER_Z: return "Z";
  case PAD_TRIGGER_R: return "R (digital)";
  case PAD_TRIGGER_L: return "L (digital)";
  case PAD_BUTTON_A: return "A";
  case PAD_BUTTON_B: return "B";
  case PAD_BUTTON_X: return "X";
  case PAD_BUTTON_Y: return "Y";
  case PAD_BUTTON_START: return "Start";
  default: return "?";
  }
}

const char* axisLabel(PADAxis a) {
  static const char* names[PAD_AXIS_COUNT] = {"Stick right", "Stick left", "Stick up", "Stick down",
                                              "C-stick right", "C-stick left", "C-stick up", "C-stick down",
                                              "L (analog)", "R (analog)"};
  return a < PAD_AXIS_COUNT ? names[a] : "?";
}

// Key capture: which binding waits for a key (-1 none; buttons 0..11, axes 100..109).
int g_capture = -1;
bool g_captureArmed = false;  // all keys released since the capture started

void pollCapture() {
  if (g_capture < 0) return;
  int count = 0;
  const bool* keys = SDL_GetKeyboardState(&count);
  bool any = false;
  int pressed = -1;
  for (int sc = 1; sc < count; sc++) {
    if (!keys[sc]) continue;
    any = true;
    if (pressed < 0) pressed = sc;
  }
  if (!g_captureArmed) {
    g_captureArmed = !any;  // wait until the click/Enter that started it is released
    return;
  }
  if (pressed < 0) return;
  if (pressed != SDL_SCANCODE_ESCAPE) {
    u32 n = 0;
    if (g_capture < 100) {
      PADKeyButtonBinding* bindings = PADGetKeyButtonBindings(0, &n);
      if (bindings && (u32)g_capture < n) PADSetKeyButtonBinding(0, {pressed, bindings[g_capture].padButton});
    } else {
      PADKeyAxisBinding* axes = PADGetKeyAxisBindings(0, &n);
      if (axes && (u32)(g_capture - 100) < n) {
        PADKeyAxisBinding b = axes[g_capture - 100];
        b.scancode = pressed;
        PADSetKeyAxisBinding(0, b);
      }
    }
    PADSerializeMappings();
  }
  g_capture = -1;
}

void bindingRow(int id, const char* label, s32 scancode) {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::TextUnformatted(label);
  ImGui::TableSetColumnIndex(1);
  if (g_capture == id) ImGui::TextColored(kGold, "press a key (Esc cancels)");
  else ImGui::TextUnformatted(scancode > 0 ? SDL_GetScancodeName((SDL_Scancode)scancode) : "-");
  ImGui::TableSetColumnIndex(2);
  ImGui::PushID(id);
  if (ImGui::SmallButton("Change")) {
    g_capture = id;
    g_captureArmed = false;
  }
  ImGui::PopID();
}

// The gamepad table: each GameCube button and what to press for it on the pad (in its own style).
void padRow(const char* gc, PADButton b, bool menu = false) {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::TextUnformatted(gc);
  ImGui::TableSetColumnIndex(1);
  if (menu) glyphs::drawMenuButton();
  else glyphs::drawPad(b);
}

void drawControls() {
  settings::Settings& st = settings::get();
  int g = (int)st.buttonGlyphs;
  if (ImGui::Combo("Button prompts", &g, "Automatic\0Xbox\0PlayStation\0Nintendo\0GameCube\0Keyboard\0")) {
    st.buttonGlyphs = (settings::ButtonGlyphs)g;
    settings::save();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Which buttons this menu shows. Automatic follows what you used last: the keyboard, or the "
                      "type of your gamepad.");
  if (st.buttonGlyphs == settings::ButtonGlyphs::Auto) {
    ImGui::SameLine();
    ImGui::TextDisabled("(now: %s)", glyphs::styleName(glyphs::active()));
  }
  ImGui::Spacing();
  ImGui::TextUnformatted("Gamepad (player 1):");
  if (ImGui::BeginTable("padbuttons", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
    ImGui::TableSetupColumn("GameCube button", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8);
    ImGui::TableSetupColumn("Press", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 11);
    ImGui::TableHeadersRow();
    padRow("A", PAD_BUTTON_A);
    padRow("B", PAD_BUTTON_B);
    padRow("X", PAD_BUTTON_X);
    padRow("Y", PAD_BUTTON_Y);
    padRow("Z", PAD_TRIGGER_Z);
    padRow("L", PAD_TRIGGER_L);
    padRow("R", PAD_TRIGGER_R);
    padRow("Start", PAD_BUTTON_START);
    if (glyphs::padStyle() != glyphs::Style::GameCube) padRow("Open this menu", PAD_BUTTON_START, true);
    ImGui::EndTable();
  }
  if (glyphs::xboxPositions()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Buttons keep the GameCube pad's positions: B is the X button, X is the B button.");
    ImGui::PopStyleColor();
  }
  mutedText("Z + Start also opens this menu. The launcher's Controls page changes gamepad buttons.");
  ImGui::Separator();
  pollCapture();
  u32 pads = PADCount();
  if (pads == 0) ImGui::TextDisabled("No gamepad connected.");
  for (u32 i = 0; i < pads; i++) ImGui::Text("Gamepad %u: %s", i + 1, PADGetNameForControllerIndex(i));
  ImGui::Separator();
  ImGui::TextUnformatted("Keyboard (player 1):");
  u32 nb = 0, na = 0;
  PADKeyButtonBinding* buttons = PADGetKeyButtonBindings(0, &nb);
  PADKeyAxisBinding* axes = PADGetKeyAxisBindings(0, &na);
  float h = ImGui::GetTextLineHeightWithSpacing() * 12;
  if (ImGui::BeginTable("keys", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, h))) {
    for (u32 i = 0; axes && i < na; i++) bindingRow(100 + (int)i, axisLabel(axes[i].padAxis), axes[i].scancode);
    for (u32 i = 0; buttons && i < nb; i++) bindingRow((int)i, buttonLabel(buttons[i].padButton), buttons[i].scancode);
    ImGui::EndTable();
  }
  if (ImGui::Button("Reset keyboard to defaults")) {
    PADRestoreDefaultKeyBindings(0);
    PADSerializeMappings();
  }
  ImGui::TextDisabled("Esc / F1: this menu   Alt+Enter / F11: fullscreen");
}

// A system UI font when there is one (nothing to ship): Segoe UI on Windows, DejaVu/Noto on Linux.
void loadFonts() {
  ImGuiIO& io = ImGui::GetIO();
  const char* body[] = {"C:/Windows/Fonts/segoeui.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                        "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"};
  const char* title[] = {"C:/Windows/Fonts/seguibl.ttf", "C:/Windows/Fonts/segoeuib.ttf",
                         "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                         "/usr/share/fonts/noto/NotoSans-Bold.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"};
  auto load = [&](const char* const* paths, size_t n, float px) -> ImFont* {
    for (size_t i = 0; i < n; i++) {
      if (FILE* f = fopen(paths[i], "rb")) {
        fclose(f);
        if (ImFont* font = io.Fonts->AddFontFromFileTTF(paths[i], px)) return font;
      }
    }
    return nullptr;
  };
  for (int i = 0; i < kFontSizes; i++) {
    g_bodies[i] = load(body, sizeof(body) / sizeof(body[0]), kFontPx[i]);
    if (!g_bodies[i]) {
      ImFontConfig cfg;
      cfg.SizePixels = 13;
      g_bodies[i] = i ? g_bodies[0] : io.Fonts->AddFontDefault(&cfg);
    }
    g_titles[i] = load(title, sizeof(title) / sizeof(title[0]), kFontPx[i] * 1.4f);
    if (!g_titles[i]) g_titles[i] = g_bodies[i];
  }
  g_fontBody = g_bodies[0];
  g_fontTitle = g_titles[0];
  io.FontDefault = g_fontBody;
}

// --- controller ----------------------------------------------------------------------
// Pad buttons arrive as GameCube PAD bits; the menu is driven as ImGui keyboard navigation so GC
// adapters and any SDL gamepad behave the same.
unsigned short g_padHeld = 0, g_padPrev = 0;
bool g_holdInput = false;  // after the menu toggled: pads stay away from the game until released
int g_section = 0;  // the selected menu section
enum Section { kDisplay, kAudio, kControls, kCheats, kDisc, kUpdate, kAbout, kSectionCount };
const char* kSectionNames[kSectionCount] = {"Display", "Audio", "Controls", "Cheats", "Disc", "Update", "About"};
// Two panes: the section list and the section's options. Choosing a section moves the highlight
// into its options; B (Backspace) moves it back to the list. Only the menu key closes the menu.
enum class Focus { None, Sections, Content };
Focus g_focusTo = Focus::Sections;  // a focus move requested for this frame
bool g_popupWasOpen = false;        // last frame: B then belongs to the popup (ImGui closes it)

void feedNav() {
  ImGuiIO& io = ImGui::GetIO();
  unsigned short now = g_padHeld, changed = now ^ g_padPrev;
  auto key = [&](unsigned short bit, ImGuiKey k) {
    if (changed & bit) io.AddKeyEvent(k, (now & bit) != 0);
  };
  key(PAD_BUTTON_UP, ImGuiKey_UpArrow);
  key(PAD_BUTTON_DOWN, ImGuiKey_DownArrow);
  key(PAD_BUTTON_LEFT, ImGuiKey_LeftArrow);
  key(PAD_BUTTON_RIGHT, ImGuiKey_RightArrow);
  key(PAD_BUTTON_A, ImGuiKey_Space);   // activate / toggle
  key(PAD_BUTTON_B, ImGuiKey_Escape);  // cancel
  g_padPrev = now;
}

// Edge-triggered pad buttons for this frame (menu-level actions: sections, closing).
unsigned short g_padPressed = 0;

// --- sections ------------------------------------------------------------------------
bool drawDisplay(settings::Settings& st) {
  bool changed = false;
  {
      bool fs = st.fullscreen;
      if (ImGui::Checkbox("Fullscreen (Alt+Enter / F11)", &fs)) {
        st.fullscreen = fs;
        if (g_actions.setFullscreen) g_actions.setFullscreen(fs);
        changed = true;
      }
      if (ImGui::Checkbox("Widescreen (Hor+)", &st.widescreen)) {
        if (g_actions.applyDisplay) g_actions.applyDisplay();
        changed = true;
      }
      ImGui::BeginDisabled(!st.widescreen);
      if (ImGui::Checkbox("Stretch menus to fill the screen", &st.stretchMenus)) changed = true;
      int hud = st.hud == settings::Hud2D::Stretched ? 1 : 0;
      if (ImGui::Combo("In-game HUD", &hud, "4:3 centered\0Stretched to fill\0")) {
        st.hud = hud ? settings::Hud2D::Stretched : settings::Hud2D::Centered;
        changed = true;
      }
      ImGui::EndDisabled();
      int res = resolutionIndex(st.resolutionScale);
      if (ImGui::BeginCombo("Internal resolution", kResolutions[res].label)) {
        for (int i = 0; i < (int)(sizeof(kResolutions) / sizeof(kResolutions[0])); i++) {
          if (ImGui::Selectable(kResolutions[i].label, i == res)) {
            st.resolutionScale = kResolutions[i].scale;
            if (g_actions.applyDisplay) g_actions.applyDisplay();
            changed = true;
          }
        }
        ImGui::EndCombo();
      }
      changed |= ImGui::Checkbox("Show FPS counter", &st.showFps);
      changed |= ImGui::Checkbox("Skip intro movies at start", &st.skipLogos);
      ImGui::Separator();
      ImGui::TextDisabled("Applied on the next start:");
      int msaa = st.msaa == 8 ? 3 : st.msaa == 4 ? 2 : st.msaa == 2 ? 1 : 0;
      if (ImGui::Combo("Anti-aliasing (MSAA)", &msaa, "Off\0" "2x\0" "4x\0" "8x\0")) {
        st.msaa = 1u << msaa;
        changed = true;
      }
      int aniso = (int)st.anisotropy;
      if (ImGui::SliderInt("Anisotropic filtering", &aniso, 1, 16)) {
        st.anisotropy = (uint32_t)aniso;
        changed = true;
      }
      changed |= ImGui::Checkbox("VSync", &st.vsync);
      changed |= ImGui::Checkbox("Load texture packs (Textures/GO3E5D)", &st.texturePacks);
      changed |= ImGui::Checkbox("Dump textures (for pack makers)", &st.dumpTextures);
  }
  return changed;
}

bool drawAudio(settings::Settings& st) {
  bool changed = false;
  if (ImGui::SliderInt("Volume", &st.volume, 0, 100, "%d%%")) {
    if (g_actions.setVolume) g_actions.setVolume(st.mute ? 0.0f : st.volume / 100.0f);
    changed = true;
  }
  if (ImGui::Checkbox("Mute", &st.mute)) {
    if (g_actions.setVolume) g_actions.setVolume(st.mute ? 0.0f : st.volume / 100.0f);
    changed = true;
  }
  return changed;
}

bool drawCheats(settings::Settings& st) {
  bool changed = false;
  ImGui::TextWrapped("The game's own cheat codes, without entering them on the matchup screen. "
                     "Gold ones work right away; the rest from the next game.");
  ImGui::Spacing();
  if (ImGui::BeginTable("cheats", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    for (int i = 0; i < cheats::kCount; i++) {
      const cheats::Cheat& ch = cheats::kList[i];
      uint64_t b = 1ull << ch.id;
      bool on = (st.cheats & b) != 0;
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      if (ch.live) ImGui::PushStyleColor(ImGuiCol_Text, kGold);
      bool clicked = ImGui::Checkbox(ch.name, &on);
      if (ch.live) ImGui::PopStyleColor();
      ImGui::TableSetColumnIndex(1);
      ImGui::TextDisabled("%s", ch.info);
      if (clicked) {
        uint64_t before = st.cheats;
        st.cheats = on ? (st.cheats | b) : (st.cheats & ~b);
        if (on && ch.excludes != 0xFF) st.cheats &= ~(1ull << ch.excludes);
        cheats::applyNow(st.cheats, before);  // the game is paused while the menu is open
        changed = true;
      }
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("All off")) {
    cheats::applyNow(0, st.cheats);
    st.cheats = 0;
    changed = true;
  }
  return changed;
}

void drawAbout(settings::Settings& st) {
  ImGui::TextWrapped("NFL Blitz 2003 PC port: the GameCube executable from your own disc, statically "
                     "recompiled to native code, rendered with Aurora.");
  ImGui::Spacing();
  ImGui::TextWrapped("Disc: %s", st.disc.c_str());
  ImGui::TextWrapped("Settings: %s", settings::path().c_str());
}

// Disc: the disc image the game starts from, and choosing another one (used from the next start).
std::string g_discMessage;
bool g_discChanged = false;

void drawDisc(settings::Settings& st) {
  ImGui::TextDisabled("The game reads your NFL Blitz 2003 (USA) disc image every time it starts:");
  ImGui::TextWrapped("%s", st.disc.empty() ? "(none chosen yet)" : st.disc.c_str());
  ImGui::Spacing();
  if (ImGui::Button("Choose a different disc image...") && g_actions.chooseDisc) {
    std::string message;
    if (g_actions.chooseDisc(&message)) {
      g_discChanged = true;
      g_discMessage.clear();
    } else if (!message.empty()) {
      g_discMessage = message;
    }
  }
  if (!g_discMessage.empty()) ImGui::TextColored(kRed, "%s", g_discMessage.c_str());
  if (g_discChanged) {
    ImGui::Spacing();
    ImGui::TextColored(kGreen, "Saved. The game starts from this disc after a restart.");
    if (ImGui::Button("Restart now") && g_actions.restart) g_actions.restart();
  }
}

// Update: this version, the latest GitHub release, and installing it (update_check.h).
void drawUpdate(settings::Settings& st, bool* changed) {
  update::Release r = update::checkStatus();
  update::Install in = update::installStatus();
  ImGui::Text("This version: %s", update::version());
  ImGui::Spacing();
  if (update::managedByLauncher()) {
    ImGui::TextWrapped("The launcher keeps this game up to date.");
    return;
  }
  switch (r.state) {
  case update::Release::Idle: ImGui::TextDisabled("Not checked yet."); break;
  case update::Release::Checking: ImGui::Text("Checking GitHub for a new release..."); break;
  case update::Release::UpToDate:
    ImGui::TextColored(kGreen, "Up to date (latest release: %s).", r.latest.c_str());
    break;
  case update::Release::NoReleases: ImGui::TextDisabled("No release has been published yet."); break;
  case update::Release::Failed: ImGui::TextColored(kRed, "Could not check: %s", r.error.c_str()); break;
  case update::Release::Available: ImGui::TextColored(kGold, "%s is available.", r.latest.c_str()); break;
  }
  ImGui::Spacing();
  const bool busy = in.state == update::Install::Downloading || in.state == update::Install::Verifying ||
                    in.state == update::Install::Extracting || in.state == update::Install::Installing;
  if (r.state == update::Release::Available && in.state != update::Install::Done) {
    std::string why;
    if (update::canInstall(r, why)) {
      ImGui::BeginDisabled(busy);
      if (ImGui::Button(("Download and install " + r.latest).c_str())) update::installStart(r);
      ImGui::EndDisabled();
    } else {
      ImGui::TextWrapped("It cannot be installed here (%s).", why.c_str());
      if (ImGui::Button("Open the release page")) update::openPage(r.page);
    }
  }
  if (busy) {
    const char* step = in.state == update::Install::Downloading  ? "Downloading"
                       : in.state == update::Install::Verifying  ? "Checking the download"
                       : in.state == update::Install::Extracting ? "Unpacking"
                                                                 : "Installing";
    ImGui::Text("%s...", step);
    ImGui::ProgressBar(in.state == update::Install::Downloading ? in.fraction : 1.0f, ImVec2(-1, 0));
  }
  if (in.state == update::Install::Failed) ImGui::TextColored(kRed, "The update failed: %s", in.error.c_str());
  if (in.state == update::Install::Done) {
    ImGui::TextColored(kGreen, "%s is installed. Restart to play it.", r.latest.c_str());
    if (ImGui::Button("Restart now") && g_actions.restart) g_actions.restart();
  }
  if (!busy && r.state != update::Release::Checking && in.state != update::Install::Done) {
    if (ImGui::Button("Check now")) update::checkStart();
  }
  ImGui::Spacing();
  ImGui::Separator();
  *changed |= ImGui::Checkbox("Check for updates when the game starts", &st.updateCheck);
  if (!r.notes.empty() && r.state == update::Release::Available) {
    ImGui::Spacing();
    ImGui::TextDisabled("Release notes");
    ImGui::TextWrapped("%s", r.notes.c_str());
  }
}

// Footer prompts in the style of the controller (pad_glyphs.h): what to press on it.
void hintAction(const char* action) {
  ImGui::SameLine(0, 4);
  ImGui::TextDisabled("%s", action);
  ImGui::SameLine(0, 14);
}
void hintJoin(const char* sep) {
  ImGui::SameLine(0, 3);
  ImGui::TextDisabled("%s", sep);
  ImGui::SameLine(0, 3);
}

void footerHints() {
  if (glyphs::active() == glyphs::Style::Keyboard) {
    glyphs::drawKey("Enter");
    hintAction("select");
    glyphs::drawKey("Backspace");
    hintAction("back");
    glyphs::draw(PAD_TRIGGER_L);
    hintJoin("/");
    glyphs::draw(PAD_TRIGGER_R);
    hintAction("section");
    glyphs::drawKey("Esc");
    hintAction("close");
    return;
  }
  glyphs::draw(PAD_BUTTON_A);
  hintAction("select");
  glyphs::draw(PAD_BUTTON_B);
  hintAction("back");
  glyphs::draw(PAD_TRIGGER_L);
  hintJoin("/");
  glyphs::draw(PAD_TRIGGER_R);
  hintAction("section");
  if (glyphs::active() == glyphs::Style::GameCube) {
    glyphs::draw(PAD_TRIGGER_Z);
    hintJoin("+");
    glyphs::draw(PAD_BUTTON_START);
  } else {
    glyphs::drawMenuButton();
  }
  hintAction("close");
}

// A question over the menu, as the launcher's pages: a card with a heading. Esc, Backspace and B close it
// (dialogBack). Call ImGui::EndPopup when it returns true.
bool beginDialog(const char* id, const char* heading, float width) {
  const float u = g_unit;
  const ImVec2 screen = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(screen.x * 0.5f, screen.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(width * u, 0), ImVec2(width * u, screen.y));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(36 * u, 30 * u));
  const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                                                            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                            ImGuiWindowFlags_NoScrollbar);
  ImGui::PopStyleVar();
  if (!open) return false;
  ImGui::PushFont(g_fontTitle);
  ImGui::TextUnformatted(heading);
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, 4 * u));
  return true;
}

void dialogBack(const char* label) {  // the last button; it has the focus, so going on takes a deliberate move
  const bool pressed = plate(label, ImVec2(180 * g_unit, 52 * g_unit));
  ImGui::SetItemDefaultFocus();
  if (pressed || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
    ImGui::CloseCurrentPopup();
}

// The launcher's "Buy me a coffee": the mug beside the words, in the bottom right corner.
bool coffeeButton(ImVec2 rightMiddle) {
  const float u = g_unit;
  const char* label = "Buy me a coffee";
  const ImVec2 size(ImGui::CalcTextSize(label).x + 68 * u, 48 * u);
  const ImVec2 at(rightMiddle.x - size.x, rightMiddle.y - size.y * 0.5f);
  ImGui::SetCursorScreenPos(at);
  // The words sit right of the mug: centered in what the mug leaves free.
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(1.0f, 0.5f));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(16 * u, 7 * u));
  const bool pressed = plate(label, size);
  ImGui::PopStyleVar(2);
  look::drawMug(ImGui::GetWindowDrawList(), ImVec2(at.x + 11 * u, at.y + 8 * u), 32 * u);
  return pressed;
}

// What the button leads to is shown before anything opens, with a QR code for a phone.
void coffeeDialog() {
  if (!beginDialog("##coffee", "Buy me a coffee", 760)) return;
  const float u = g_unit;
  ImGui::TextWrapped("This opens the following address in your web browser:");
  ImGui::TextColored(kGold, "%s", look::kCoffeeUrl);
  ImGui::Dummy(ImVec2(0, 4 * u));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float side = look::drawCoffeeQr(ImGui::GetWindowDrawList(), at, 190 * u);
  ImGui::Dummy(ImVec2(side, side));
  ImGui::SameLine(0, 22 * u);
  ImGui::BeginGroup();
  ImGui::Dummy(ImVec2(0, side * 0.12f));
  mutedText("Or scan this code with your phone to open the page there.");
  ImGui::Dummy(ImVec2(0, 4 * u));
  mutedText("Voluntary. The game works fully without it.");
  ImGui::EndGroup();
  ImGui::Dummy(ImVec2(0, 8 * u));
  if (plate("Open in your browser", ImVec2(300 * u, 52 * u))) {
    update::openPage(look::kCoffeeUrl);
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine(0, 14 * u);
  dialogBack("Back");
  ImGui::EndPopup();
}

void quitDialog() {
  if (!beginDialog("##quit", "Quit NFL Blitz 2003?", 520)) return;
  if (plate("Quit", ImVec2(180 * g_unit, 52 * g_unit), Plate::Leave) && g_actions.quit) g_actions.quit();
  ImGui::SameLine(0, 14 * g_unit);
  dialogBack("Cancel");
  ImGui::EndPopup();
}

// Laid out as the launcher: the paused game under a scrim, the logo at the top left, a column with Resume
// and the sections, the section's page in a card, the prompts and the coffee button at the bottom.
void drawSettings() {
  using namespace look;
  settings::Settings& st = settings::get();
  const ImVec2 screen = ImGui::GetIO().DisplaySize;
  const float u = g_unit;
  // Menu-level actions: L/R switch sections; B (Backspace) goes back to the section list (a popup
  // or an active widget takes it first). The menu itself closes only with the menu key.
  if (!g_popupWasOpen) {
    if (g_padPressed & PAD_TRIGGER_L) g_section = (g_section + kSectionCount - 1) % kSectionCount;
    if (g_padPressed & PAD_TRIGGER_R) g_section = (g_section + 1) % kSectionCount;
  }
  const bool back = (g_padPressed & PAD_BUTTON_B) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false);
  if (back && !g_popupWasOpen && !ImGui::IsAnyItemActive() && g_capture < 0) g_focusTo = Focus::Sections;
  // BLITZ_MENU_TAB=<section> selects that section once (screenshots).
  if (static const char* startTab = getenv("BLITZ_MENU_TAB"); startTab) {
    for (int i = 0; i < kSectionCount; i++)
      if (!strcmp(startTab, kSectionNames[i])) g_section = i;
    startTab = nullptr;
  }
  ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
  ImGui::SetNextWindowSize(screen, ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  const bool shown = ImGui::Begin("##settings", nullptr,
                                  ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar(2);
  if (!shown) {
    ImGui::End();
    return;
  }
  const bool settled = !ImGui::IsWindowAppearing();  // ImGui picks a focus of its own in the first frame
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilledMultiColor(ImVec2(0, 0), screen, col(kBg, 0.88f), col(kBg, 0.72f), col(kBg, 0.92f), col(kBg, 0.96f));

  const float margin = 56 * u, promptHeight = 76 * u;
  // Header: the disc's logo (or the name) and what this is.
  float y = 26 * u;
  if (const Picture* logo = look::logo()) {
    const float h = 84 * u, w = h * logo->width / logo->height;
    dl->AddImage(logo->texture, ImVec2(margin, y), ImVec2(margin + w, y + h));
    ImGui::SetCursorScreenPos(ImVec2(margin + w + 24 * u, y + (h - ImGui::GetTextLineHeight()) * 0.5f));
    y += h;
  } else {
    ImGui::SetCursorScreenPos(ImVec2(margin, y + 20 * u));
    ImGui::PushFont(g_fontTitle);
    ImGui::TextUnformatted("NFL BLITZ 2003");
    ImGui::PopFont();
    ImGui::SameLine(0, 24 * u);
    ImGui::AlignTextToFramePadding();
    y += 84 * u;
  }
  ImGui::TextDisabled("Settings  -  game paused");
  const float top = y + 16 * u, bottom = screen.y - promptHeight;
  const float columnWidth = 300 * u;
  const float edge = 8 * u;  // room for the focus ring and its glow inside the column's clipping
  bool changed = false;
  bool openQuit = false;

  // The column: Resume (the main action, in the accent), the sections, Open Launcher (when there is one), Quit.
  ImGui::SetCursorScreenPos(ImVec2(margin - edge, top - edge));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(edge, edge));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * u, 7 * u));
  ImGui::BeginChild("##sections", ImVec2(columnWidth + 2 * edge, bottom - top + 2 * edge),
                    ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
  ImGui::PushFont(g_fontTitle);
  if (plate("RESUME", ImVec2(columnWidth, 60 * u), Plate::Primary)) g_open = false;
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(0, 1 * u));
  // A newer release is out (not when a launcher keeps the game up to date: the page says so).
  const bool updateReady = !update::managedByLauncher() && update::checkStatus().state == update::Release::Available;
  for (int i = 0; i < kSectionCount; i++) {
    const bool current = g_section == i;
    if (current && settled && g_focusTo == Focus::Sections) {
      ImGui::SetKeyboardFocusHere();
      ImGui::SetNavCursorVisible(true);
      g_focusTo = Focus::None;
    }
    const std::string label = i == kUpdate && updateReady ? "UPDATE AVAILABLE" : capitals(kSectionNames[i]);
    ImGui::PushID(i);
    if (plate((label + "###section").c_str(), ImVec2(columnWidth, 45 * u), current ? Plate::Current : Plate::Normal)) {
      g_section = i;
      g_focusTo = Focus::Content;  // into the section's options
    }
    ImGui::PopID();
  }
  ImGui::Dummy(ImVec2(0, 1 * u));
  if (g_actions.openLauncher && launcher::available() && plate("Open Launcher", ImVec2(columnWidth, 45 * u)))
    g_actions.openLauncher();
  if (plate("Quit game", ImVec2(columnWidth, 45 * u), Plate::Leave)) openQuit = true;
  // Down from the last entry goes to the coffee button (ImGui would pick something in the page beside it).
  const bool toCoffee = ImGui::IsItemFocused() && !g_popupWasOpen && ImGui::IsKeyPressed(ImGuiKey_DownArrow);
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();

  // The page: a card with the section's heading and what it is about.
  static const char* const kHints[kSectionCount] = {
      "Window, picture shape, resolution and textures.",
      "How loud the game is.",
      "Button prompts, your gamepad's buttons and the keyboard.",
      "For an easier, harder or sillier game.",
      "The disc image the game starts from.",
      "Newer versions of the port.",
      "What this is and where it keeps your files.",
  };
  const float cardX = margin + columnWidth + 32 * u;
  ImGui::SetCursorScreenPos(ImVec2(cardX, top));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(32 * u, 24 * u));
  ImGui::BeginChild("##content", ImVec2(screen.x - cardX - margin, bottom - top),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
  ImGui::PopStyleVar();
  ImGui::PushFont(g_fontTitle);
  ImGui::TextUnformatted(kSectionNames[g_section]);
  ImGui::PopFont();
  mutedText(kHints[g_section]);
  ImGui::Dummy(ImVec2(0, 4 * u));
  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
  if (g_focusTo == Focus::Content) {
    ImGui::SetKeyboardFocusHere();  // the section's first option
    ImGui::SetNavCursorVisible(true);
    g_focusTo = Focus::None;
  }
  switch (g_section) {
  case kDisplay: changed |= drawDisplay(st); break;
  case kAudio: changed |= drawAudio(st); break;
  case kControls: drawControls(); break;
  case kCheats: changed |= drawCheats(st); break;
  case kDisc: drawDisc(st); break;
  case kUpdate: drawUpdate(st, &changed); break;
  case kAbout: drawAbout(st); break;
  }
  ImGui::PopItemWidth();
  ImGui::EndChild();

  // The bottom line: what to press on the device in use, the version, the coffee button.
  const float middle = screen.y - promptHeight * 0.5f;
  const float textY = middle - ImGui::GetTextLineHeight() * 0.5f;
  if (toCoffee) ImGui::SetKeyboardFocusHere();
  if (coffeeButton(ImVec2(screen.x - margin, middle))) ImGui::OpenPopup("##coffee");
  const float coffeeX = ImGui::GetItemRectMin().x;
  ImGui::SetCursorScreenPos(ImVec2(margin, textY));
  footerHints();
  const std::string version = std::string("NFL Blitz 2003 PC ") + update::version();
  const float versionX = coffeeX - 24 * u - ImGui::CalcTextSize(version.c_str()).x;
  if (versionX > ImGui::GetCursorScreenPos().x + 10 * u)  // left out where there is no room
    ImGui::GetWindowDrawList()->AddText(ImVec2(versionX, textY), col(kMuted), version.c_str());
  ImGui::NewLine();

  if (openQuit) ImGui::OpenPopup("##quit");
  quitDialog();
  coffeeDialog();
  g_popupWasOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  ImGui::End();
  if (changed) settings::save();
}

}  // namespace

void init(const Actions& actions) {
  g_actions = actions;
  loadFonts();
  applyStyle(g_unit);
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}

void padInput(const unsigned short buttons[4], const signed char stickX[4], const signed char stickY[4]) {
  unsigned short held = 0;
  for (int i = 0; i < 4; i++) {
    unsigned short b = buttons[i];
    // The main stick navigates like the D-pad.
    if (stickY[i] > 50) b |= PAD_BUTTON_UP;
    if (stickY[i] < -50) b |= PAD_BUTTON_DOWN;
    if (stickX[i] < -50) b |= PAD_BUTTON_LEFT;
    if (stickX[i] > 50) b |= PAD_BUTTON_RIGHT;
    held |= b;
  }
  static unsigned short last = 0;
  unsigned short pressed = held & ~last;
  last = held;
  const unsigned short combo = PAD_TRIGGER_Z | PAD_BUTTON_START;
  if (g_holdInput && !held) g_holdInput = false;
  if ((held & combo) == combo && (pressed & combo)) {
    g_open = !g_open;
    g_focusTo = Focus::Sections;
    g_capture = -1;
    g_padHeld = g_padPrev = 0;
    g_holdInput = true;  // the game gets the pads back once everything is released
    return;
  }
  g_padPressed |= pressed;
  if (g_open) g_padHeld = held;
}

bool isOpen() { return g_open; }
bool ownsPads() { return g_open || g_holdInput; }
bool isCapturingKey() { return g_open && g_capture >= 0; }
bool wantsEscape() { return g_open && (g_capture >= 0 || g_popupWasOpen); }
void toggle() {
  g_open = !g_open;
  g_focusTo = Focus::Sections;  // a menu opens on its section list
  g_holdInput = true;
}
void close() {
  g_open = false;
  g_capture = -1;
}

void draw(float presentedFps, unsigned long long frame) {
  // Scale the UI with the window (the default font is tiny on large or high-DPI windows).
  ImGuiIO& io = ImGui::GetIO();
  // The launcher's unit; text is 22 units (15 px at least).
  const float u = std::max(0.5f, std::min(io.DisplaySize.y / 800.0f, io.DisplaySize.x / 1100.0f));
  if (u != g_unit) applyStyle(g_unit = u);
  const float px = std::clamp(22.0f * u, 15.0f, 90.0f);
  int size = 0;
  while (size + 1 < kFontSizes && kFontPx[size] < px * 1.1f) size++;
  g_fontBody = g_bodies[size];
  g_fontTitle = g_titles[size];
  io.FontGlobalScale = px / g_fontBody->FontSize;
  ImGui::PushFont(g_fontBody);
  if (settings::get().showFps || getenv("BLITZ_FRAMENO")) drawFps(presentedFps, frame);
  if (g_open) {
    std::string dir = settings::path();
    dir.resize(std::min(dir.size(), dir.find_last_of("/\\")));
    look::update(dir);
    feedNav();
    drawSettings();
  }
  ImGui::PopFont();
  g_padPressed = 0;
}

}  // namespace overlay
