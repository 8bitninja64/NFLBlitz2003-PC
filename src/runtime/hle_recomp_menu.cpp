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
#include "settings.h"

#include <cstring>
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

  // The page: a clone of play options' layout with one on/off row (PoC).
  Chunk ps, pw;
  memcpy(ps.tag, "WOMS", 4);
  memcpy(pw.tag, "WOM ", 4);
  ps.body.resize(8);
  putBe32(ps.body.data(), kRecompPage);
  pw.body.resize(4);
  putBe32(pw.body.data(), kRecompPage);
  appendRec(pw, Rec{{0, 0, 0, 0, 640, 448, 0, kRecompPage, 0}});
  appendRec(pw, Rec{{0x23, 485, 115, 14, 0, 0x4320, 0x1B0000, kOne, kOne}});  // toggle, slot 0x1B
  appendRec(pw, Rec{{addString(ps, "widescreen"), 485, 98, 31, 0, 0, 0x202, kOne, kOne}});
  appendRec(pw, Rec{{addString(ps, "on"), 438, 120, 31, 0, 0, 2, kOne, kOne}});
  appendRec(pw, Rec{{addString(ps, "off"), 532, 120, 31, 0, 0, 2, kOne, kOne}});
  chunks.insert(chunks.begin() + mi + 2, {ps, pw});
  return serialize(chunks);
}

struct Register {
  Register() {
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
