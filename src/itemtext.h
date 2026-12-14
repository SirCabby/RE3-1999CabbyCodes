#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// The game's item names as text (pure: no game memory, so tests/test_itemtext.cpp
// runs it against the dump). The game stores text shifted: ASCII less 0x24, 0 a
// space, a few punctuation marks of its own, 0xEA a glyph of a second set (the
// S.T.A.R.S. letters, dots included), 0xF7 the end of a name.
namespace re3cc::itemtext {

constexpr size_t kMaxRaw = 64;  // a name longer than this is not a name

// Decodes the name starting at raw[0]; `avail` is how many bytes can be read.
// False for anything that is not a name: no end in time, a byte no name holds,
// or nothing before the end.
inline bool decode(const uint8_t* raw, size_t avail, char* out, size_t n) {
  if (!out || n < 2) return false;
  out[0] = '\0';
  static const char* const kGlyphs[] = {"S.", "T.", "A.", "R.", "&"};
  size_t o = 0;
  for (size_t i = 0; i < avail && i < kMaxRaw; ++i) {
    const uint8_t b = raw[i];
    if (b == 0xF7) {
      out[o] = '\0';
      return o > 0;
    }
    char one[2] = {};
    const char* piece = one;
    if (b == 0xEA) {
      if (++i >= avail || raw[i] < 0x24 || raw[i] > 0x28) return false;
      piece = kGlyphs[raw[i] - 0x24];
    } else {
      switch (b) {
        case 0x00: one[0] = ' '; break;
        case 0x01: one[0] = '.'; break;
        case 0x18: one[0] = ','; break;
        case 0x1A: one[0] = '!'; break;
        case 0x3A: one[0] = '\''; break;
        case 0x3B: one[0] = '-'; break;
        case 0x09:
        case 0x0A: one[0] = '"'; break;
        default:
          if (b + 0x24 > 0x7E) return false;
          one[0] = static_cast<char>(b + 0x24);
      }
    }
    for (; *piece; ++piece) {
      if (o + 1 >= n) return false;
      out[o++] = *piece;
    }
  }
  return false;
}

// A name the game gives its placeholder and end records, which nobody picks.
inline bool placeholder(const char* s) {
  return !s[0] || std::strcmp(s, "BOTU") == 0 || std::strcmp(s, "no item") == 0;
}

// A placeholder id (items.h's "BOTU") whose record in the game's item table is
// not the one the game shipped - another kind, another slot maximum, or slot
// flags - has been put to use by another mod. Such a mod may name it in code of
// its own and leave the name table's "BOTU" as it is, as the Resident Evil 3DD
// Mod does for its Glock 18C. Every placeholder ships as items.h has it, with
// no flags (tests/test_itemtext.cpp checks that against both exes).
inline bool placeholder_put_to_use(const char* ours, int ours_kind, int ours_max, int kind, int maximum, int flags) {
  return std::strcmp(ours, "BOTU") == 0 && (kind != ours_kind || maximum != ours_max || flags != 0);
}

// Items of other mods that the panel knows by their records, for a name where
// the game's tables have none: the Resident Evil 3DD Mod's Glock 18C (Nexus
// Mods 136, 1.50, its glock18c.h), in the placeholders 0x53 (single shots) and
// 0x54 (automatic), {weapon, 19 rounds, slot flags 0x11 or 0x15}. `single`: the
// mode a slot holds with flag 0x100, which 3DD's mode switch sets, as the
// game's does for the Assault Rifle's manual mode.
struct ModItem {
  int id, kind, maximum, flags;
  const char* name;
  bool single;
};
inline constexpr ModItem kModItems[] = {
    {0x53, 1, 19, 0x11, "Glock 18C", true},
    {0x54, 1, 19, 0x15, "Glock 18C Auto", false},
};
inline const ModItem* mod_item(int id, int kind, int maximum, int flags) {
  for (const ModItem& m : kModItems)
    if (m.id == id && m.kind == kind && m.maximum == maximum && m.flags == flags) return &m;
  return nullptr;
}

// The game's two-mode weapon: the Assault Rifle, 0x0E manual and 0x0F auto. Its
// mode switch (0x4DBEF0) gives a slot of the manual one flag 0x100 and clears it
// for the automatic.
inline constexpr int kManualRifleId = 0x0E;
inline constexpr int kSingleModeFlag = 0x100;

// The flags word a new slot of an item starts with: the item table's column +3,
// as the game's combine and a new game's starting items write it (0x4DB89C,
// 0x45D750), and the single-mode flag for the one mode of a two-mode weapon its
// switch would give it to.
inline int new_slot_flags(int id, int table_flags, const ModItem* mod) {
  int f = table_flags;
  if (id == kManualRifleId || (mod && mod->single)) f |= kSingleModeFlag;
  return f;
}

// items.h's name is the game's, with a bracketed name added where the game
// gives two items one name: "Crank (Square Crank)" is still the game's "Crank".
inline bool same_item(const char* ours, const char* game) {
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
  const size_t n = std::strlen(game);
  for (size_t i = 0; i < n; ++i)
    if (!ours[i] || lower(ours[i]) != lower(game[i])) return false;
  return ours[n] == '\0' || std::strncmp(ours + n, " (", 2) == 0;
}

}  // namespace re3cc::itemtext
