// Pictures for the game's launcher, made from the player's disc (see launcher_art.h).
//
// shell.zip (index shell.ziH, see disc_overlay.cpp) holds each front-end screen as <Screen>.gtd, a
// RenderWare texture dictionary of tiles, and <Screen>.wmp, its layout (hle_recomp_menu.cpp).
//   .gtd: RenderWare chunks (LE u32 type, size, version): 0x16 dictionary > 0x15 texture > 0x01 struct.
//     Struct: +8 name[32], +40 mask[32], +80 BE u16 width, height, +84 depth, then from +88:
//     depth 8: 256 RGB5A3 palette entries (BE u16), BE u32 size, C8 indices in 8x4 blocks;
//     depth 32: BE u32 size, RGBA8 in 4x4 blocks (32 bytes AR, then 32 bytes GB);
//     depth 16: BE u32 size, CMPR (8x8 blocks of four BE DXT1 4x4 blocks).
//   .wmp WIPS: 8 bytes, then the tile names (NUL-terminated); WIP: 8 bytes, then 40-byte LE records
//     {name offset, float w, h, -x, -y, u0, u1, v0, v1, i32 next piece or -1}: a sprite is a chain
//     of pieces, named by the index of its first record; WOM page 0 places sprites on the 640x448 screen.
#include "launcher_art.h"

#include "disc.h"
#include "log.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace launcher_art {
namespace {

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
float lef(const uint8_t* p) {
  uint32_t v = le32(p);
  float f;
  memcpy(&f, &v, 4);
  return f;
}

std::string lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

// --- shell.zip ---------------------------------------------------------------------------------

bool readShellFiles(const std::vector<std::string>& names, std::map<std::string, std::vector<uint8_t>>& out) {
  const DiscFile *zip = nullptr, *idx = nullptr;
  for (const DiscFile& f : g_disc.files()) {
    std::string p = lower(f.path);
    if (!p.empty() && p[0] == '/') p.erase(0, 1);
    if (p == "shell.zip") zip = &f;
    if (p == "shell.zih") idx = &f;
  }
  if (!zip || !idx || idx->size < 8 || idx->size > (16u << 20)) return false;
  std::vector<uint8_t> index(idx->size);
  if (!g_disc.read(idx->offset, index.data(), idx->size)) return false;
  uint32_t count = le32(index.data());
  if (count > (index.size() - 8) / 12) return false;
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t* e = index.data() + 8 + 12 * i;
    uint32_t nameOff = be32(e), size = be32(e + 4), off = be32(e + 8);
    if (8ull + nameOff >= index.size()) continue;
    const char* n = reinterpret_cast<const char*>(index.data() + 8 + nameOff);
    std::string name(n, strnlen(n, index.size() - 8 - nameOff));
    for (const std::string& want : names) {
      if (lower(name) != lower(want)) continue;
      if ((uint64_t)off + size > zip->size || size > (32u << 20)) return false;
      std::vector<uint8_t>& d = out[want];
      d.resize(size);
      if (!g_disc.read(zip->offset + off, d.data(), size)) return false;
    }
  }
  return out.size() == names.size();
}

// --- textures ----------------------------------------------------------------------------------

struct Image {
  int w = 0, h = 0;
  std::vector<uint8_t> px;  // RGBA8, straight alpha
  uint8_t* at(int x, int y) { return &px[((size_t)y * w + x) * 4]; }
  const uint8_t* at(int x, int y) const { return &px[((size_t)y * w + x) * 4]; }
  void make(int width, int height, uint8_t fill_a) {
    w = width, h = height;
    px.assign((size_t)w * h * 4, 0);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = fill_a;
  }
};

void rgb5a3(uint16_t v, uint8_t* o) {
  if (v & 0x8000) {
    o[0] = (uint8_t)((v >> 10 & 31) * 255 / 31), o[1] = (uint8_t)((v >> 5 & 31) * 255 / 31), o[2] = (uint8_t)((v & 31) * 255 / 31), o[3] = 255;
  } else {
    o[0] = (uint8_t)((v >> 8 & 15) * 17), o[1] = (uint8_t)((v >> 4 & 15) * 17), o[2] = (uint8_t)((v & 15) * 17), o[3] = (uint8_t)((v >> 12 & 7) * 255 / 7);
  }
}
void rgb565(uint16_t v, int* o) { o[0] = (v >> 11 & 31) * 255 / 31, o[1] = (v >> 5 & 63) * 255 / 63, o[2] = (v & 31) * 255 / 31; }

bool decodeTexture(const uint8_t* b, size_t n, std::string& name, Image& img) {
  if (n < 92) return false;
  name.assign(reinterpret_cast<const char*>(b + 8), strnlen(reinterpret_cast<const char*>(b + 8), 32));
  int w = be16(b + 80), h = be16(b + 82), depth = b[84];
  if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || w % 8 || h % 8) return false;
  img.make(w, h, 0);
  if (depth == 8) {
    if (n < 88 + 512 + 4 + (size_t)w * h) return false;
    uint8_t pal[256][4];
    for (int i = 0; i < 256; i++) rgb5a3(be16(b + 88 + 2 * i), pal[i]);
    const uint8_t* s = b + 88 + 512 + 4;
    for (int by = 0; by < h; by += 4)
      for (int bx = 0; bx < w; bx += 8)
        for (int y = 0; y < 4; y++)
          for (int x = 0; x < 8; x++) memcpy(img.at(bx + x, by + y), pal[*s++], 4);
  } else if (depth == 32) {
    if (n < 92 + (size_t)w * h * 4) return false;
    const uint8_t* s = b + 92;
    for (int by = 0; by < h; by += 4)
      for (int bx = 0; bx < w; bx += 4, s += 64)
        for (int i = 0; i < 16; i++) {
          uint8_t* o = img.at(bx + i % 4, by + i / 4);
          o[3] = s[2 * i], o[0] = s[2 * i + 1], o[1] = s[32 + 2 * i], o[2] = s[33 + 2 * i];
        }
  } else if (depth == 16) {
    if (n < 92 + (size_t)w * h / 2) return false;
    const uint8_t* s = b + 92;
    for (int by = 0; by < h; by += 8)
      for (int bx = 0; bx < w; bx += 8)
        for (int sy = 0; sy < 8; sy += 4)
          for (int sx = 0; sx < 8; sx += 4, s += 8) {
            uint16_t c0 = be16(s), c1 = be16(s + 2);
            uint32_t bits = be32(s + 4);
            int p[4][4];
            rgb565(c0, p[0]), rgb565(c1, p[1]);
            p[0][3] = p[1][3] = 255;
            for (int k = 0; k < 3; k++) {
              if (c0 > c1) {
                p[2][k] = (2 * p[0][k] + p[1][k]) / 3, p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
              } else {
                p[2][k] = (p[0][k] + p[1][k]) / 2, p[3][k] = 0;
              }
            }
            p[2][3] = 255, p[3][3] = c0 > c1 ? 255 : 0;
            for (int i = 0; i < 16; i++) {
              const int* c = p[bits >> (30 - 2 * i) & 3];
              uint8_t* o = img.at(bx + sx + i % 4, by + sy + i / 4);
              for (int k = 0; k < 4; k++) o[k] = (uint8_t)c[k];
            }
          }
  } else {
    return false;
  }
  return true;
}

bool readDictionary(const std::vector<uint8_t>& d, std::map<std::string, Image>& out) {
  auto each = [&](size_t off, size_t end, auto&& fn) {
    while (off + 12 <= end) {
      uint32_t type = le32(&d[off]), size = le32(&d[off + 4]);
      if (off + 12 + size > end) return;
      fn(type, off + 12, (size_t)size);
      off += 12 + size;
    }
  };
  each(0, d.size(), [&](uint32_t t, size_t o, size_t s) {
    if (t != 0x16) return;
    each(o, o + s, [&](uint32_t t2, size_t o2, size_t s2) {
      if (t2 != 0x15) return;
      bool first = true;
      each(o2, o2 + s2, [&](uint32_t t3, size_t o3, size_t s3) {
        if (t3 != 1 || !first) return;
        first = false;
        std::string name;
        Image img;
        if (decodeTexture(&d[o3], s3, name, img)) out[name] = std::move(img);
      });
    });
  });
  return !out.empty();
}

// --- layout ------------------------------------------------------------------------------------

struct Piece {
  std::string tile;
  float w, h, x, y, u0, u1, v0, v1;
  int next;
};
struct Placement {
  int layer, order;
  uint32_t sprite;
  int x, y;
  float sx, sy;
};

bool readLayout(const std::vector<uint8_t>& f, std::vector<Piece>& pieces, std::vector<Placement>& page0) {
  if (f.size() < 8 || memcmp(f.data(), "WIFF", 4) != 0) return false;
  std::vector<uint8_t> names;
  for (size_t o = 8; o + 8 <= f.size();) {
    std::string tag(reinterpret_cast<const char*>(&f[o]), 4);
    uint32_t sz = be32(&f[o + 4]);
    if (o + 8 + sz > f.size()) return false;
    const uint8_t* b = &f[o + 8];
    if (tag == "WIPS" && sz > 8) {
      names.assign(b + 8, b + sz);
      names.push_back(0);
    } else if (tag == "WIP " && pieces.empty()) {
      for (size_t r = 8; r + 40 <= sz; r += 40) {
        uint32_t no = le32(b + r);
        Piece p;
        if (no < names.size()) p.tile = reinterpret_cast<const char*>(&names[no]);
        p.w = lef(b + r + 4), p.h = lef(b + r + 8), p.x = -lef(b + r + 12), p.y = -lef(b + r + 16);
        p.u0 = lef(b + r + 20), p.u1 = lef(b + r + 24), p.v0 = lef(b + r + 28), p.v1 = lef(b + r + 32);
        p.next = (int32_t)le32(b + r + 36);
        pieces.push_back(p);
      }
    } else if (tag == "WOM " && sz >= 4 && be32(b) == 0 && page0.empty()) {
      for (size_t i = 1; 4 + (i + 1) * 36 <= sz; i++) {
        const uint8_t* r = b + 4 + i * 36;
        uint32_t spr = le32(r);
        if (spr & 0x80000000u) continue;  // text
        page0.push_back({(int32_t)le32(r + 12), (int)i, spr, (int32_t)le32(r + 4), (int32_t)le32(r + 8), lef(r + 28), lef(r + 32)});
      }
    }
    o += 8 + sz;
    o += o & 1;
  }
  return !pieces.empty() && !page0.empty();
}

bool spriteUses(const std::vector<Piece>& pieces, uint32_t head, const char* tile) {
  for (int i = (int)head, guard = 0; i >= 0 && i < (int)pieces.size() && guard < 256; i = pieces[i].next, guard++)
    if (pieces[i].tile == tile) return true;
  return false;
}

// Bilinear sample of the texel rectangle [x0,x1)x[y0,y1) (clamped to it), straight alpha.
void sample(const Image& t, float fx, float fy, int x0, int y0, int x1, int y1, float* o) {
  fx = std::clamp(fx, (float)x0, (float)x1 - 1), fy = std::clamp(fy, (float)y0, (float)y1 - 1);
  int ix = (int)fx, iy = (int)fy;
  int jx = std::min(ix + 1, x1 - 1), jy = std::min(iy + 1, y1 - 1);
  float ax = fx - ix, ay = fy - iy;
  float acc[4] = {}, wsum = 0;
  const int xs[2] = {ix, jx}, ys[2] = {iy, jy};
  const float wx[2] = {1 - ax, ax}, wy[2] = {1 - ay, ay};
  for (int a = 0; a < 2; a++)
    for (int c = 0; c < 2; c++) {
      const uint8_t* p = t.at(xs[c], ys[a]);
      float wgt = wx[c] * wy[a], al = p[3] / 255.f * wgt;
      for (int k = 0; k < 3; k++) acc[k] += p[k] * al;
      acc[3] += al, wsum += wgt;
    }
  o[3] = acc[3] / wsum;
  for (int k = 0; k < 3; k++) o[k] = acc[3] > 0 ? acc[k] / acc[3] : 0;
}

void blend(uint8_t* d, const float* s) {
  float a = s[3], da = d[3] / 255.f, oa = a + da * (1 - a);
  if (oa <= 0) return;
  for (int k = 0; k < 3; k++) d[k] = (uint8_t)std::lround((s[k] * a + d[k] * da * (1 - a)) / oa);
  d[3] = (uint8_t)std::lround(oa * 255);
}

// Draws sprite `head` with its origin at (ox, oy) on the canvas, scaled by (sx, sy).
void drawSprite(Image& canvas, const std::vector<Piece>& pieces, const std::map<std::string, Image>& tiles, uint32_t head,
                float ox, float oy, float sx, float sy) {
  for (int i = (int)head, guard = 0; i >= 0 && i < (int)pieces.size() && guard < 256; i = pieces[i].next, guard++) {
    const Piece& p = pieces[i];
    auto t = tiles.find(p.tile);
    if (t == tiles.end() || p.w <= 0 || p.h <= 0) continue;
    const Image& tex = t->second;
    int tx0 = std::clamp((int)std::lround(p.u0 * tex.w), 0, tex.w), tx1 = std::clamp((int)std::lround(p.u1 * tex.w), 0, tex.w);
    int ty0 = std::clamp((int)std::lround(p.v0 * tex.h), 0, tex.h), ty1 = std::clamp((int)std::lround(p.v1 * tex.h), 0, tex.h);
    if (tx1 <= tx0 || ty1 <= ty0) continue;
    float dx = ox + (float)(int)p.x * sx, dy = oy + (float)(int)p.y * sy, dw = p.w * sx, dh = p.h * sy;
    int px0 = std::max(0, (int)std::floor(dx)), py0 = std::max(0, (int)std::floor(dy));
    int px1 = std::min(canvas.w, (int)std::floor(dx + dw)), py1 = std::min(canvas.h, (int)std::floor(dy + dh));
    for (int y = py0; y < py1; y++)
      for (int x = px0; x < px1; x++) {
        float c[4];
        sample(tex, tx0 + (x + 0.5f - dx) * (tx1 - tx0) / dw - 0.5f, ty0 + (y + 0.5f - dy) * (ty1 - ty0) / dh - 0.5f, tx0, ty0, tx1, ty1, c);
        if (c[3] > 0) blend(canvas.at(x, y), c);
      }
  }
}

// Bounding box of a sprite's pieces relative to its origin.
void spriteBounds(const std::vector<Piece>& pieces, uint32_t head, float& x0, float& y0, float& x1, float& y1) {
  x0 = y0 = 1e9f, x1 = y1 = -1e9f;
  for (int i = (int)head, guard = 0; i >= 0 && i < (int)pieces.size() && guard < 256; i = pieces[i].next, guard++) {
    const Piece& p = pieces[i];
    x0 = std::min(x0, (float)(int)p.x), y0 = std::min(y0, (float)(int)p.y);
    x1 = std::max(x1, (float)(int)p.x + p.w), y1 = std::max(y1, (float)(int)p.y + p.h);
  }
}

// --- PNG ---------------------------------------------------------------------------------------

bool writePng(const std::filesystem::path& path, const Image& img) {
  std::vector<uint8_t> raw;
  raw.reserve((size_t)img.h * (img.w * 4 + 1));
  for (int y = 0; y < img.h; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), img.px.begin() + (size_t)y * img.w * 4, img.px.begin() + (size_t)(y + 1) * img.w * 4);
  }
  uLongf zlen = compressBound((uLong)raw.size());
  std::vector<uint8_t> z(zlen);
  if (compress2(z.data(), &zlen, raw.data(), (uLong)raw.size(), 9) != Z_OK) return false;
  z.resize(zlen);
  std::vector<uint8_t> f = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  auto chunk = [&](const char* tag, const std::vector<uint8_t>& body) {
    uint32_t n = (uint32_t)body.size();
    uint8_t hdr[8] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n, (uint8_t)tag[0], (uint8_t)tag[1], (uint8_t)tag[2], (uint8_t)tag[3]};
    f.insert(f.end(), hdr, hdr + 8);
    f.insert(f.end(), body.begin(), body.end());
    uLong crc = crc32(0, hdr + 4, 4);
    if (!body.empty()) crc = crc32(crc, body.data(), (uInt)body.size());
    uint8_t c[4] = {(uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc};
    f.insert(f.end(), c, c + 4);
  };
  std::vector<uint8_t> ihdr = {(uint8_t)(img.w >> 24), (uint8_t)(img.w >> 16), (uint8_t)(img.w >> 8), (uint8_t)img.w,
                               (uint8_t)(img.h >> 24), (uint8_t)(img.h >> 16), (uint8_t)(img.h >> 8), (uint8_t)img.h,
                               8, 6, 0, 0, 0};
  chunk("IHDR", ihdr);
  chunk("IDAT", z);
  chunk("IEND", {});
  std::filesystem::path tmp = path;
  tmp += ".tmp";
  FILE* out =
#ifdef _WIN32
      _wfopen(tmp.c_str(), L"wb");
#else
      fopen(tmp.c_str(), "wb");
#endif
  if (!out) return false;
  bool ok = fwrite(f.data(), 1, f.size(), out) == f.size();
  ok = fclose(out) == 0 && ok;
  std::error_code ec;
  if (ok) std::filesystem::rename(tmp, path, ec);
  if (!ok || ec) {
    std::filesystem::remove(tmp, ec);
    return false;
  }
  return true;
}

}  // namespace

bool present(const std::string& dir) {
  namespace fs = std::filesystem;
  std::error_code ec;
  return fs::exists(fs::u8path(dir) / "background.png", ec) && fs::exists(fs::u8path(dir) / "logo.png", ec);
}

bool write(const std::string& dir) {
  std::map<std::string, std::vector<uint8_t>> files;
  if (!readShellFiles({"AttractMode.gtd", "AttractMode.wmp"}, files)) {
    LOG_WARN("launcher art: the title screen's files are not on the disc");
    return false;
  }
  std::map<std::string, Image> tiles;
  std::vector<Piece> pieces;
  std::vector<Placement> page;
  if (!readDictionary(files["AttractMode.gtd"], tiles) || !readLayout(files["AttractMode.wmp"], pieces, page)) {
    LOG_WARN("launcher art: cannot read the title screen");
    return false;
  }
  // The logo and the publisher's badge are the sprites built from these tiles.
  const uint32_t kNone = 0xFFFFFFFFu;
  uint32_t logoSprite = kNone, badgeSprite = kNone;
  for (const Placement& p : page) {
    if (p.sprite >= pieces.size()) return false;
    if (spriteUses(pieces, p.sprite, "AttractMode_1808")) logoSprite = p.sprite;
    if (spriteUses(pieces, p.sprite, "AttractMode_7008")) badgeSprite = p.sprite;
  }
  if (logoSprite == kNone || badgeSprite == kNone) {
    LOG_WARN("launcher art: the title screen is not laid out as expected");
    return false;
  }
  std::sort(page.begin(), page.end(), [](const Placement& a, const Placement& b) { return a.layer != b.layer ? a.layer < b.layer : a.order < b.order; });

  // Background: the 640x448 title screen without logo and badge on the right of a 16:9 picture
  // (the launcher darkens its left side under the menu); the strip on the left mirrors the screen's
  // backdrop (the layers behind the chrome ring, layer < -2).
  Image screen, backdrop;
  screen.make(640, 448, 255);
  backdrop.make(640, 448, 255);
  for (const Placement& p : page) {
    if (p.sprite == logoSprite || p.sprite == badgeSprite) continue;
    drawSprite(screen, pieces, tiles, p.sprite, (float)p.x, (float)p.y, p.sx, p.sy);
    if (p.layer < -2) drawSprite(backdrop, pieces, tiles, p.sprite, (float)p.x, (float)p.y, p.sx, p.sy);
  }
  Image bg;
  const int left = 796 - 640;
  bg.make(796, 448, 255);
  for (int y = 0; y < 448; y++) {
    for (int x = 0; x < left; x++) memcpy(bg.at(x, y), backdrop.at(left - 1 - x, y), 4);
    memcpy(bg.at(left, y), screen.at(0, y), 640 * 4);
  }

  // Logo: its sprite alone, cut to its pieces' bounds.
  float x0, y0, x1, y1;
  spriteBounds(pieces, logoSprite, x0, y0, x1, y1);
  Image lg;
  lg.make((int)(x1 - x0), (int)(y1 - y0), 0);
  if (lg.w <= 0 || lg.h <= 0 || lg.w > 2048 || lg.h > 2048) return false;
  drawSprite(lg, pieces, tiles, logoSprite, -x0, -y0, 1, 1);

  namespace fs = std::filesystem;
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  if (!writePng(fs::u8path(dir) / "background.png", bg) || !writePng(fs::u8path(dir) / "logo.png", lg)) {
    LOG_WARN("launcher art: cannot write the pictures to %s", dir.c_str());
    return false;
  }
  LOG_INFO("launcher art: wrote background.png and logo.png to %s", dir.c_str());
  return true;
}

}  // namespace launcher_art
