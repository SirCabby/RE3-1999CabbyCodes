// The item names as the catalog reads them (src/itemtext.h), against a dump of
// the game - no Wine needed, the header is pure:
//
//   g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_itemtext.cpp -o tests/build/test_itemtext
//   tests/build/test_itemtext ghidra_proj/ResidentEvil3.fixed.exe     # "PASSED"
//   tests/build/test_itemtext ghidra_proj/RE3_MERCE.dumped.exe
//
// Every item items.h lists has to read back from the game's own name table as
// the same item (so the panel never takes one of the game's items for another
// mod's), every placeholder ("BOTU", "no item") as a placeholder, and the
// decoder has to keep its punctuation and the S.T.A.R.S. glyphs. Every
// placeholder's record in the item table has to be the one items.h gives it,
// with no slot flags, so that only a mod's changes make one an item (the
// Resident Evil 3DD Mod's Glock 18C, whose two records are checked by name), and
// a new slot of the Assault Rifle has to start as its mode switch leaves one.
// The tables are build 21774525's (both exes have them at the same addresses):
// the u16 name offsets at 0x51B7EC, the text at 0x51AF10, the item table's
// four-byte records at 0x52AC50.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "itemtext.h"
#include "items.h"

using namespace re3cc;

namespace {

std::vector<uint8_t> g_file;
struct Section {
  uint32_t va, vsize, raw, rawsize;
};
std::vector<Section> g_secs;
constexpr uint32_t kBase = 0x400000;

uint32_t rd32(size_t at) {
  uint32_t v;
  std::memcpy(&v, &g_file[at], 4);
  return v;
}
uint16_t rd16(size_t at) {
  uint16_t v;
  std::memcpy(&v, &g_file[at], 2);
  return v;
}

// The file bytes behind a VA, and how many follow it in its section.
const uint8_t* at_va(uint32_t va, size_t* avail) {
  const uint32_t rva = va - kBase;
  for (const Section& s : g_secs)
    if (rva >= s.va && rva < s.va + s.rawsize) {
      *avail = s.rawsize - (rva - s.va);
      return &g_file[s.raw + (rva - s.va)];
    }
  return nullptr;
}

int g_fail = 0;
void fail(const char* what, int id, const char* a, const char* b) {
  std::printf("FAIL %s: 0x%02X \"%s\" / \"%s\"\n", what, id, a, b);
  ++g_fail;
}

// The item table's record: kind, slot maximum, examined name, slot flags.
bool record(int id, uint8_t rec[4]) {
  size_t avail = 0;
  const uint8_t* r = at_va(0x52AC50 + 4 * id, &avail);
  if (!r || avail < 4) return false;
  std::memcpy(rec, r, 4);
  return true;
}

bool game_name(int id, char* out, size_t n) {
  size_t avail = 0;
  const uint8_t* off = at_va(0x51B7EC + 2 * id, &avail);
  if (!off || avail < 2) return false;
  uint16_t o;
  std::memcpy(&o, off, 2);
  const uint8_t* text = at_va(0x51AF10 + o, &avail);
  return text && itemtext::decode(text, avail, out, n);
}

}  // namespace

int main(int argc, char** argv) {
  const char* path = argc > 1 ? argv[1] : "ghidra_proj/ResidentEvil3.fixed.exe";
  std::ifstream f(path, std::ios::binary);
  g_file.assign(std::istreambuf_iterator<char>(f), {});
  if (g_file.size() < 0x400) {
    std::printf("cannot read %s\n", path);
    return 2;
  }
  const uint32_t pe = rd32(0x3C);
  const int nsec = rd16(pe + 6);
  const size_t sh = pe + 24 + rd16(pe + 20);
  for (int i = 0; i < nsec; ++i) {
    const size_t s = sh + 40 * i;
    g_secs.push_back({rd32(s + 12), rd32(s + 8), rd32(s + 20), rd32(s + 16)});
  }

  int listed = 0, placeholders = 0;
  for (const items::Def& d : items::kTable) {
    if (d.id == 0) continue;
    char name[48];
    if (!game_name(d.id, name, sizeof(name))) {
      fail("no name", d.id, d.name, "");
      continue;
    }
    if (items::listable(d.id)) {
      ++listed;
      if (!itemtext::same_item(d.name, name)) fail("taken for another mod's", d.id, d.name, name);
      if (itemtext::placeholder(name)) fail("a listed item reads as a placeholder", d.id, d.name, name);
    } else {
      ++placeholders;
      if (!itemtext::placeholder(name)) fail("a placeholder reads as an item", d.id, d.name, name);
    }
    uint8_t rec[4];
    if (d.id <= items::kLastId && !record(d.id, rec)) {
      fail("no record", d.id, d.name, "");
    } else if (d.id <= items::kLastId &&
               itemtext::placeholder_put_to_use(d.name, d.kind, d.maximum, rec[0], rec[1], rec[3])) {
      char got[32];
      std::snprintf(got, sizeof(got), "{%d, %d, %d, 0x%02X}", rec[0], rec[1], rec[2], rec[3]);
      fail("a placeholder as shipped taken for another mod's item", d.id, d.name, got);
    }
  }
  // 3DD's Glock 18C in its two placeholders: an item of another mod's, by its name, a single-shot slot flagged as
  // 3DD's mode switch flags it (its new game gives one 0x111).
  const items::Def* glock = items::find(0x53);
  const items::Def* glock_auto = items::find(0x54);
  if (!glock || !glock_auto || !itemtext::placeholder_put_to_use(glock->name, glock->kind, glock->maximum, 1, 19, 0x11) ||
      !itemtext::placeholder_put_to_use(glock_auto->name, glock_auto->kind, glock_auto->maximum, 1, 19, 0x15))
    fail("3DD's Glock records not taken for another mod's items", 0x53, "", "");
  const itemtext::ModItem* single = itemtext::mod_item(0x53, 1, 19, 0x11);
  const itemtext::ModItem* automatic = itemtext::mod_item(0x54, 1, 19, 0x15);
  if (!single || std::strcmp(single->name, "Glock 18C") != 0 || itemtext::new_slot_flags(0x53, 0x11, single) != 0x111)
    fail("3DD's Glock 18C", 0x53, single ? single->name : "", "");
  if (!automatic || std::strcmp(automatic->name, "Glock 18C Auto") != 0 ||
      itemtext::new_slot_flags(0x54, 0x15, automatic) != 0x15)
    fail("3DD's Glock 18C Auto", 0x54, automatic ? automatic->name : "", "");
  if (itemtext::mod_item(0x53, 4, 1, 0) || itemtext::mod_item(0x54, 1, 19, 0x11))
    fail("a record taken for 3DD's Glock that is not its", 0x53, "", "");
  // The Assault Rifle: manual 0x0E flag 0x100 on top of its record's, automatic 0x0F its record's alone.
  uint8_t manual[4], automatic_rifle[4];
  if (!record(0x0E, manual) || !record(0x0F, automatic_rifle) ||
      itemtext::new_slot_flags(0x0E, manual[3], nullptr) != (0x100 | manual[3]) ||
      itemtext::new_slot_flags(0x0F, automatic_rifle[3], nullptr) != automatic_rifle[3] || !(manual[3] & 0x10) ||
      !(automatic_rifle[3] & 0x10))
    fail("the Assault Rifle's new slot flags", 0x0E, "", "");
  char s[48];
  if (!game_name(0x2F, s, sizeof(s)) || std::strcmp(s, "S.T.A.R.S. Card") != 0) fail("glyphs", 0x2F, s, "S.T.A.R.S. Card");
  if (!game_name(0x86, s, sizeof(s)) || std::strcmp(s, "Dario's Memo") != 0) fail("apostrophe", 0x86, s, "Dario's Memo");
  if (!game_name(0x6E, s, sizeof(s)) || std::strcmp(s, "Inf. Bullets") != 0) fail("full stop", 0x6E, s, "Inf. Bullets");

  // The rule on its own: a bracketed name is ours, anything else is not.
  struct {
    const char *ours, *game;
    bool same;
  } cases[] = {{"Crank (Square Crank)", "Crank", true}, {"Crank", "crank", true}, {"Crankshaft", "Crank", false},
               {"Crank", "Crank Handle", false},        {"Fuse", "Fuse", true},   {"Fuse (x)", "Fuse (y)", false}};
  for (const auto& c : cases)
    if (itemtext::same_item(c.ours, c.game) != c.same) fail("same_item", 0, c.ours, c.game);
  // Text that is not a name is refused rather than shown.
  const uint8_t junk[] = {0x30, 0xC0, 0xF7}, empty[] = {0xF7}, unended[] = {0x30, 0x31, 0x32};
  if (itemtext::decode(junk, sizeof(junk), s, sizeof(s))) fail("junk decoded", 0, s, "");
  if (itemtext::decode(empty, sizeof(empty), s, sizeof(s))) fail("empty decoded", 0, s, "");
  if (itemtext::decode(unended, sizeof(unended), s, sizeof(s))) fail("no end decoded", 0, s, "");

  std::printf("%s: %d listed items and %d placeholders read back\n", path, listed, placeholders);
  std::puts(g_fail ? "FAILED" : "PASSED");
  return g_fail ? 1 : 0;
}
