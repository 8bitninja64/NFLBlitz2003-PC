// "Recomp Options" inside the game's own Options screen.
//
// The front end is data-driven: shell.zip's <Screen>.wmp holds the screen's sprite list (WIPS/WIP)
// and its pages as WOMS (strings) + WOM (records) chunk pairs. Chunks: 4-byte tag, BE u32 size,
// body, padded to an even size; the file starts with "WIFF" + BE u32 size of the rest.
//   WOMS body: BE u32 page id, u32 0, NUL-terminated strings (offsets count from here).
//   WOM body:  BE u32 page id, then 36-byte records of LE fields:
//     [0] sprite index into the WIPS list, or 0x80000000 | string offset for text
//     [1] x  [2] y (640x448 layout)  [3] widget kind/flags  [4] ?  [5] widget id  [6] slot<<16 | style
//     [7] [8] float scale x/y (record 0: page size 640x448 in [4]/[5], page id in [7])
// Pages of Options.wmp: 0x40000000 the main page (left buttons), 0x101 playing conditions,
// 0x102/0x10102 play options, 0x103 controller config, 0x104/0x10104 audio, 0x100 the summary
// shown while EXIT is highlighted. A left button's widget id 0x01000000 | page shows that page while
// it is highlighted. Value widgets: 0x43NN on/off toggle, 0x22NN spinner (its text widget 0x02NN),
// 0x65NN slider; record[6] >> 16 is the value slot the screen code reads (800FB1F8(screen, slot)+0x30).
#include "disc_overlay.h"
#include "hle.h"
#include "log.h"
#include "pad_input.h"
#include "boot.h"
#include "guest_sched.h"
#include "recomp_menu.h"
#include "settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

struct Chunk {
  char tag[5] = {};
  std::vector<uint8_t> body;
};

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
void putBe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v;
}
void putLe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

bool parse(const std::vector<uint8_t>& f, std::vector<Chunk>& out) {
  if (f.size() < 8 || memcmp(f.data(), "WIFF", 4) != 0) return false;
  size_t o = 8;
  while (o + 8 <= f.size()) {
    Chunk c;
    memcpy(c.tag, f.data() + o, 4);
    uint32_t sz = be32(f.data() + o + 4);
    if (o + 8 + sz > f.size()) return false;
    c.body.assign(f.begin() + o + 8, f.begin() + o + 8 + sz);
    out.push_back(std::move(c));
    o += 8 + sz;
    o += o & 1;
  }
  return true;
}

std::vector<uint8_t> serialize(const std::vector<Chunk>& chunks) {
  std::vector<uint8_t> f(8);
  memcpy(f.data(), "WIFF", 4);
  for (const Chunk& c : chunks) {
    size_t o = f.size();
    f.resize(o + 8);
    memcpy(f.data() + o, c.tag, 4);
    putBe32(f.data() + o + 4, (uint32_t)c.body.size());
    f.insert(f.end(), c.body.begin(), c.body.end());
    if (f.size() & 1) f.push_back(0);
  }
  putBe32(f.data() + 4, (uint32_t)(f.size() - 8));
  return f;
}

constexpr size_t kRec = 36;

struct Rec {
  uint32_t w[9] = {};
  static Rec at(const std::vector<uint8_t>& body, size_t i) {
    Rec r;
    for (int k = 0; k < 9; k++) r.w[k] = le32(body.data() + 4 + i * kRec + 4 * k);
    return r;
  }
  void put(std::vector<uint8_t>& body, size_t i) const {
    for (int k = 0; k < 9; k++) putLe32(body.data() + 4 + i * kRec + 4 * k, w[k]);
  }
};
constexpr uint32_t kOne = 0x3F800000;  // 1.0f

size_t recCount(const Chunk& wom) { return (wom.body.size() - 4) / kRec; }

void insertRec(Chunk& wom, size_t i, const Rec& r) {
  wom.body.insert(wom.body.begin() + 4 + i * kRec, kRec, 0);
  r.put(wom.body, i);
}
void appendRec(Chunk& wom, const Rec& r) { insertRec(wom, recCount(wom), r); }

uint32_t addString(Chunk& woms, const char* s) {
  uint32_t off = (uint32_t)woms.body.size() - 8;
  woms.body.insert(woms.body.end(), s, s + strlen(s) + 1);
  return 0x80000000u | off;
}

int findPage(const std::vector<Chunk>& chunks, uint32_t page) {
  for (size_t i = 0; i + 1 < chunks.size(); i++)
    if (!strcmp(chunks[i].tag, "WOMS") && !strcmp(chunks[i + 1].tag, "WOM ") && chunks[i + 1].body.size() >= 4 &&
        be32(chunks[i + 1].body.data()) == page)
      return (int)i;
  return -1;
}

// --- rows -----------------------------------------------------------------------------------
// Each row edits a settings::Settings field directly (no copy of the state): get() gives the choice
// index shown, set(i) stores choice i. Toggles have two choices (the game's left/right buttons,
// value 0 = left); spinners cycle through their choices with left/right.
using recompmenu::kApplyDisplay;
using recompmenu::kApplyFullscreen;
using recompmenu::kApplyVolume;
constexpr uint32_t kApplyNone = 0;
constexpr uint32_t kRestart = 0x100;  // read at startup only

struct Row {
  const char* label;
  std::vector<const char*> choices;  // 2 + toggle: shown as the game's two-button toggle
  bool toggle;
  std::function<int()> get;
  std::function<void(int)> set;
  uint32_t apply;
};

struct Page {
  const char* title;
  std::vector<Row> rows;  // up to 4
  bool restartNote = false;  // rows marked * apply at the next start
};

constexpr uint32_t kResetButton = 0x0500049F;  // focus order follows (id & 0xFFF): between the rows and the page link

settings::Settings& st() { return settings::get(); }

Row onOff(const char* label, bool settings::Settings::*field, uint32_t apply = kApplyNone) {
  return {label, {"on", "off"}, true, [field] { return st().*field ? 0 : 1; },
          [field](int i) { st().*field = i == 0; }, apply};
}

const std::vector<Page>& pages() {
  static const std::vector<Page> p = [] {
    std::vector<Page> v;
    v.push_back({"display",
                 {onOff("fullscreen", &settings::Settings::fullscreen, kApplyFullscreen),
                  onOff("widescreen", &settings::Settings::widescreen, kApplyDisplay),
                  onOff("stretch menus", &settings::Settings::stretchMenus),
                  {"in-game hud", {"4:3", "full"}, true,
                   [] { return st().hud == settings::Hud2D::Stretched ? 1 : 0; },
                   [](int i) { st().hud = i ? settings::Hud2D::Stretched : settings::Hud2D::Centered; }, kApplyNone}}});
    v.push_back({"graphics",
                 {{"resolution", {"WINDOW", "960P", "1440P", "1920P", "2160P", "2880P"}, false,
                   [] {
                     static const float k[] = {0, 2, 3, 4, 4.5f, 6};
                     for (int i = 0; i < 6; i++)
                       if (std::fabs(st().resolutionScale - k[i]) < 0.01f) return i;
                     return 0;
                   },
                   [](int i) {
                     static const float k[] = {0, 2, 3, 4, 4.5f, 6};
                     st().resolutionScale = k[i];
                   },
                   kApplyDisplay},
                  {"anti-aliasing *", {"OFF", "2X MSAA", "4X MSAA", "8X MSAA"}, false,
                   [] { return st().msaa >= 8 ? 3 : st().msaa >= 4 ? 2 : st().msaa >= 2 ? 1 : 0; },
                   [](int i) { st().msaa = 1u << i; }, kRestart},
                  {"texture filtering *", {"1X", "2X", "4X", "8X", "16X"}, false,
                   [] {
                     int i = 0;
                     while (i < 4 && (1u << (i + 1)) <= st().anisotropy) i++;
                     return i;
                   },
                   [](int i) { st().anisotropy = 1u << i; }, kRestart},
                  onOff("texture packs *", &settings::Settings::texturePacks, kRestart)},
                 true});
    v.push_back({"performance",
                 {onOff("vsync *", &settings::Settings::vsync, kRestart),
                  onOff("show fps", &settings::Settings::showFps),
                  {"renderer *",
#ifdef _WIN32
                   {"AUTO", "D3D11", "D3D12", "VULKAN"},
#else
                   {"AUTO", "VULKAN"},
#endif
                   false,
                   [] {
                     const auto& c = pages()[2].rows[2].choices;
                     for (size_t i = 0; i < c.size(); i++) {
                       std::string n = c[i];
                       for (auto& ch : n) ch = (char)tolower((unsigned char)ch);
                       if (n == st().backend) return (int)i;
                     }
                     return 0;
                   },
                   [](int i) {
                     std::string n = pages()[2].rows[2].choices[i];
                     for (auto& ch : n) ch = (char)tolower((unsigned char)ch);
                     st().backend = n;
                   },
                   kRestart}},
                 true});
    v.push_back({"audio",
                 {{"volume", {"0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"}, false,
                   [] { return std::clamp((st().volume + 5) / 10, 0, 10); },
                   [](int i) { st().volume = i * 10; }, kApplyVolume},
                  onOff("mute", &settings::Settings::mute, kApplyVolume)}});
    v.push_back({"input",
                 {{"button prompts", {"AUTO", "XBOX", "PLAYSTATION", "NINTENDO", "GAMECUBE", "KEYBOARD"}, false,
                   [] { return (int)st().buttonGlyphs; },
                   [](int i) { st().buttonGlyphs = (settings::ButtonGlyphs)i; }, kApplyNone}}});
    // RecompLauncher keeps the game up to date: no update check row then (as in the F1 menu).
    const char* launcher = getenv("RECOMPLAUNCHER");
    std::vector<Row> adv{onOff("skip intro movies", &settings::Settings::skipLogos)};
    if (!launcher || strcmp(launcher, "1") != 0) adv.push_back(onOff("check for updates", &settings::Settings::updateCheck));
    adv.push_back(onOff("dump textures *", &settings::Settings::dumpTextures, kRestart));
    v.push_back({"advanced", adv, true});
    return v;
  }();
  return p;
}

// Widget ids / value slots of the generated pages (the game's own use slots 0x02..0x1A and 0x80..0x8F).
constexpr uint32_t kFirstSlot = 0x40;
uint32_t slotOf(size_t page, size_t row) { return kFirstSlot + (uint32_t)(page * 4 + row); }
uint32_t pageId(size_t page) { return 0x105 | (uint32_t)page << 16; }

std::vector<Chunk> buildPages() {
  std::vector<Chunk> out;
  const auto& ps = pages();
  for (size_t pi = 0; pi < ps.size(); pi++) {
    const Page& pg = ps[pi];
    Chunk strs, wom;
    memcpy(strs.tag, "WOMS", 4);
    memcpy(wom.tag, "WOM ", 4);
    strs.body.resize(8);
    putBe32(strs.body.data(), pageId(pi));
    wom.body.resize(4);
    putBe32(wom.body.data(), pageId(pi));
    appendRec(wom, Rec{{0, 0, 0, 0, 640, 448, 0, pageId(pi), 0}});
    // Category title in the game's yellow section-title style (as on the main menu's right panel).
    appendRec(wom, Rec{{addString(strs, pg.title), 485, 92, 31, 0, 0, 0x622, kOne, kOne}});
    static const uint32_t kRowY[] = {118, 168, 218, 268};
    for (size_t ri = 0; ri < pg.rows.size() && ri < 4; ri++) {
      const Row& r = pg.rows[ri];
      uint32_t y = kRowY[ri], slot = slotOf(pi, ri), n = (uint32_t)(pi * 4 + ri);
      if (r.toggle) {
        appendRec(wom, Rec{{0x23, 485, y + 17, 14, 0, 0x4340 + n, slot << 16, kOne, kOne}});
      } else {
        appendRec(wom, Rec{{0x32, 485, y + 17, 14, 0, 0x2240 + n, slot << 16, kOne, kOne}});
      }
      appendRec(wom, Rec{{addString(strs, r.label), 485, y, 31, 0, 0, 0x202, kOne, kOne}});
      if (r.toggle) {
        appendRec(wom, Rec{{addString(strs, r.choices[0]), 438, y + 22, 31, 0, 0, 2, kOne, kOne}});
        appendRec(wom, Rec{{addString(strs, r.choices[1]), 532, y + 22, 31, 0, 0, 2, kOne, kOne}});
      } else {
        appendRec(wom, Rec{{addString(strs, "x"), 485, y + 22, 31, 0, 0x0240 + n, 2, kOne, kOne}});
      }
    }
    bool last = pi + 1 == ps.size();
    if (last) {  // Reset to defaults: a plain button (the screen code ignores its action; OptionsMsg acts on it)
      appendRec(wom, Rec{{0x32, 485, kRowY[3] + 17, 14, 0, kResetButton, 0, kOne, kOne}});
      appendRec(wom, Rec{{addString(strs, "reset to defaults"), 485, kRowY[3] + 22, 31, 0, 0, 2, kOne, kOne}});
    }
    if (pg.restartNote) appendRec(wom, Rec{{addString(strs, "* applies at the next start"), 485, 322, 31, 0, 0, 2, kOne, kOne}});
    // Page link at the bottom, the game's own sub-page buttons: "more options" (0x02: next sub-page) and,
    // on the last page, "prev options" (0x03: previous sub-page; 0x02 there does not wrap around).
    appendRec(wom, Rec{{0x32, 485, 347, 14, 0, (last ? 0x03000000u : 0x02000000u) | (0x04A0 + (uint32_t)pi), 0, kOne, kOne}});
    appendRec(wom, Rec{{addString(strs, last ? "prev options" : "more options"), 485, 352, 31, 0, 0, 2, kOne, kOne}});
    out.push_back(std::move(strs));
    out.push_back(std::move(wom));
  }
  return out;
}

constexpr uint32_t kMainPage = 0x40000000, kRecompPage = 0x105;
constexpr uint32_t kRecompButton = 0x01000000 | kRecompPage;

std::vector<uint8_t> buildOptions(const std::vector<uint8_t>& orig) {
  std::vector<Chunk> chunks;
  if (!parse(orig, chunks)) return {};
  int mi = findPage(chunks, kMainPage);
  if (mi < 0 || findPage(chunks, kRecompPage) >= 0) return {};
  Chunk& strs = chunks[mi];
  Chunk& wom = chunks[mi + 1];

  // Left buttons (sprite 3, kind 15): five 50 px apart; make room for a sixth before EXIT.
  std::vector<size_t> buttons, labels;
  size_t n = recCount(wom);
  for (size_t i = 0; i < n; i++) {
    Rec r = Rec::at(wom.body, i);
    if (r.w[0] == 3 && r.w[3] == 15) buttons.push_back(i);
  }
  if (buttons.size() != 5) return {};
  Rec exitBtn = Rec::at(wom.body, buttons[4]);
  if (exitBtn.w[5] != 0x100) return {};
  // The labels: texts at the buttons' rows (y + 3).
  for (size_t b : buttons) {
    uint32_t y = Rec::at(wom.body, b).w[2];
    for (size_t i = 0; i < n; i++) {
      Rec r = Rec::at(wom.body, i);
      if ((r.w[0] & 0x80000000u) && r.w[2] == y + 3) labels.push_back(i);
    }
  }
  if (labels.size() != 5) return {};
  const uint32_t top = 118, step = 42;
  for (int k = 0; k < 5; k++) {
    uint32_t y = top + step * (k < 4 ? k : 5);
    Rec b = Rec::at(wom.body, buttons[k]), t = Rec::at(wom.body, labels[k]);
    b.w[2] = y, t.w[2] = y + 3;
    b.put(wom.body, buttons[k]);
    t.put(wom.body, labels[k]);
  }
  Rec btn = exitBtn, lab = Rec::at(wom.body, labels[4]);
  btn.w[2] = top + step * 4, btn.w[5] = kRecompButton;
  lab.w[0] = addString(strs, "recomp options"), lab.w[2] = btn.w[2] + 3;
  size_t labelAt = labels[4];
  insertRec(wom, labelAt, lab);       // before EXIT's label (later index first)
  insertRec(wom, buttons[4], btn);    // before EXIT's button: navigation follows record order

  // The pages, after the main page's pair (their order in the file does not matter to the game).
  std::vector<Chunk> pages = buildPages();
  chunks.insert(chunks.begin() + mi + 2, pages.begin(), pages.end());
  return serialize(chunks);
}

// --- the pause menu (InGameShell.wmp) -------------------------------------------------------
// Page 0 lists resume / instant replay / controller config / audio options / quit game: centered
// texts with slots 1..5 (style 0x22), a frame (box sprite 8, corners 9, bars 0x0F) and one
// highlight bar set (slots 0x70..0x73) that the code moves to the selected text. A sixth text
// (slot 6) goes above quit game and the frame grows by one row. Page 4 is ours: the same frame,
// a title and one centered "x" text per row (id 0x100 + n, slot 0x10 + n) showing a registered
// "LABEL: VALUE" list entry.
constexpr uint32_t kPausePage = 0x04000000;
constexpr int kPauseRowStep = 30;
uint32_t fbits(float f) {
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}
float bitsf(uint32_t u) {
  float f;
  memcpy(&f, &u, 4);
  return f;
}

struct PauseRow {
  size_t page, row;  // into pages()
};
const std::vector<PauseRow>& pauseRows() {
  // Settings that apply at once in a match; the rest stay in Options > Recomp Options.
  static const std::vector<PauseRow> r = {{0, 0}, {0, 1}, {0, 3}, {1, 0}, {2, 1}, {3, 0}, {3, 1}, {4, 0}};
  return r;
}

bool g_pauseLayout = false;  // InGameShell.wmp was extended (the pause hooks act only then)

std::vector<uint8_t> buildInGameShell(const std::vector<uint8_t>& orig) {
  std::vector<Chunk> chunks;
  if (!parse(orig, chunks)) return {};
  int mi = findPage(chunks, 0);
  if (mi < 0 || findPage(chunks, kPausePage) >= 0) return {};
  Chunk& strs = chunks[mi];
  Chunk& wom = chunks[mi + 1];
  const size_t n = recCount(wom);
  // Find the parts: items by slot, the frame by sprite and position.
  int item[6] = {-1, -1, -1, -1, -1, -1};
  int box = -1, title = -1;
  for (size_t i = 0; i < n; i++) {
    Rec r = Rec::at(wom.body, i);
    if ((r.w[0] & 0x80000000u) && (r.w[6] & 0xFFFF) == 0x22 && (r.w[6] >> 16) >= 1 && (r.w[6] >> 16) <= 5)
      item[r.w[6] >> 16] = (int)i;
    if ((r.w[0] & 0x80000000u) && r.w[6] == 0x642) title = (int)i;
    if (r.w[0] == 8 && r.w[3] == 24) box = (int)i;
  }
  for (int k = 1; k <= 5; k++)
    if (item[k] < 0) return {};
  if (box < 0 || title < 0) return {};
  const Rec box0 = Rec::at(wom.body, box);
  const int top = (int)box0.w[2], bottom = top + (int)std::lround(bitsf(box0.w[8]) * 8);  // 103, 347
  const int quitY = (int)Rec::at(wom.body, item[5]).w[2];
  if (bottom != 347 || quitY != 302) return {};

  // Copies of the frame and highlight records (before moving them) for page 4.
  std::vector<Rec> frame, bars;
  Rec forwardBtn{}, rec0 = Rec::at(wom.body, 0);
  for (size_t i = 0; i < n; i++) {
    Rec r = Rec::at(wom.body, i);
    if (r.w[0] == 8 || r.w[0] == 9 || r.w[0] == 0x0F || r.w[0] == 0x0E) frame.push_back(r);
    if ((r.w[0] == 0x0B || r.w[0] == 0x0C || r.w[0] == 0x0D) && (r.w[6] >> 16) >= 0x70 && (r.w[6] >> 16) <= 0x73)
      bars.push_back(r);
  }
  if (frame.size() != 10 || bars.size() != 4) return {};

  // Moves a frame drawn for box rows top..bottom to top..bottom2 (corners/bars at the bottom move,
  // the box and the side bars stretch: sprite 8 is 8 px per unit, the side bars 3 px).
  auto stretch = [&](Rec& r, int bottom2) {
    int d = bottom2 - bottom;
    if (r.w[0] == 8) r.w[8] = fbits(bitsf(r.w[8]) + d / 8.0f);
    if (r.w[0] == 9 && (int)r.w[2] > top + 100) r.w[2] += d;
    if (r.w[0] == 0x0F && (int)r.w[2] >= bottom) r.w[2] += d;
    if (r.w[0] == 0x0F && bitsf(r.w[8]) > 2) r.w[8] = fbits(bitsf(r.w[8]) + d / 3.0f);
  };
  // Page 0: one more row.
  for (size_t i = 0; i < n; i++) {
    Rec r = Rec::at(wom.body, i);
    if (r.w[0] == 8 || r.w[0] == 9 || r.w[0] == 0x0F) stretch(r, bottom + kPauseRowStep);
    if ((int)i == item[5] || (int)r.w[2] >= bottom - 20) {  // quit game, the forward button and its text
      if (r.w[0] != 8 && r.w[0] != 9 && r.w[0] != 0x0F) r.w[2] += kPauseRowStep;
    }
    r.put(wom.body, i);
  }
  Rec ours = Rec::at(wom.body, item[5]);
  ours.w[0] = addString(strs, "recomp options");
  ours.w[2] = (uint32_t)quitY;
  ours.w[6] = 6u << 16 | 0x22;
  insertRec(wom, (size_t)item[5], ours);

  // Page 4: title, rows, back button.
  const auto& rows = pauseRows();
  const int top4 = 60, first = top4 + 79, bottom4 = first + kPauseRowStep * (int)rows.size() + 22;
  Chunk s4, w4;
  memcpy(s4.tag, "WOMS", 5);
  memcpy(w4.tag, "WOM ", 5);
  s4.body.assign(8, 0);
  putBe32(s4.body.data(), 4);
  w4.body.assign(4, 0);
  putBe32(w4.body.data(), kPausePage);
  rec0.w[7] = kPausePage;
  appendRec(w4, rec0);
  // Wider than the pause list (the title and "LABEL: VALUE" rows): left parts move left, right parts
  // right, the horizontal bars and the box stretch (box 8 px per unit, bars 3 px).
  constexpr int kWiden = 80;
  auto widen = [&](Rec& r) {
    int x = (int)r.w[1];
    float sx = bitsf(r.w[7]);
    if (r.w[0] == 8) r.w[1] -= kWiden / 2, r.w[7] = fbits(sx + kWiden / 8.0f);
    else if (r.w[0] == 0x0F && sx > 2) r.w[1] -= kWiden / 2, r.w[7] = fbits(sx + kWiden / 3.0f);
    else if (r.w[0] == 0x0C || r.w[0] == 0x0D) r.w[1] -= kWiden / 2, r.w[7] = fbits(sx * (226.0f + kWiden) / 226.0f);
    else r.w[1] = (uint32_t)(x < 320 ? x - kWiden / 2 : x + kWiden / 2);
  };
  for (Rec r : frame) {
    stretch(r, bottom4 - top4 + top);  // same height change, then shift to top4
    r.w[2] += top4 - top;
    widen(r);
    appendRec(w4, r);
  }
  Rec t = Rec::at(wom.body, (size_t)title);
  t.w[0] = addString(s4, "recomp options");
  t.w[2] = (uint32_t)(top4 + 39);
  appendRec(w4, t);
  for (size_t k = 0; k < rows.size(); k++) {
    Rec r = ours;
    r.w[0] = addString(s4, "x");
    r.w[2] = (uint32_t)(first + kPauseRowStep * (int)k);
    r.w[5] = 0x100 + (uint32_t)k;
    r.w[6] = (0x10 + (uint32_t)k) << 16 | 0x22;
    appendRec(w4, r);
  }
  forwardBtn.w[0] = 3, forwardBtn.w[1] = 290, forwardBtn.w[2] = (uint32_t)(bottom4 - 15), forwardBtn.w[3] = 30;
  forwardBtn.w[7] = forwardBtn.w[8] = kOne;
  appendRec(w4, forwardBtn);
  Rec back = forwardBtn;
  back.w[0] = addString(s4, "back"), back.w[1] = 307, back.w[2] += 6;
  appendRec(w4, back);
  for (Rec r : bars) {
    r.w[2] = (uint32_t)(first - 27);
    widen(r);
    appendRec(w4, r);
  }
  chunks.insert(chunks.begin() + mi + 2, {s4, w4});
  g_pauseLayout = true;
  return serialize(chunks);
}

struct Register {
  Register() {
    discoverlay::add("shell", "InGameShell.wmp", [](const std::vector<uint8_t>& orig) {
      if (getenv("BLITZ_NO_RECOMP_MENU")) return std::vector<uint8_t>();
      auto out = buildInGameShell(orig);
      if (out.empty()) LOG_WARN("recomp menu: InGameShell.wmp layout not recognised; pause entry not added");
      return out;
    });
    discoverlay::add("shell", "Options.wmp", [](const std::vector<uint8_t>& orig) {
      if (getenv("BLITZ_NO_RECOMP_MENU")) return std::vector<uint8_t>();
      auto out = buildOptions(orig);
      if (out.empty()) LOG_WARN("recomp menu: Options.wmp layout not recognised; menu entry not added");
      return out;
    });
  }
} g_register;

}  // namespace

// 80102730(const char* screen, int): loads <screen>.wmp and builds the screen's pages.
HLE(ScreenLoad) {
  std::string name;
  for (uint32_t a = c.r[3]; name.size() < 32; a++) {
    uint8_t ch = guest::rd8(a);
    if (!ch) break;
    name += (char)ch;
  }
  padinput::screenLoaded(name);
}

// --- the Options screen's message handler ---------------------------------------------------
// 80126C20(screen, msg): 5009 registers the spinners' choice lists (800FF188(screen,
// page<<16 | text id, const char** list)), 5010 sets the value slots from the game's settings
// (800FBA30(screen, slot, value)), 5014 reads them back when the screen is left
// (800FB1F8(screen, slot) -> widget, value at +0x30).
namespace {

constexpr uint32_t kRegisterList = 0x800FF188, kSetSlot = 0x800FBA30, kFindSlot = 0x800FB1F8;
std::atomic<uint32_t> g_apply{0};
uint32_t g_focus = 0;  // the highlighted widget (msg 5006: page << 16 | widget id & 0xFFF)

// Guest copies of the spinners' choice lists, one NULL-terminated char* array per row.
uint32_t guestList(size_t page, size_t row) {
  static std::map<uint32_t, uint32_t> lists;
  uint32_t key = (uint32_t)(page * 4 + row);
  if (auto it = lists.find(key); it != lists.end()) return it->second;
  const auto& ch = pages()[page].rows[row].choices;
  size_t bytes = 4 * (ch.size() + 1);
  for (const char* s : ch) bytes += strlen(s) + 1;
  uint32_t base = guest::allocReserved((uint32_t)bytes);
  if (!base) return 0;
  uint32_t str = base + 4 * (uint32_t)(ch.size() + 1);
  for (size_t i = 0; i < ch.size(); i++) {
    guest::wr32(base + 4 * (uint32_t)i, str);
    for (const char* s = ch[i];; s++) {
      guest::wr8(str++, (uint8_t)*s);
      if (!*s) break;
    }
  }
  guest::wr32(base + 4 * (uint32_t)ch.size(), 0);
  lists[key] = base;
  return base;
}

uint32_t slotValue(guest::Ctx& c, uint32_t screen, uint32_t slot, bool* ok) {
  uint32_t w = sched::callGuest(c, kFindSlot, {screen, slot});
  *ok = w != 0;
  return w ? guest::rd32(w + 0x30) : 0;
}

}  // namespace

uint32_t recompmenu::takeApply() { return g_apply.exchange(0); }

HLE(OptionsMsg) {
  static const bool log = getenv("BLITZ_MENU_LOG") != nullptr;
  uint32_t screen = c.r[3], msg = c.r[4];
  if (log) LOG_INFO("options msg %u (screen %08X, r5 %08X)", msg, screen, c.r[5]);
  const auto& ps = pages();
  if (msg == 5009) {
    for (size_t pi = 0; pi < ps.size(); pi++)
      for (size_t ri = 0; ri < ps[pi].rows.size(); ri++)
        if (!ps[pi].rows[ri].toggle)
          if (uint32_t list = guestList(pi, ri))
            sched::callGuest(c, kRegisterList, {screen, 0x01050000u | (0x0240 + (uint32_t)(pi * 4 + ri)), list});
  } else if (msg == 5010) {
    for (size_t pi = 0; pi < ps.size(); pi++)
      for (size_t ri = 0; ri < ps[pi].rows.size(); ri++)
        sched::callGuest(c, kSetSlot, {screen, slotOf(pi, ri), (uint32_t)ps[pi].rows[ri].get()});
  } else if (msg == 5006) {
    g_focus = c.r[5];
  } else if (msg == 2 && (g_focus & 0xFFFF0FFF) == (0x01050000u | (kResetButton & 0xFFF))) {
    // Reset to defaults: every row's setting back to its default, shown at once.
    settings::Settings def;
    settings::Settings& cur = st();
    std::string disc = cur.disc, discFor = cur.discFor;
    uint64_t cheats = cur.cheats;
    int ww = cur.windowWidth, wh = cur.windowHeight;
    cur = def;
    cur.disc = disc, cur.discFor = discFor, cur.cheats = cheats, cur.windowWidth = ww, cur.windowHeight = wh;
    uint32_t apply = 0;
    for (size_t pi = 0; pi < ps.size(); pi++)
      for (size_t ri = 0; ri < ps[pi].rows.size(); ri++) {
        sched::callGuest(c, kSetSlot, {screen, slotOf(pi, ri), (uint32_t)ps[pi].rows[ri].get()});
        apply |= ps[pi].rows[ri].apply;
      }
    settings::save();
    g_apply.fetch_or(apply & 0xFF);
    LOG_INFO("recomp options: reset to defaults");
  } else if (msg == 3 || msg == 5014) {
    // 3: a value changed (applied live); 5014: the screen is being left.
    uint32_t apply = 0;
    bool changed = false;
    for (size_t pi = 0; pi < ps.size(); pi++)
      for (size_t ri = 0; ri < ps[pi].rows.size(); ri++) {
        const Row& r = ps[pi].rows[ri];
        bool ok;
        uint32_t v = slotValue(c, screen, slotOf(pi, ri), &ok);
        if (!ok || v >= r.choices.size() || (int)v == r.get()) continue;
        r.set((int)v);
        apply |= r.apply;
        changed = true;
      }
    if (changed) {
      settings::save();
      g_apply.fetch_or(apply & 0xFF);
      LOG_INFO("recomp options: saved (apply flags %X)", apply);
    }
  }
}

// --- the pause menu -------------------------------------------------------------------------
// Page objects (0x24 bytes: +0 page record, +0x18 handler, +0x1C input -> message table) are
// filled from the loaded shell by 800FF300(obj, page index). Messages: 1 up, 2 down, 3 left,
// 4 right, 5 A, 7 START, 8 B (sub-pages), 5009/5010 create/init; r5 & 0xFF is the pad port, and
// only the port that paused (byte 0x802838C4) may drive the menu. 800F8E2C(event) +
// 800F8E24(page object) switch pages. Widgets: 800FB298(page, slot); 80102A3C(w, 2, rgb) colour,
// 80102AFC(w, 1) -> f1 y, 80102BD4(w, 1, f1) set y; sounds 800FE3D8(6) move, 800FE424(n).
namespace {

constexpr uint32_t kPauseMainObj = 0x8027202C, kAudioObj = 0x80272170;
constexpr uint32_t kPauseSel = 0x802DC670;  // r13-0x6750: selected main item (0..4 in the game)
constexpr uint32_t kPausePort = 0x802838C4;
constexpr uint32_t kFillPage = 0x800FF300, kShowPage = 0x800F8E24, kPageEvent = 0x800F8E2C,
                   kWidget = 0x800FB298, kSetProp = 0x80102A3C, kGetPropF = 0x80102AFC, kSetPropF = 0x80102BD4,
                   kMoveSound = 0x800FE3D8, kUiSound = 0x800FE424, kSetFlag = 0x80102CF0;
constexpr uint32_t kWhite = 0x00FFFFFF, kYellow = 0x00FFFF00;
constexpr float kBarOffset = -27.0f;  // highlight bars above the selected text (the game's r2-0x42D8)
constexpr int kOursMain = 5;          // our main item's index (slot 6)

uint32_t g_pauseObj = 0;  // our page object (guest memory)
size_t g_pauseRow = 0;    // selected row on our page

// callGuest with a float in f1 (in and out).
float callGuestF(guest::Ctx& c, uint32_t fn, std::initializer_list<uint32_t> args, float f1 = 0) {
  guest::Ctx tmp = c;
  tmp.r[1] = (c.r[1] - 0x400) & ~15u;
  guest::wr32(tmp.r[1], c.r[1]);
  int i = 3;
  for (uint32_t a : args) tmp.r[i++] = a;
  tmp.f[1].d = f1;
  tmp.ps1[1] = f1;
  tmp.lr = 0;
  guest::callIndirect(tmp, fn);
  return (float)tmp.f[1].d;
}

bool fromPausingPort(guest::Ctx& c) { return (c.r[5] & 0xFF) == guest::rd8(kPausePort); }

// Highlights text slot `slot` of `page` (yellow, bars moved to it) after un-highlighting `old`.
void highlight(guest::Ctx& c, uint32_t page, uint32_t old, uint32_t slot) {
  if (old) sched::callGuest(c, kSetProp, {sched::callGuest(c, kWidget, {page, old}), 2, kWhite});
  uint32_t w = sched::callGuest(c, kWidget, {page, slot});
  sched::callGuest(c, kSetProp, {w, 2, kYellow});
  float y = callGuestF(c, kGetPropF, {w, 1});
  for (uint32_t b = 0; b < 4; b++)
    callGuestF(c, kSetPropF, {sched::callGuest(c, kWidget, {page, 0x70 + b}), 1}, y + kBarOffset);
}

// "LABEL: VALUE" lists of the pause rows, uppercase (the menu font's glyphs).
uint32_t pauseList(size_t k) {
  static std::map<size_t, uint32_t> lists;
  if (auto it = lists.find(k); it != lists.end()) return it->second;
  const PauseRow& pr = pauseRows()[k];
  const Row& r = pages()[pr.page].rows[pr.row];
  std::vector<std::string> items;
  for (const char* ch : r.choices) {
    std::string s = std::string(r.label) + ": " + ch;
    for (auto& x : s) x = (char)toupper((unsigned char)x);
    items.push_back(s);
  }
  uint32_t bytes = 4 * (uint32_t)(items.size() + 1);
  for (auto& s : items) bytes += (uint32_t)s.size() + 1;
  uint32_t base = guest::allocReserved(bytes);
  if (!base) return 0;
  uint32_t str = base + 4 * (uint32_t)(items.size() + 1);
  for (size_t i = 0; i < items.size(); i++) {
    guest::wr32(base + 4 * (uint32_t)i, str);
    for (char ch : items[i]) guest::wr8(str++, (uint8_t)ch);
    guest::wr8(str++, 0);
  }
  guest::wr32(base + 4 * (uint32_t)items.size(), 0);
  lists[k] = base;
  return base;
}

const Row& pauseRow(size_t k) { return pages()[pauseRows()[k].page].rows[pauseRows()[k].row]; }

}  // namespace

// 8011EC60: the pause menu's main page. Our item (index 5, slot 6) sits between audio options
// (3) and quit game (4); the game wraps its index at 5, so the moves into and out of ours are
// done here and the rest is left to the game.
HLE(PauseMainMsg) {
  if (!g_pauseLayout) return;
  uint32_t page = c.r[3], msg = c.r[4];
  if (page != kPauseMainObj) return;
  static const bool log = getenv("BLITZ_MENU_LOG") != nullptr;
  if (log && msg != 0 && msg != 5100 && msg != 5011 && msg != 5012 && msg != 5013)
    LOG_INFO("pause msg %u (r5 %08X, sel %u, port %u)", msg, c.r[5], guest::rd32(kPauseSel), guest::rd8(kPausePort));
  if (msg == 5009) {
    padinput::screenLoaded("Pause");  // scripted input: Pause+<n> steps
    if (!g_pauseObj) {
      g_pauseObj = guest::allocReserved(0x24);
      for (uint32_t k = 0; k < 0x24; k += 4) guest::wr32(g_pauseObj + k, guest::rd32(kAudioObj + k));
    }
    sched::callGuest(c, kFillPage, {g_pauseObj, kPausePage >> 24});
    return;
  }
  if (msg == 5010) {  // the game colours items 1..5 only (flag 0x20: own colour)
    uint32_t w = sched::callGuest(c, kWidget, {page, kOursMain + 1});
    sched::callGuest(c, kSetFlag, {w, 0x20, 1});
    sched::callGuest(c, kSetProp, {w, 2, kWhite});
    return;
  }
  if ((msg != 1 && msg != 2 && msg != 5) || !fromPausingPort(c)) return;
  uint32_t sel = guest::rd32(kPauseSel);
  int to = -1;
  if (msg == 2 && sel == 3) to = kOursMain;
  else if (msg == 2 && sel == (uint32_t)kOursMain) to = 4;
  else if (msg == 1 && sel == 4) to = kOursMain;
  else if (msg == 1 && sel == (uint32_t)kOursMain) to = 3;
  if (to >= 0) {
    guest::wr32(kPauseSel, (uint32_t)to);
    highlight(c, page, sel + 1, (uint32_t)to + 1);
    sched::callGuest(c, kMoveSound, {6});
    c.r[0] = 1, c.r[3] = 0;  // handled; the handler's result (0: stay)
  } else if (msg == 5 && sel == (uint32_t)kOursMain && g_pauseObj) {
    sched::callGuest(c, kPageEvent, {0x1389});
    sched::callGuest(c, kShowPage, {g_pauseObj});
    sched::callGuest(c, kUiSound, {8});
    c.r[0] = 1, c.r[3] = 0;
  }
}

// 8011D3F8 is the audio page's handler; our page object names it too, so it is ours when r3 is.
HLE(PauseAudioMsg) {
  if (!g_pauseObj || c.r[3] != g_pauseObj) return;
  c.r[0] = 1;  // never the audio code for our page
  uint32_t page = c.r[3], msg = c.r[4];
  c.r[3] = 0;  // the handler's result
  static const bool log = getenv("BLITZ_MENU_LOG") != nullptr;
  if (log && msg != 0 && msg != 5100 && msg != 5011 && msg != 5012 && msg != 5013)
    LOG_INFO("recomp pause page msg %u (r5 %08X)", msg, c.r[5]);
  const size_t n = pauseRows().size();
  if (msg == 5009) {
    for (size_t k = 0; k < n; k++)
      if (uint32_t list = pauseList(k)) sched::callGuest(c, kRegisterList, {page, 0x100 + (uint32_t)k, list});
    g_pauseRow = 0;
    return;
  }
  if (msg == 5010) {
    for (size_t k = 0; k < n; k++) {
      uint32_t w = sched::callGuest(c, kWidget, {page, 0x10 + (uint32_t)k});
      sched::callGuest(c, kSetProp, {w, 0, (uint32_t)pauseRow(k).get()});  // list entry shown
      sched::callGuest(c, kSetFlag, {w, 0x20, 1});
      sched::callGuest(c, kSetProp, {w, 2, kWhite});
    }
    highlight(c, page, 0, 0x10 + (uint32_t)g_pauseRow);
    return;
  }
  if (msg < 1 || msg > 8 || !fromPausingPort(c)) return;
  if (msg == 1 || msg == 2) {
    size_t to = msg == 2 ? (g_pauseRow + 1) % n : (g_pauseRow + n - 1) % n;
    highlight(c, page, 0x10 + (uint32_t)g_pauseRow, 0x10 + (uint32_t)to);
    g_pauseRow = to;
    sched::callGuest(c, kMoveSound, {6});
  } else if (msg == 3 || msg == 4 || msg == 5) {
    const Row& r = pauseRow(g_pauseRow);
    int count = (int)r.choices.size(), v = r.get();
    v = msg == 3 ? (v + count - 1) % count : (v + 1) % count;
    r.set(v);
    sched::callGuest(c, kSetProp, {sched::callGuest(c, kWidget, {page, 0x10 + (uint32_t)g_pauseRow}), 0, (uint32_t)v});
    settings::save();
    g_apply.fetch_or(r.apply & 0xFF);
    sched::callGuest(c, kUiSound, {1});
    LOG_INFO("recomp options (pause): %s -> %s", r.label, r.choices[v]);
  } else if (msg == 8) {
    sched::callGuest(c, kPageEvent, {0x1389});
    sched::callGuest(c, kShowPage, {kPauseMainObj});
    sched::callGuest(c, kUiSound, {9});
  }
}
