// The settings menu's look (see menu_look.h).
#include "menu_look.h"

#include "launcher_art.h"
#include "log.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_surface.h>
#include <aurora/imgui.h>

#include <atomic>
#include <cmath>
#include <filesystem>
#include <thread>
#include <vector>

// assets/ko-fi/rainbow-mug.png (CMakeLists.txt turns it into a source file)
extern const unsigned char kMugPng[];
extern const unsigned int kMugPngSize;

namespace look {

namespace {

struct Pixels {
  int width = 0, height = 0;
  std::vector<uint8_t> rgba;
};

bool decode(SDL_Surface* surface, Pixels& out) {
  if (!surface) return false;
  SDL_Surface* rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(surface);
  if (!rgba) return false;
  out.width = rgba->w;
  out.height = rgba->h;
  const size_t row = (size_t)rgba->w * 4;
  const uint8_t* src = static_cast<const uint8_t*>(rgba->pixels);
  out.rgba.reserve(row * rgba->h);
  for (int y = 0; y < rgba->h; y++, src += rgba->pitch) out.rgba.insert(out.rgba.end(), src, src + row);
  SDL_DestroySurface(rgba);
  return out.width > 0 && out.height > 0;
}

Picture upload(const Pixels& p) {
  return {aurora_imgui_add_texture((uint32_t)p.width, (uint32_t)p.height, p.rgba.data()), p.width, p.height};
}

Pixels g_logoPixels;
std::atomic<bool> g_logoRead{false};  // g_logoPixels is final
Picture g_logo, g_mug;
bool g_started = false, g_logoUploaded = false;

void readLogo(std::string dir) {
  if (!launcher_art::present(dir)) launcher_art::write(dir);  // the step --prepare does for the launcher
  const std::filesystem::path file = std::filesystem::u8path(dir) / "logo.png";
  const auto utf8 = file.u8string();
  if (!decode(SDL_LoadPNG(std::string(utf8.begin(), utf8.end()).c_str()), g_logoPixels)) {
    LOG_INFO("settings menu: no logo picture, showing the name instead");
    g_logoPixels = {};
  }
  g_logoRead = true;
}

constexpr int kMugFrames = 29, kMugColumns = 6, kMugFrame = 72;
constexpr double kMugFrameTime = 0.040;

// The QR code of kCoffeeUrl (version 3, level M), made with the qrcode crate the launcher uses.
constexpr int kQrSide = 29, kQrQuiet = 4;
const char* const kQr[kQrSide] = {
    "#######.#....###..#...#######",
    "#.....#.#...####.#.##.#.....#",
    "#.###.#.#..####...###.#.###.#",
    "#.###.#...#...##.#....#.###.#",
    "#.###.#.#.#..#.#..##..#.###.#",
    "#.....#...#####..##.#.#.....#",
    "#######.#.#.#.#.#.#.#.#######",
    "............#.#....##........",
    "#..######.#.######...#..#.###",
    "##.......###..#..###...##.##.",
    "..##..#.#.##..#.....####..#..",
    "##.###.##.#...##.###.##.##..#",
    "..#####.#..####....#####....#",
    ".......#.##......##...#######",
    "#..#.###...##.##.###...##.#.#",
    "..##.#.##..#.##.#.#.#..#..#.#",
    ".####.##...##..#...#...#.#...",
    "##.#.#......#....###...##.##.",
    "##.#.####....##.####.##..#..#",
    "##.......#.#.#.##....###.##..",
    "###.###...####...##.########.",
    "........###..#..#...#...##...",
    "#######.#....#.##..##.#.##...",
    "#.....#.#..###..###.#...#..##",
    "#.###.#.#...##.##.########...",
    "#.###.#.#####.#.#...##.....#.",
    "#.###.#..##.#...#...##.##.###",
    "#.....#...####.#..#..#.#.##.#",
    "#######.####..#..####.##.....",
};

}  // namespace

const char* const kCoffeeUrl = "https://ko-fi.com/8bitninja64";

ImVec4 rgb(uint32_t c, float alpha) {
  return ImVec4(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, alpha);
}

void update(const std::string& userDir) {
  if (!g_started) {
    g_started = true;
    std::thread(readLogo, userDir + "/launcher").detach();
    Pixels mug;
    if (decode(SDL_LoadPNG_IO(SDL_IOFromConstMem(kMugPng, kMugPngSize), true), mug)) g_mug = upload(mug);
  }
  if (g_logoRead && !g_logoUploaded) {
    g_logoUploaded = true;
    if (!g_logoPixels.rgba.empty()) g_logo = upload(g_logoPixels);
    g_logoPixels = {};
  }
}

const Picture* logo() { return g_logo.width ? &g_logo : nullptr; }

void drawMug(ImDrawList* dl, ImVec2 at, float size) {
  if (!g_mug.width) return;
  const int frame = (int)std::fmod(ImGui::GetTime() / kMugFrameTime, (double)kMugFrames);
  const float w = (float)kMugFrame / g_mug.width, h = (float)kMugFrame / g_mug.height;
  const ImVec2 uv((frame % kMugColumns) * w, (frame / kMugColumns) * h);
  dl->AddImage(g_mug.texture, at, ImVec2(at.x + size, at.y + size), uv, ImVec2(uv.x + w, uv.y + h));
}

float drawCoffeeQr(ImDrawList* dl, ImVec2 at, float size) {
  const int all = kQrSide + 2 * kQrQuiet;
  const float m = std::floor(size / all) < 1 ? 1.0f : std::floor(size / all);  // whole pixels: no seams
  at = ImVec2(std::floor(at.x), std::floor(at.y));
  dl->AddRectFilled(at, ImVec2(at.x + all * m, at.y + all * m), IM_COL32_WHITE);
  for (int y = 0; y < kQrSide; y++) {
    for (int x = 0; x < kQrSide; x++) {
      if (kQr[y][x] != '#') continue;
      const ImVec2 a(at.x + (x + kQrQuiet) * m, at.y + (y + kQrQuiet) * m);
      dl->AddRectFilled(a, ImVec2(a.x + m, a.y + m), IM_COL32_BLACK);
    }
  }
  return all * m;
}

}  // namespace look
