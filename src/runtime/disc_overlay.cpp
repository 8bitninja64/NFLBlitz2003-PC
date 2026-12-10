// .ziH index: u32 LE entry count, u32, then per entry three BE u32 {name offset (from byte 8), size,
// offset in the .zip}; names follow the table. Entries are stored uncompressed in the .zip.
#include "disc_overlay.h"

#include "disc.h"
#include "log.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>

namespace discoverlay {

namespace {

struct Entry {
  std::string archive, name;
  Builder build;
  std::vector<uint8_t> bytes;
  uint32_t virtOffset = 0;  // in the .zip
};

struct Archive {
  uint32_t zipStart = 0, zipSize = 0, idxStart = 0, idxSize = 0;
  bool found = false;
};

std::mutex g_mutex;
std::vector<Entry>& entries() {
  static std::vector<Entry> e;
  return e;
}
bool g_built = false;

std::string lower(std::string s) {
  for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
  return s;
}

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
void putBe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v;
}

Archive findArchive(const std::string& name) {
  Archive a;
  std::string zip = lower(name + ".zip"), idx = lower(name + ".zih");
  for (const DiscFile& f : g_disc.files()) {
    std::string p = lower(f.path);
    if (!p.empty() && p[0] == '/') p.erase(0, 1);
    if (p == zip) a.zipStart = f.offset, a.zipSize = f.size;
    if (p == idx) a.idxStart = f.offset, a.idxSize = f.size;
  }
  a.found = a.zipStart && a.idxStart;
  return a;
}

bool readIndex(const Archive& a, std::vector<uint8_t>& idx) {
  idx.resize(a.idxSize);
  return g_disc.read(a.idxStart, idx.data(), a.idxSize);
}

// Calls fn(entryPtr, name) for each index entry inside idx.
template <class F>
void forEachEntry(std::vector<uint8_t>& idx, F fn) {
  if (idx.size() < 8) return;
  uint32_t n = idx[0] | idx[1] << 8 | idx[2] << 16 | (uint32_t)idx[3] << 24;
  for (uint32_t i = 0; i < n && 8 + 12 * (i + 1) <= idx.size(); i++) {
    uint8_t* e = idx.data() + 8 + 12 * i;
    uint32_t no = 8 + be32(e);
    if (no >= idx.size()) continue;
    const char* s = (const char*)idx.data() + no;
    fn(e, std::string(s, strnlen(s, idx.size() - no)));
  }
}

// Builds every registered entry once (needs the disc, so it runs at the first DVD read).
void buildAll() {
  if (g_built) return;
  g_built = true;
  for (Entry& e : entries()) {
    std::vector<uint8_t> orig;
    if (!readEntry(e.archive, e.name, orig)) {
      LOG_WARN("disc overlay: %s not found in %s", e.name.c_str(), e.archive.c_str());
      continue;
    }
    e.bytes = e.build(orig);
    if (e.bytes.empty()) continue;
    Archive a = findArchive(e.archive);
    uint32_t end = (a.zipSize + 0xFFFFF) & ~0xFFFFFu;  // past the .zip, 1 MB aligned, one MB apart
    for (const Entry& o : entries())
      if (&o != &e && o.archive == e.archive && o.virtOffset) end = std::max(end, o.virtOffset + 0x100000);
    e.virtOffset = end;
    LOG_INFO("disc overlay: %s/%s %zu -> %zu bytes", e.archive.c_str(), e.name.c_str(), orig.size(), e.bytes.size());
  }
}

}  // namespace

void add(const std::string& archive, const std::string& entry, Builder build) {
  std::lock_guard lk(g_mutex);
  entries().push_back({lower(archive), lower(entry), std::move(build), {}, 0});
}

bool readEntry(const std::string& archive, const std::string& entry, std::vector<uint8_t>& out) {
  Archive a = findArchive(lower(archive));
  if (!a.found) return false;
  std::vector<uint8_t> idx;
  if (!readIndex(a, idx)) return false;
  bool ok = false;
  std::string want = lower(entry);
  forEachEntry(idx, [&](uint8_t* e, const std::string& name) {
    if (ok || lower(name) != want) return;
    uint32_t size = be32(e + 4), off = be32(e + 8);
    if ((uint64_t)off + size > a.zipSize) return;
    out.resize(size);
    ok = g_disc.read((uint64_t)a.zipStart + off, out.data(), size);
  });
  return ok;
}

bool apply(uint64_t discOffset, uint8_t* buf, uint32_t len) {
  std::lock_guard lk(g_mutex);
  if (entries().empty()) return false;
  buildAll();
  bool covered = false;
  uint64_t end = discOffset + len;
  std::vector<std::string> archives;
  for (const Entry& e : entries())
    if (!e.bytes.empty() && std::find(archives.begin(), archives.end(), e.archive) == archives.end())
      archives.push_back(e.archive);
  for (const std::string& name : archives) {
    Archive a = findArchive(name);
    // Index: point the replaced entries at their virtual ranges.
    if (discOffset < (uint64_t)a.idxStart + a.idxSize && end > a.idxStart) {
      std::vector<uint8_t> idx;
      if (readIndex(a, idx)) {
        forEachEntry(idx, [&](uint8_t* p, const std::string& entryName) {
          for (const Entry& e : entries())
            if (e.archive == name && !e.bytes.empty() && lower(entryName) == e.name) {
              putBe32(p + 4, (uint32_t)e.bytes.size());
              putBe32(p + 8, e.virtOffset);
            }
        });
        uint64_t lo = std::max<uint64_t>(discOffset, a.idxStart), hi = std::min<uint64_t>(end, a.idxStart + a.idxSize);
        memcpy(buf + (lo - discOffset), idx.data() + (lo - a.idxStart), hi - lo);
      }
    }
    // Data (the game reads in aligned blocks that may run past the entry).
    for (const Entry& e : entries()) {
      if (e.archive != name || e.bytes.empty()) continue;
      uint64_t vs = (uint64_t)a.zipStart + e.virtOffset, ve = vs + e.bytes.size();
      if (discOffset >= ve || end <= vs) continue;
      uint64_t lo = std::max<uint64_t>(discOffset, vs), hi = std::min<uint64_t>(end, ve);
      memcpy(buf + (lo - discOffset), e.bytes.data() + (lo - vs), hi - lo);
      if (discOffset >= vs) covered = true;  // starts inside the virtual range: no disc data needed
    }
  }
  return covered;
}

}  // namespace discoverlay
