// Kerosene - Weapons.
//
// What GTA VI 1.0.2.1 offers, and what is used here (each checked in game unless marked EXP):
//  * Names: the game's own English weapon text table (data.rpf, 8756a159d58e61f7) is keyed by the weapon
//    hash itself, so every weapon has its real name ("Klose K17", "Kozlov KZ-59", ...). The table also holds
//    manufacturers, calibers and descriptions; IS_WEAPON_VALID keeps only real weapons (checked in game:
//    true for 0x5875B5DC Klose K17, false for 0x06A216BD "Fairview Firearms").
//  * Categories: GET_WEAPONTYPE_GROUP returns joaat("GROUP_<name>") (checked: Klose K17 -> GROUP_PISTOL).
//  * Giving: weapons are inventory items; VI_GIVE_ITEM_TO_PED_ASYNC adds them (vspawn::giveItemRaw). The game's
//    weapon collections (_GIVE_WEAPON_COLLECTION_TO_PED, cheat loadouts) don't touch a story character's inventory.
//    The give's last cell picks how it lands (the native's body, RVA 0x192DE36, research\weapons\NOTES.md):
//    0 = equip if there's room, 1 = the game's pickup behaviour (swap: the weapon already in that place is dropped),
//    2 = skip the room check and don't equip. Its high half says what to do with no room (0 refuse, 1 drop the
//    weapon in that place as a pickup, 2 remove it).
//  * What you carry: 2 long guns, 2 handguns, 1 melee and a throwable, on fixed places on the body; the wheel shows
//    only those. Raising the game's carry-limit numbers (carry.cpp, lab only) adds no places (tested 2026-12-05). A give
//    that equips into a full place plays "take the new one, throw the old one", and many in a row queue those up (the
//    melee loop of 0.8.x's Give All). So there is no Give All: Loadouts (below) choose what goes in those places and
//    swap by removing first, so nothing is thrown or dropped.
//  * Ammo: GET_PED_AMMO_TYPE_FROM_WEAPON / GET_MAX_AMMO / SET_PED_AMMO_BY_TYPE; no reload with
//    SET_PED_INFINITE_AMMO_CLIP.
//  * Impact effects: IS_PED_SHOOTING, then a synchronous line probe from the camera along its aim
//    (START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE + GET_SHAPE_TEST_RESULT, checked in game: status 2,
//    hit flag, end point, entity) and ADD_EXPLOSION / START_SCRIPT_FIRE / teleport / delete / push at the hit.
//
// Translations (0.10.0): weapon and category names in the selected language, by xuanwoa (github.com/xuanwoa, pull
// request #15).
#include "kerosene.h"

#include "weapons_default.inc"

namespace weapons {
namespace {
struct Weapon {
    uint32_t hash;
    std::string name;
    uint32_t group;
};
std::vector<Weapon> g_all;
bool g_validated = false;
int g_catMenu = -1, g_cat = 0;

struct Group { uint32_t hash; const char* name; };
const Group kGroups[] = {
    {0, "Pistols"}, {0, "Revolvers"}, {0, "SMGs"}, {0, "Assault Rifles"}, {0, "Rifles"}, {0, "Machine Guns"},
    {0, "Shotguns"}, {0, "Sniper Rifles"}, {0, "Heavy & Launchers"}, {0, "Throwables"}, {0, "Melee"}, {0, "Tools & Other"},
};
const char* const kGroupNames[][2] = {
    {"GROUP_PISTOL", "Pistols"}, {"GROUP_REVOLVER", "Revolvers"}, {"GROUP_SMG", "SMGs"}, {"GROUP_RIFLE", "Assault Rifles"},
    {"GROUP_REPEATER", "Rifles"}, {"GROUP_MG", "Machine Guns"}, {"GROUP_SHOTGUN", "Shotguns"}, {"GROUP_SNIPER", "Sniper Rifles"},
    {"GROUP_HEAVY", "Heavy & Launchers"}, {"GROUP_THROWN", "Throwables"}, {"GROUP_MELEE", "Melee"},
};
std::vector<std::string> g_catNames;  // in display order, only the ones with weapons

// Options
bool g_infAmmo = false, g_noReload = false, g_oneHit = false;
int g_impact = 0;  // 0 none, 1 explosive, 2 incendiary, 3 teleport, 4 delete, 5 push
const std::vector<std::string> kImpactNames = {"Off", "Explosive", "Incendiary", "Teleport Gun", "Delete Gun", "Force Gun"};
int g_explosionType = 0;
float g_explosionSize = 1.0f;
bool g_explosionSound = true;
double g_nextImpact = 0, g_nextAmmo = 0;

constexpr uint32_t kUnarmed = 0x5595784Fu;
constexpr uint64_t kGiveCount1 = 1ull | (0xFFFFFFFFull << 32);  // one of it
constexpr uint64_t kGiveReason = 0xE4DF46D5ull << 32;            // joaat("default")
// The give's last cell (see the notes at the top). Swap is the game's own pickup: selector 2, and with no room the
// weapon already in that place is dropped as a pickup (high half 1). SwapRemove: the same, but the weapon it replaces
// is removed instead of dropped (high half 2, RVA 0x5D193E1 -> 0x2EC0C50).
enum class Fit : uint64_t { Keep = 0, Swap = 1ull | (1ull << 32), SwapRemove = 1ull | (2ull << 32), Store = 2 };


std::string groupName(uint32_t g) {
    for (const auto& n : kGroupNames)
        if (util::joaat(n[0]) == g) return n[1];
    return "Tools & Other";
}

void validate() {
    if (g_validated) return;
    g_validated = true;
    g_all.clear();
    std::vector<uint32_t> seen;
    for (const auto& w : kWeaponTable) {
        if (std::find(seen.begin(), seen.end(), w.hash) != seen.end()) continue;
        seen.push_back(w.hash);
        if (w.hash == kUnarmed) continue;
        if (!WEAPON::IS_WEAPON_VALID(w.hash)) continue;
        g_all.push_back({w.hash, w.name, WEAPON::GET_WEAPONTYPE_GROUP(w.hash)});
    }
    // Same display name twice (Golf Club x5, Wrench x3...): number them so each stays reachable.
    std::vector<std::string> base;
    for (const Weapon& w : g_all) base.push_back(w.name);
    for (size_t i = 0; i < g_all.size(); ++i) {
        int n = 0;
        for (size_t j = 0; j < i; ++j) n += base[j] == base[i];
        if (n) g_all[i].name += util::fmt(" #%d", n + 1);
    }
    std::sort(g_all.begin(), g_all.end(), [](const Weapon& a, const Weapon& b) { return a.name < b.name; });
    g_catNames.clear();
    for (const Group& gr : kGroups)
        for (const Weapon& w : g_all)
            if (groupName(w.group) == gr.name) { g_catNames.push_back(gr.name); break; }
    util::log("weapons: %zu of %zu table entries are weapons in this build", g_all.size(), seen.size());
}

const Weapon* find(uint32_t h) {
    for (const Weapon& w : g_all)
        if (w.hash == h) return &w;
    return nullptr;
}

void fillAmmo(const Ped& p, uint32_t w) {
    uint32_t ammo = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(p, w);
    if (!ammo) return;
    int mx = 0;
    vh::invoke<uint64_t>(0x85DF36CC23E9EDD3ull, p, &mx, w);  // GET_MAX_AMMO(ped, int*, weapon)
    if (mx <= 0) mx = 9999;
    WEAPON::SET_PED_AMMO_BY_TYPE(p, ammo, mx, 0);
}

uint32_t currentWeapon(const Ped& p) {
    alignas(16) uint64_t out[2] = {};
    vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, p, out, 0, FALSE);  // GET_CURRENT_PED_WEAPON(ped, Hash*, int, bool)
    return uint32_t(out[0]);
}

// On your body, what the wheel shows. IS_PED_CARRYING_WEAPON looks the weapon up in the carried set (RVA 0x1AEEA60,
// the same lookup SET_CURRENT_PED_WEAPON uses).
bool carried(const Ped& p, uint32_t w) { return WEAPON::IS_PED_CARRYING_WEAPON(p, w) != FALSE; }
// Yours at all: carried, "got", or in the character's inventory.
bool has(const Ped& p, uint32_t w) {
    if (carried(p, w) || WEAPON::HAS_PED_GOT_WEAPON(p, w, 0, FALSE)) return true;
    const int inv = INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED(p);
    if (inv == 0 || inv == -1) return false;
    return INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_COUNT_WITH_ITEMID(inv, w, FALSE) > 0;
}

// One give through the game's inventory (worker fiber: it waits for the game's answer, a few frames).
// Weapons are inventory items: VI_GIVE_ITEM_TO_PED_ASYNC adds one (checked in game 2026-12-02: Klose K17 joined
// Jason's inventory, HAS_PED_GOT_WEAPON true, SET_CURRENT_PED_WEAPON put it in his hand). The weapon-only async give
// and _GIVE_WEAPON_COLLECTION_TO_PED leave a story character's persistent inventory unchanged.
bool giveOne(const Ped& p, uint32_t w, Fit fit, std::string* why) {
    if (!vspawn::giveItemRaw(p, w, kGiveCount1, kGiveReason, uint64_t(fit), why)) return false;  // refused: no wait
    for (int i = 0; i < 30 && !has(p, w); ++i) WAIT(0);
    return has(p, w);
}

// A single weapon from the menu, into your hands. Lands without swapping anything out first; when that kind is full
// (2 long guns, 2 handguns, 1 melee) the game replaces one and removes it instead of dropping it (Fit::SwapRemove).
bool give(const Ped& p, uint32_t w, bool equip) {
    std::string why;
    if (!carried(p, w)) {
        giveOne(p, w, Fit::Keep, &why);
        for (int i = 0; i < 30 && !carried(p, w); ++i) WAIT(0);
        if (!carried(p, w)) {
            util::log("give weapon %08X: %s; replacing one of that kind", w, why.empty() ? "no room" : why.c_str());
            why.clear();
            giveOne(p, w, Fit::SwapRemove, &why);
            for (int i = 0; i < 30 && !carried(p, w); ++i) WAIT(0);
        }
        if (!carried(p, w)) {
            util::log("give weapon %08X: %s", w, why.empty() ? "not carried" : why.c_str());
            return false;
        }
    }
    fillAmmo(p, w);
    if (equip) WEAPON::SET_CURRENT_PED_WEAPON(p, w, TRUE, 0, FALSE, FALSE, 0);
    return true;
}

// ---- Loadouts --------------------------------------------------------------------------------------------------
// GTA VI carries 2 long guns, 2 handguns, 1 melee weapon and a throwable, each on a fixed place on the body; the wheel
// shows only those (tested 2026-12-05: no limit change adds places). A loadout says what goes in those places.
// Applying one, kind by kind (only the kinds the loadout names):
//  1. what you carry of that kind is removed with WEAPON::_REMOVE_PED_WEAPONS_OF_TYPE(ped, carry class): the game's
//     own remove transaction for the first carried weapon of that class (RVA 0x2EE6AD0 -> 0x2EC0D10). Removed, not
//     dropped and not stored: nothing lands on the ground and no copies pile up in your inventory. Only weapons on your
//     body are touched (the native skips weapons without a body object), and if it ever takes a weapon of another
//     kind, that one is given straight back;
//  2. the loadout's weapons are given with Fit::Keep (equip only where there's room), into the places just freed, so
//     there is no swap animation and nothing is thrown;
//  3. full ammo, and the first long gun (else handgun) goes in your hands.
// Each step waits for the game to report it (a few frames), so a whole loadout takes about a second.
enum Kind { kLong, kHand, kMelee, kThrow, kOther, kKinds };
const char* const kKindName[] = {"Long Guns", "Handguns", "Melee", "Throwable", "Other"};
const int kKindCap[] = {2, 2, 1, 1, 0};

std::vector<int> g_class;  // carry class per g_all entry (-1 unknown), filled once
std::vector<int> g_kind;   // Kind per g_all entry
bool g_kindsReady = false;
bool g_applying = false;

void classify() {
    if (g_kindsReady) return;
    validate();
    g_kindsReady = true;
    g_class.assign(g_all.size(), -1);
    g_kind.assign(g_all.size(), kOther);
    int known = 0;
    for (size_t i = 0; i < g_all.size(); ++i) {
        const int c = carry::weaponClass(g_all[i].hash);
        const std::string grp = groupName(g_all[i].group);
        g_class[i] = c;
        known += c >= 0;
        Kind k;
        if (grp == "Melee") k = kMelee;
        else if (grp == "Throwables") k = kThrow;
        else if (c == 3) k = kLong;
        else if (c == 2) k = kHand;
        else if (c == 1) k = kMelee;  // shares the one-of-a-kind place with melee
        else if (grp == "Pistols" || grp == "Revolvers") k = kHand;
        else if (grp == "Tools & Other") k = kOther;
        else k = kLong;
        g_kind[i] = k;
    }
    int n[kKinds] = {};
    for (int k : g_kind) ++n[k];
    util::log("weapons: loadout kinds: %d long guns, %d handguns, %d melee, %d throwables, %d other (carry class read for %d of %zu)",
              n[kLong], n[kHand], n[kMelee], n[kThrow], n[kOther], known, g_all.size());
}
int indexOf(uint32_t h) {
    for (size_t i = 0; i < g_all.size(); ++i)
        if (g_all[i].hash == h) return int(i);
    return -1;
}
int kindOf(uint32_t h) { classify(); const int i = indexOf(h); return i < 0 ? kOther : g_kind[size_t(i)]; }
int classOf(uint32_t h) { classify(); const int i = indexOf(h); return i < 0 ? -1 : g_class[size_t(i)]; }
std::string nameOf(uint32_t h) { const Weapon* w = find(h); return w ? w->name : util::fmt("0x%08X", h); }
// The name the menu shows: the selected language's (nameOf is the English, for the log).
std::string shownName(uint32_t h) { return i18n::nameHash("weapon", h, nameOf(h)); }

bool onBody(const Ped& p, uint32_t w) { return carried(p, w); }

// What you carry, for the menu's rows: read at most twice a second (113 lookups), not every frame.
std::vector<uint32_t> g_bodyCache;
double g_bodyAt = -1;
std::vector<uint32_t> carriedAll(const Ped& p);
std::string carriedNames(int kind) {
    const double t = util::now();
    if (t - g_bodyAt > 0.5 || t < g_bodyAt) { g_bodyCache = carriedAll(game::me()); g_bodyAt = t; }
    std::string s;
    for (uint32_t h : g_bodyCache)
        if (kindOf(h) == kind) s += (s.empty() ? "" : ", ") + nameOf(h);
    return s.empty() ? std::string("none") : s;
}

std::vector<uint32_t> carriedOfKind(const Ped& p, int kind) {
    classify();
    std::vector<uint32_t> out;
    for (size_t i = 0; i < g_all.size(); ++i)
        if (g_kind[i] == kind && onBody(p, g_all[i].hash)) out.push_back(g_all[i].hash);
    return out;
}
std::vector<uint32_t> carriedAll(const Ped& p) {
    classify();
    std::vector<uint32_t> out;
    for (const Weapon& w : g_all)
        if (onBody(p, w.hash)) out.push_back(w.hash);
    return out;
}
bool waitOnBody(const Ped& p, uint32_t w, int frames) {
    for (int i = 0; i < frames && !onBody(p, w); ++i) WAIT(0);
    return onBody(p, w);
}

struct Loadout {
    std::string name;
    std::vector<uint32_t> weapons;  // any order; sorted into places by kind when applied
};

// The weapons of a loadout that this build has, per kind, capped to the places the body has.
void plan(const std::vector<uint32_t>& weapons, std::vector<uint32_t> want[kKinds], std::string* extra) {
    for (uint32_t h : weapons) {
        if (!h || !find(h)) continue;
        const int k = kindOf(h);
        if (k == kOther) continue;
        if (std::find(want[k].begin(), want[k].end(), h) != want[k].end()) continue;
        if (int(want[k].size()) >= kKindCap[k]) {
            if (extra) *extra += (extra->empty() ? "" : ", ") + nameOf(h);
            continue;
        }
        want[k].push_back(h);
    }
}

std::string describe(const std::vector<uint32_t>& weapons) {
    std::vector<uint32_t> want[kKinds];
    std::string extra;
    plan(weapons, want, &extra);
    std::string out;
    for (int k = 0; k < kOther; ++k) {
        if (want[k].empty()) continue;
        std::string names;
        for (uint32_t h : want[k]) names += (names.empty() ? "" : ", ") + shownName(h);
        out += util::fmt("%s%s: %s.", out.empty() ? "" : " ", i18n::tr(kKindName[k]).c_str(), names.c_str());
    }
    if (!extra.empty()) out += (out.empty() ? "" : " ") + util::fmt("Not carried (no room): %s.", extra.c_str());
    return out.empty() ? i18n::tr("None of its weapons are in this game build.") : out;
}

// Remove everything of one kind from your body. True when none is left. Worker fiber.
bool clearKind(const Ped& p, int kind, std::string* note) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        const std::vector<uint32_t> mine = carriedOfKind(p, kind);
        if (mine.empty()) return true;
        int cls = -1;
        for (uint32_t h : mine) {
            const int c = classOf(h);
            if (c >= 1 && c <= 3) { cls = c; break; }
        }
        if (cls < 0) {
            util::log("weapons: loadout: %s has no carry class the game can remove by", nameOf(mine[0]).c_str());
            return false;
        }
        const std::vector<uint32_t> before = carriedAll(p);
        vh::invoke<uint64_t>(0xEA2BB98924C11E6Cull, p, cls);  // _REMOVE_PED_WEAPONS_OF_TYPE(ped, carry class)
        std::vector<uint32_t> gone;
        for (int f = 0; f < 45 && gone.empty(); ++f) {
            WAIT(0);
            for (uint32_t h : before)
                if (!onBody(p, h)) gone.push_back(h);
        }
        if (gone.empty()) {
            util::log("weapons: loadout: removing carry class %d took nothing away", cls);
            return false;
        }
        for (uint32_t h : gone) {
            if (kindOf(h) == kind) continue;
            // Not the kind we're clearing: give it straight back.
            util::log("weapons: loadout: removing class %d also took %s; giving it back", cls, nameOf(h).c_str());
            std::string why;
            giveOne(p, h, Fit::Keep, &why);
            if (!waitOnBody(p, h, 30) && note) *note += (note->empty() ? "" : ", ") + util::fmt("%s went to your inventory", shownName(h).c_str());
            return false;
        }
    }
    return carriedOfKind(p, kind).empty();
}

// Put one weapon on your body. Worker fiber.
bool carryOne(const Ped& p, uint32_t w) {
    if (onBody(p, w)) return true;
    std::string why;
    giveOne(p, w, Fit::Keep, &why);
    if (waitOnBody(p, w, 30)) return true;
    // No room after all (the place didn't clear): the game picks what to replace, and removes it instead of dropping it.
    util::log("weapons: loadout: %s didn't fit (%s); replacing", nameOf(w).c_str(), why.empty() ? "no room" : why.c_str());
    why.clear();
    giveOne(p, w, Fit::SwapRemove, &why);
    return waitOnBody(p, w, 30);
}

// keepRest: fill the places the loadout leaves open with what you already carry of that kind (the builder's "Keep").
void apply(Loadout lo, bool keepRest) {
    if (g_applying || jobs::busy()) { util::notify("Still working on the last request"); return; }
    g_applying = true;
    jobs::post("Equipping loadout", [lo, keepRest] {
        Ped p = game::me();
        if (!p.valid()) { g_applying = false; util::notify("No player character right now"); return; }
        classify();
        std::vector<uint32_t> want[kKinds];
        std::string extra, note;
        plan(lo.weapons, want, &extra);
        std::vector<std::string> failed;
        int changed = 0;
        for (int k : {kLong, kHand, kMelee}) {
            if (want[k].empty()) continue;
            const std::vector<uint32_t> have = carriedOfKind(p, k);
            std::vector<uint32_t> fin = want[k];
            if (keepRest)
                for (uint32_t h : have)
                    if (int(fin.size()) < kKindCap[k] && std::find(fin.begin(), fin.end(), h) == fin.end()) fin.push_back(h);
            bool removeNeeded = false;
            for (uint32_t h : have)
                if (std::find(fin.begin(), fin.end(), h) == fin.end()) removeNeeded = true;
            if (removeNeeded) {
                ++changed;
                if (!clearKind(p, k, &note)) util::log("weapons: loadout: %s not fully cleared; giving anyway", kKindName[k]);
            }
            for (uint32_t h : fin) {
                if (onBody(p, h)) continue;
                ++changed;
                if (!carryOne(p, h)) failed.push_back(nameOf(h));
            }
            for (uint32_t h : fin) fillAmmo(p, h);
        }
        for (uint32_t h : want[kThrow]) {  // throwables: added where there's room, else replacing (removed, not dropped)
            if (!onBody(p, h)) { ++changed; if (!carryOne(p, h)) failed.push_back(nameOf(h)); }
            fillAmmo(p, h);
        }
        uint32_t hand = !want[kLong].empty() ? want[kLong][0] : !want[kHand].empty() ? want[kHand][0] : 0;
        if (hand && onBody(p, hand)) WEAPON::SET_CURRENT_PED_WEAPON(p, hand, TRUE, 0, FALSE, FALSE, 0);
        g_applying = false;
        g_bodyAt = -1;  // the rows read again
        std::string msg = changed ? util::fmt("Loadout ready: %s", lo.name.c_str()) : util::fmt("You already carry %s", lo.name.c_str());
        if (!failed.empty()) {
            std::string f;
            for (const std::string& s : failed) f += (f.empty() ? "" : ", ") + s;
            msg += util::fmt(". The game didn't take: %s", f.c_str());
        }
        if (!extra.empty()) msg += util::fmt(". No room for: %s", extra.c_str());
        if (!note.empty()) msg += ". " + note;
        util::notify("%s", msg.c_str());
        util::log("weapons: loadout \"%s\": %d changes, %zu failed", lo.name.c_str(), changed, failed.size());
    });
}

Loadout current(const Ped& p, const std::string& name) {
    Loadout lo{name, {}};
    for (int k : {kLong, kHand, kMelee, kThrow}) {
        std::vector<uint32_t> c = carriedOfKind(p, k);
        if (int(c.size()) > kKindCap[k]) c.resize(size_t(kKindCap[k]));
        lo.weapons.insert(lo.weapons.end(), c.begin(), c.end());
    }
    return lo;
}

// Built-in loadouts (hashes from the game's weapon table; a weapon this build lacks is skipped).
const struct { const char* name; uint32_t w[6]; } kPresets[] = {
    {"Assault", {0x5DD5E66Du /*Kozlov KZ-59*/, 0x298D4E30u /*Duke 556*/, 0x5875B5DCu /*Klose K17*/,
                 0xA96D4140u /*Scorpio Akulus*/, 0x4969611Cu /*Combat Knife*/, 0xC24E18BFu /*Frag Grenade*/}},
    {"Close Quarters", {0x2E40179Cu /*Girardi AZ1200*/, 0x9B877501u /*Vom Feuer VF5*/, 0x5875B5DCu /*Klose K17*/,
                        0xED6E6008u /*Machete*/, 0x517AB3F0u /*Molotov*/, 0}},
    {"Marksman", {0xF6F083A9u /*Fairview FF-50*/, 0xACBF3E81u /*Hillinger M306*/, 0x5875B5DCu /*Klose K17*/,
                  0xA96D4140u /*Scorpio Akulus*/, 0x6B992EEEu /*Hunting Knife*/, 0x82ACE2D4u /*Flash Grenade*/}},
    {"Heavy", {0xD1882243u /*AdB M350 Combat MG*/, 0x1FEF3CBDu /*Hauners H-AT RPG*/, 0x5875B5DCu /*Klose K17*/,
               0x40C2BFB8u /*Wortham WCR1*/, 0x027DF103u /*Sledgehammer*/, 0x25EAE03Cu /*Sticky Bomb*/}},
};
Loadout preset(size_t i) {
    Loadout lo{kPresets[i].name, {}};
    for (uint32_t h : kPresets[i].w) lo.weapons.push_back(h);
    return lo;
}

// Your loadouts: Kerosene\loadouts.txt, "name|HASH,HASH,...".
std::vector<Loadout> g_saved;
bool g_savedLoaded = false;
int g_savedSel = -1;
double g_deleteArmed = 0;
std::wstring loadoutPath() { return util::dataDir() + L"loadouts.txt"; }
void loadSaved() {
    if (g_savedLoaded) return;
    g_savedLoaded = true;
    for (const std::string& raw : util::readLines(loadoutPath())) {
        const std::string line = util::trim(raw);
        if (line.empty() || line[0] == '#') continue;
        const std::vector<std::string> f = util::split(line, '|');
        if (f.size() < 2 || util::trim(f[0]).empty()) continue;
        Loadout lo{util::trim(f[0]), {}};
        for (const std::string& h : util::split(f[1], ','))
            if (uint32_t v = uint32_t(strtoul(util::trim(h).c_str(), nullptr, 16))) lo.weapons.push_back(v);
        g_saved.push_back(lo);
    }
}
void saveSaved() {
    std::string out = "# Kerosene loadouts: name|weapon hashes (hex), any order. Edit freely while the game is closed.\n";
    for (const Loadout& lo : g_saved) {
        out += lo.name + "|";
        for (size_t i = 0; i < lo.weapons.size(); ++i) out += util::fmt("%s%08X", i ? "," : "", lo.weapons[i]);
        out += "\n";
    }
    if (!util::writeFile(loadoutPath(), out)) util::notify("Couldn't save loadouts.txt");
}
std::string cleanName(std::string s, const std::string& fallback) {
    for (char& c : s) if (c == '|' || c == '\r' || c == '\n') c = ' ';
    s = util::trim(s);
    return s.empty() ? fallback : s;
}

// The builder: one place per row; index 0 = Keep (leave what you carry there).
const int kSlotKind[6] = {kLong, kLong, kHand, kHand, kMelee, kThrow};
const char* const kSlotName[6] = {"Long Gun 1", "Long Gun 2", "Handgun 1", "Handgun 2", "Melee", "Throwable"};
int g_slot[6] = {};
std::vector<uint32_t> g_choices[kKinds];  // per kind, by name
void buildChoices() {
    classify();
    for (auto& c : g_choices) c.clear();
    for (size_t i = 0; i < g_all.size(); ++i) g_choices[g_kind[i]].push_back(g_all[i].hash);
}
uint32_t slotHash(int s) {
    const auto& c = g_choices[kSlotKind[s]];
    return (g_slot[s] > 0 && g_slot[s] <= int(c.size())) ? c[size_t(g_slot[s] - 1)] : 0;
}
void setSlots(const std::vector<uint32_t>& weapons) {
    buildChoices();
    for (int& v : g_slot) v = 0;
    std::vector<uint32_t> want[kKinds];
    plan(weapons, want, nullptr);
    int used[kKinds] = {};
    for (int s = 0; s < 6; ++s) {
        const int k = kSlotKind[s];
        if (used[k] >= int(want[k].size())) continue;
        const uint32_t h = want[k][size_t(used[k]++)];
        const auto& c = g_choices[k];
        const auto it = std::find(c.begin(), c.end(), h);
        if (it != c.end()) g_slot[s] = int(it - c.begin()) + 1;
    }
}
Loadout builderLoadout() {
    Loadout lo{"your loadout", {}};
    for (int s = 0; s < 6; ++s)
        if (uint32_t h = slotHash(s)) lo.weapons.push_back(h);
    return lo;
}

int g_loadoutsMenu = -1, g_builderMenu = -1, g_savedMenu = -1;

void buildLoadoutMenus() {
    g_loadoutsMenu = ui::create("Loadouts", "loadouts");
    g_builderMenu = ui::create("Build a Loadout", "loadout_builder");
    ui::get(g_builderMenu).remember = false;  // its picks follow what you carry; loadouts.txt keeps saved loadouts
    g_savedMenu = ui::create("Loadout", "loadout_saved");

    ui::get(g_loadoutsMenu).rebuild = [](ui::Menu& m) {
        validate();
        classify();
        loadSaved();
        for (int k : {kLong, kHand, kMelee, kThrow}) {
            m.info(i18n::tr(kKindName[k]), util::fmt("What you carry: %d place%s on your body.", kKindCap[k], i18n::plural(kKindCap[k])),
                   [k] { return carriedNames(k); });
        }
        m.link("Build a Loadout", g_builderMenu,
               "Pick each place yourself: 2 long guns, 2 handguns, a melee weapon and a throwable. Starts from what you carry.",
               [] { setSlots(current(game::me(), "").weapons); });
        m.action("Save What I Carry...", "Keep your current weapons as a loadout of your own (Kerosene\\loadouts.txt).", [] {
            ui::textInput("Name this loadout:", util::fmt("Loadout %zu", g_saved.size() + 1), [](const std::string& s) {
                Loadout lo = current(game::me(), cleanName(s, util::fmt("Loadout %zu", g_saved.size() + 1)));
                if (lo.weapons.empty()) return util::notify("You aren't carrying any weapons to save");
                g_saved.push_back(lo);
                saveSaved();
                util::notify("Saved \"%s\"", lo.name.c_str());
                ui::refresh();
            });
        });
        for (size_t i = 0; i < std::size(kPresets); ++i) {
            const Loadout lo = preset(i);
            m.action(lo.name, util::fmt("Equip: %s Replaces what you carry of those kinds; nothing is dropped.", describe(lo.weapons).c_str()),
                     [i] { apply(preset(i), false); })
                .val([] { return i18n::tr("Preset"); });
        }
        for (size_t i = 0; i < g_saved.size(); ++i) {
            const int idx = int(i);
            m.link(g_saved[i].name, g_savedMenu, describe(g_saved[i].weapons), [idx] { g_savedSel = idx; })
                .val([] { return i18n::tr("Yours"); });
        }
    };

    ui::get(g_builderMenu).rebuild = [](ui::Menu& m) {
        buildChoices();
        for (int s = 0; s < 6; ++s) {
            std::vector<std::string> opts{"Keep"};
            for (uint32_t h : g_choices[kSlotKind[s]]) opts.push_back(nameOf(h));
            m.list(kSlotName[s], &g_slot[s], opts,
                   "Keep leaves whatever you carry there. Weapons are sorted into places the way the game carries them.");
        }
        m.action("Equip This Loadout", "Puts these weapons on your body with full ammo. What they replace is removed, not dropped.",
                 [] { apply(builderLoadout(), true); });
        m.action("Save As Loadout...", "Keep these choices as a loadout of your own.", [] {
            if (builderLoadout().weapons.empty()) return util::notify("Pick at least one weapon first");
            ui::textInput("Name this loadout:", util::fmt("Loadout %zu", g_saved.size() + 1), [](const std::string& s) {
                Loadout lo = builderLoadout();
                lo.name = cleanName(s, util::fmt("Loadout %zu", g_saved.size() + 1));
                g_saved.push_back(lo);
                saveSaved();
                util::notify("Saved \"%s\"", lo.name.c_str());
            });
        });
        m.action("Start From What I Carry", "Fill the places with your current weapons.", [] {
            setSlots(current(game::me(), "").weapons);
            ui::refresh();
        });
        m.action("Clear Choices", "Every place back to Keep.", [] {
            for (int& v : g_slot) v = 0;
            ui::refresh();
        });
    };

    ui::get(g_savedMenu).rebuild = [](ui::Menu& m) {
        if (g_savedSel < 0 || g_savedSel >= int(g_saved.size())) return;
        m.title = g_saved[size_t(g_savedSel)].name;
        m.action("Equip", "Put this loadout on your body with full ammo. What it replaces is removed, not dropped.",
                 [] { apply(g_saved[size_t(g_savedSel)], false); });
        m.link("Edit in Builder", g_builderMenu, "Load it into Build a Loadout.", [] { setSlots(g_saved[size_t(g_savedSel)].weapons); });
        m.action("Overwrite With What I Carry", "Replace its weapons with your current ones.", [] {
            Loadout lo = current(game::me(), g_saved[size_t(g_savedSel)].name);
            if (lo.weapons.empty()) return util::notify("You aren't carrying any weapons to save");
            g_saved[size_t(g_savedSel)] = lo;
            saveSaved();
            util::notify("Updated \"%s\"", lo.name.c_str());
            ui::refresh();
        });
        m.action("Rename...", "Give it a new name.", [] {
            ui::textInput("New name:", g_saved[size_t(g_savedSel)].name, [](const std::string& s) {
                if (g_savedSel < 0 || g_savedSel >= int(g_saved.size())) return;
                g_saved[size_t(g_savedSel)].name = cleanName(s, g_saved[size_t(g_savedSel)].name);
                saveSaved();
                ui::refresh();
            });
        });
        m.action("Delete", "Press twice to delete this loadout.", [] {
            const double t = util::now();
            if (t > g_deleteArmed) { g_deleteArmed = t + 3.0; return util::notify("Press Delete again to confirm"); }
            g_deleteArmed = 0;
            const std::string n = g_saved[size_t(g_savedSel)].name;
            g_saved.erase(g_saved.begin() + g_savedSel);
            g_savedSel = -1;
            saveSaved();
            util::notify("Deleted \"%s\"", n.c_str());
            ui::pop();
        });
        m.info("Weapons", "", [] {
            if (g_savedSel < 0 || g_savedSel >= int(g_saved.size())) return std::string();
            std::string s;
            for (uint32_t h : g_saved[size_t(g_savedSel)].weapons) s += (s.empty() ? "" : ", ") + nameOf(h);
            return s;
        });
    };
}

void refillAll() {
    Ped p = game::me();
    for (const Weapon& w : g_all) fillAmmo(p, w.hash);
    WEAPON::_REFILL_AMMO_IN_CURRENT_PED_WEAPON(p);
}

// Camera ray: where the player's shot lands (the gameplay camera's line, as the crosshair is).
bool aimHit(Vector3* at, Entity* hitEnt) {
    Vector3 from = CAM::GET_GAMEPLAY_CAM_COORD();
    Vector3 d = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
    Vector3 to = game::vec(from.x + d.x * 1000.f, from.y + d.y * 1000.f, from.z + d.z * 1000.f);
    int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, game::me(), 7);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    uint32_t st = vh::invoke<uint32_t>(0xAEF704E212175383ull, h, hit, end, normal, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    memcpy(at, end, sizeof(Vector3));
    if (hitEnt) { hitEnt->a = ent[0]; hitEnt->b = ent[1]; }
    return true;
}

void onShotImpl();
void onShot() { onShotImpl(); }
void onShotImpl() {
    Vector3 at;
    Entity e;
    if (!aimHit(&at, &e)) return;
    Ped me = game::me();
    if (g_oneHit && e.valid() && ENTITY::IS_ENTITY_A_PED(e) && e != me)
        ENTITY::SET_ENTITY_HEALTH(e, 0, me, FALSE, FALSE);
    // Explosive / incendiary rounds never go off right next to you (a shot into a wall at arm's length).
    const Vector3 mc = game::coords(me);
    const float dx = at.x - mc.x, dy = at.y - mc.y, dz = at.z - mc.z;
    const bool tooClose = dx * dx + dy * dy + dz * dz < 3.0f * 3.0f * std::max(1.0f, g_explosionSize);
    if ((g_impact == 1 || g_impact == 2) && tooClose) return;
    switch (g_impact) {
    case 1: FIRE::ADD_EXPLOSION(at, g_explosionType, g_explosionSize, g_explosionSound ? TRUE : FALSE, FALSE, 1.0f); break;
    case 2: FIRE::START_SCRIPT_FIRE(at, 25.f, Any(0), 1.0f, 0); break;
    case 3:
        bookmarks::rememberSpot();
        game::teleport(game::mover(), game::vec(at.x, at.y, at.z + 1.0f));
        break;
    case 4:
        if (e.valid() && e != me && e != game::vehicle()) {
            Entity del = e;
            game::deleteEntity(del);
        }
        break;
    case 5:
        if (e.valid() && e != me) {
            Vector3 from = CAM::GET_GAMEPLAY_CAM_COORD();
            float dx = at.x - from.x, dy = at.y - from.y, dz = at.z - from.z, l = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (l > 0.01f) {
                const float f = 60.f / l;
                ENTITY::APPLY_FORCE_TO_ENTITY(e, 1, game::vec(dx * f, dy * f, dz * f + 10.f), game::vec(0, 0, 0), 0, FALSE, TRUE,
                                              TRUE, FALSE, TRUE);
            }
        }
        break;
    default: break;
    }
}

}  // namespace

void testImpact(int mode) {
    int keep = g_impact;
    g_impact = mode;
    Vector3 at{};
    Entity e;
    bool ok = aimHit(&at, &e);
    util::log("lab: aim %s at %.1f %.1f %.1f ent %s", ok ? "hit" : "miss", at.x, at.y, at.z, e.valid() ? "yes" : "no");
    onShot();
    g_impact = keep;
}

// lab: wfit HASH MODE (0 keep, 1 swap, 2 store, 3 swap removing) and carry [on|off]
std::string giveWithFit(uint32_t w, int mode) {
    Ped p = game::me();
    const bool before = has(p, w);
    std::string why;
    const Fit fit = mode == 1 ? Fit::Swap : mode == 2 ? Fit::Store : mode == 3 ? Fit::SwapRemove : Fit::Keep;
    const bool ok = giveOne(p, w, fit, &why);
    return util::fmt("%s (had it before: %s) %s", ok ? "in the inventory" : "NOT added", before ? "yes" : "no", why.c_str());
}
std::string carryState(const std::string& arg) {
    validate();
    if (arg == "on") carry::raise(game::me());
    else if (arg == "off") carry::restore(game::me());
    carry::Limits l;
    std::string why;
    const bool sup = carry::supported(&why);
    if (!carry::read(game::me(), &l)) return util::fmt("carry: no limits read (%s)", sup ? "not a character inventory" : why.c_str());
    return util::fmt("carry: inventory %08X long %d, hand %d, third %d", uint32_t(l.inventory), l.longGuns, l.handguns, l.third);
}

std::string loadoutState() {
    Ped p = game::me();
    classify();
    std::string out;
    for (size_t i = 0; i < g_all.size(); ++i)
        if (carried(p, g_all[i].hash))
            out += util::fmt("%s%s [%s, class %d]", out.empty() ? "" : "; ", g_all[i].name.c_str(), kKindName[g_kind[i]], g_class[i]);
    return "loadout: " + (out.empty() ? std::string("nothing carried") : out);
}

std::string inventory(const Ped& p) {
    validate();
    std::string out;
    int n = 0;
    for (const Weapon& w : g_all)
        if (WEAPON::HAS_PED_GOT_WEAPON(p, w.hash, 0, FALSE)) { out += w.name + ", "; ++n; }
    return util::fmt("%d: ", n) + out;
}

int buildMenu() {
    int id = ui::create("Weapons", "weapons");
    buildLoadoutMenus();
    int giveM = ui::create("Give Weapons", "give_weapons");
    g_catMenu = ui::create("Category", "weapon_category");
    int ammo = ui::create("Ammo", "ammo");
    int gun = ui::create("Bullets & Gun Modes", "gun_modes");

    ui::get(id)
        .link("Loadouts", g_loadoutsMenu,
              "What you carry: 2 long guns, 2 handguns, a melee weapon and a throwable. Presets, your own loadouts, and a builder. "
              "Swaps without dropping anything.")
        .link("Give Weapons", giveM, "Every weapon in the game by category, with its real name.")
        .link("Ammo", ammo, "Refill, infinite ammo, no reload.")
        .link("Bullets & Gun Modes", gun, "Explosive and incendiary rounds, teleport / delete / force guns, one-hit kills.")
        .action("Drop Current Weapon", "Drops the weapon in your hands.", [] {
            WEAPON::MAKE_PED_DROP_WEAPON(game::me(), TRUE, 0, FALSE, FALSE);
        })
        .info("Current Weapon", "What you're holding.", [] {
            uint32_t w = currentWeapon(game::me());
            validate();
            const Weapon* k = find(w);
            return k ? k->name : (w == kUnarmed ? std::string("Unarmed") : util::fmt("0x%08X", w));
        });

    ui::get(giveM).rebuild = [](ui::Menu& m) {
        validate();
        for (size_t c = 0; c < g_catNames.size(); ++c) {
            int n = 0;
            for (const Weapon& w : g_all) n += groupName(w.group) == g_catNames[c];
            int ci = int(c);
            m.link(g_catNames[c], g_catMenu, util::fmt("%d weapons.", n), [ci] { g_cat = ci; }).val([n] { return util::fmt("%d", n); });
        }
        m.info("Weapons Found", "Names from the game's own text table; only hashes the game accepts as weapons are listed.",
               [] { return util::fmt("%zu", g_all.size()); });
    };
    ui::get(g_catMenu).rebuild = [](ui::Menu& m) {
        validate();
        if (g_cat < 0 || g_cat >= int(g_catNames.size())) return;
        const int catIndex = g_cat;
        const std::string cat = g_catNames[size_t(catIndex)];
        m.title = i18n::name("category", cat, cat);
        for (const Weapon& w : g_all) {
            if (groupName(w.group) != cat) continue;
            const uint32_t h = w.hash;
            const std::string nm = i18n::nameHash("weapon", h, w.name);
            m.action(nm, util::fmt("Put the %s (0x%08X) in your hands, with full ammo. If that kind is full (2 long guns, 2 handguns, 1 melee), it replaces one of them; nothing is dropped.", nm.c_str(), h), [h, nm] {
                jobs::post(util::fmt("Giving %s", nm.c_str()).c_str(), [h, nm] {
                    if (give(game::me(), h, true)) { g_bodyAt = -1; util::notify("%s", nm.c_str()); }
                    else util::notify("The game didn't take the %s (the log says why)", nm.c_str());
                });
            });
        }
    };

    ui::get(ammo)
        .action("Refill All Ammo", "Max ammo for every weapon.", [] { validate(); refillAll(); util::notify("Ammo refilled"); })
        .toggle("Infinite Ammo", &g_infAmmo, "Keeps the weapon in your hands full.")
        .toggle("No Reload", &g_noReload, "Bottomless magazine.", [] {
            if (!g_noReload) WEAPON::SET_PED_INFINITE_AMMO_CLIP(game::me(), FALSE);
        })
        .action("Remove All Ammo", "Empties every weapon.", [] { WEAPON::_REMOVE_ALL_PED_AMMO(game::me()); });

    ui::get(gun)
        .list("Impact Effect", &g_impact, kImpactNames, "What happens where your shots land.")
        .integer("Explosion Type", &g_explosionType, 0, 80, 1, "%d", "The game's explosion type for Explosive rounds.")
        .real("Explosion Size", &g_explosionSize, 0.1f, 10.f, 0.1f, "%.1fx", "Explosion scale.")
        .toggle("Explosion Sound", &g_explosionSound, "Audible explosions.")
        .toggle("One-Hit Kills", &g_oneHit, "Any ped you shoot dies at once.");
    return id;
}

void tick(double now) {
    Ped p = game::me();
    if (!p.valid()) return;
    if (!g_validated && models::validationDone()) validate();  // once, after the model checks
    if (g_noReload) WEAPON::SET_PED_INFINITE_AMMO_CLIP(p, TRUE);
    if (g_infAmmo && now >= g_nextAmmo) {
        g_nextAmmo = now + 0.25;
        uint32_t w = currentWeapon(p);
        if (w && w != kUnarmed) fillAmmo(p, w);
    }
    if ((g_impact || g_oneHit) && now >= g_nextImpact && PED::IS_PED_SHOOTING(p)) {
        g_nextImpact = now + 0.08;
        onShot();
    }
}

// The ped you become (asplayer.cpp, 0.11.0): your carried weapons go with you.
std::vector<uint32_t> carriedList(const Ped& p) { return game::exists(p) ? carriedAll(p) : std::vector<uint32_t>{}; }
bool giveTo(const Ped& p, uint32_t w) { return game::exists(p) && give(p, w, false); }
}  // namespace weapons
