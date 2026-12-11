// Kerosene - the ped you become: fighting like your story character (0.11.0).
//
// Reported: as another character (Model Changer, Play as Nearest NPC, Copy Nearest NPC, Saved NPCs) you can't fight.
// The Model Changer makes a new ped of the model and moves control into it (CHANGE_PLAYER_PED, game.cpp); nothing of
// what makes Jason or Lucia a fighter goes with control. What the game keeps per ped, and Kerosene now carries over
// from the ped you were (read before control moves, so the game can't have changed it yet):
//  * its brawling style: the punches, kicks and grapples the ped knows. The game reads it from the model's record when
//    it builds a ped (word +0x25c; the protagonists' own, an ambient model's "bs_ai" 0x802C604D, DurtyFree's peds.json),
//    keeps it per ped (_GET / _SET_PED_BRAWLING_STYLE, a getter/setter pair on the same ped field, VISE's 1.0.2.1 notes),
//    and a ped built from another model as a lead had "no punches or kicks" (the Protagonist Swap Mod, wears.rs). This is
//    the likeliest cause of the report.
//  * its attributes: health, stamina, melee stamina, strength, grit... and their maximums and regeneration (the ranks
//    VIper's Ped Shared Assets copies across the same switch; a ped with no melee stamina can't throw a punch).
//  * the player's health settings (health config "health_sp_player" 0xBACA8EF9, the protagonists' in peds.json).
//  * four ped flags that block a player fighting, cleared if the game made the ped with them (numbers and names checked
//    against the 1.0.2.1 executable, VISE ped-flags-anims-tasks-1.0.2.1.md): 25 DisableMelee, 131 DisableGrappleByPlayer,
//    197 BlockWeaponSwitching, 724 DisablePlayerLockon.
//  * its side: the relationship group (and default group). A new ped is made in its model's group (CIVMALE, a gang,
//    COP...). The game decides from the groups who is a friend: lock-on on a friend is Aim / Interact (talk, not fight,
//    the same button), and peds of your new group won't take you on. The ped you were is in the player's group.
//  * its interaction personality: how the game treats the ped's encounters (the Interact half of lock-on), per ped.
//  * its health: a model's max health is its own (a civilian's is low: a couple of hits and you're down).
//  * its weapons: weapons are inventory items on the body, and a new ped has none of yours. The ones you carry are
//    given to it (the same give as Weapons > loadouts), then empty hands, so the fists are ready.
// An NPC you borrowed (Play as Nearest NPC) gets its own side, personality and health back when control leaves it.
// Every change is logged (`as player:`), with the config flags and combat attributes that still differ from the ped
// you were (`as player: flags differ`), so a report from the game says what else to carry over.
// Copy Flags (EXP, off): also copies those config flags and combat attributes. Off by default: their numbers aren't
// documented for this game, and some are the game's own state for that ped.
#include "kerosene.h"

#include <map>

namespace asplayer {
namespace {
bool g_on = true;           // Fight Like Your Character (Model Changer), on by default
bool g_copyFlags = false;   // Copy Flags (EXP)
constexpr int kFlags = 1116;    // config flags compared: ePedScriptConfigFlags has 1,116 in 1.0.2.1 (VISE)
constexpr int kAttributes = 163; // combat attributes compared: eCombatAttributes 0..162 (VISE)
// Ped flags that stop a player fighting (ePedScriptConfigFlags, 1.0.2.1): cleared on the ped you become.
constexpr int kBlockers[] = {25 /*DisableMelee*/, 131 /*DisableGrappleByPlayer*/, 197 /*BlockWeaponSwitching*/, 724 /*DisablePlayerLockon*/};
// ePedAttribute ranks copied (VIper's verified list): health, stamina, melee stamina, special ability, strength, grit,
// their regeneration and maximums, body muscle, shooting skill.
constexpr int kRanks[] = {0, 1, 2, 3, 19, 20, 24, 25, 26, 27, 29, 30, 31, 32, 33, 35};
constexpr int kRankCount = int(sizeof(kRanks) / sizeof(kRanks[0]));
constexpr uint32_t kPlayerHealthConfig = 0xBACA8EF9u;  // joaat("health_sp_player")

struct Own { uint32_t group = 0, home = 0, personality = 0, brawl = 0; int maxHealth = 0; int ranks[kRankCount] = {}; bool blocked[4] = {}; };
std::map<std::pair<uint64_t, uint64_t>, Own> g_own;  // borrowed NPCs: what was theirs, to give back

Own read(const Ped& p) {
    Own o;
    o.group = PED::GET_PED_RELATIONSHIP_GROUP_HASH(p);
    o.home = PED::GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(p);
    o.personality = PED::_GET_PED_INTERACTION_PERSONALITY(p);
    o.maxHealth = ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE);
    o.brawl = PED::_GET_PED_BRAWLING_STYLE(p);
    for (int i = 0; i < kRankCount; ++i) o.ranks[i] = ATTRIBUTE::GET_ATTRIBUTE_RANK(p, kRanks[i]);
    for (int i = 0; i < 4; ++i) o.blocked[i] = PED::GET_PED_CONFIG_FLAG(p, kBlockers[i]) != FALSE;
    return o;
}
}  // namespace

bool* enabled() { return &g_on; }
bool* copyFlags() { return &g_copyFlags; }

Snapshot capture(const Ped& you) {
    Snapshot s;
    if (!game::exists(you)) return s;
    const Own o = read(you);
    s.valid = true;
    s.from = you;
    s.group = o.group;
    s.home = o.home;
    s.personality = o.personality;
    s.maxHealth = o.maxHealth;
    s.brawl = o.brawl;
    for (int i = 0; i < kRankCount && i < int(sizeof(s.ranks) / sizeof(s.ranks[0])); ++i) s.ranks[i] = o.ranks[i];
    s.health = ENTITY::GET_ENTITY_HEALTH(you);
    s.weapons = weapons::carriedList(you);
    return s;
}

// Worker fiber (the weapons wait for the game's answer). `np` is the ped you control now; `borrowed`: an NPC of the world.
void apply(const Ped& np, const Snapshot& s, bool borrowed, bool animal) {
    if (!g_on || !s.valid || !game::exists(np) || np != game::me()) return;
    const auto kept = g_own.find({np.a, np.b});
    const Own before = borrowed && kept != g_own.end() ? kept->second : read(np);  // read before control moved (keepOwn)
    if (borrowed) g_own[{np.a, np.b}] = before;
    // 1. Your side.
    if (s.group) PED::SET_PED_RELATIONSHIP_GROUP_HASH(np, s.group);
    if (s.home) PED::SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(np, s.home);
    // 2. How the game treats your encounters.
    if (s.personality) PED::_SET_PED_INTERACTION_PERSONALITY(np, s.personality);
    // 3. Your moves: the brawling style, the attributes behind them, the player's health settings, and no flag that
    // stops a player fighting.
    if (s.brawl && !animal) PED::_SET_PED_BRAWLING_STYLE(np, s.brawl);  // an animal keeps its own (Animal Controls)
    for (int i = 0; i < kRankCount; ++i)
        if (s.ranks[i] > 0 && s.ranks[i] != before.ranks[i]) ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(np, kRanks[i], s.ranks[i]);
    if (!animal) PED::_SET_PED_HEALTH_CONFIG(np, kPlayerHealthConfig);
    std::string cleared;
    for (int i = 0; i < 4; ++i)
        if (before.blocked[i]) {
            PED::SET_PED_CONFIG_FLAG(np, kBlockers[i], FALSE);
            cleared += util::fmt("%s%d", cleared.empty() ? "" : " ", kBlockers[i]);
        }
    // 4. Your health: at least what you had as a maximum, filled to what you had.
    int maxH = before.maxHealth;
    if (s.maxHealth > maxH) {
        ENTITY::SET_ENTITY_MAX_HEALTH(np, s.maxHealth);
        maxH = s.maxHealth;
    }
    if (s.health > 0) ENTITY::SET_ENTITY_HEALTH(np, std::min(std::max(s.health, ENTITY::GET_ENTITY_HEALTH(np)), maxH), Entity{}, FALSE, FALSE);
    // 5. Your weapons, then empty hands (an animal has its own attack: Animal Controls).
    int given = 0;
    if (!animal) {
        for (uint32_t w : s.weapons)
            if (weapons::giveTo(np, w)) ++given;
        const uint32_t fists = WEAPON::_GET_DEFAULT_UNARMED_WEAPON_HASH(np);
        if (fists) WEAPON::SET_CURRENT_PED_WEAPON(np, fists, TRUE, 0, FALSE, FALSE, 0);
    }
    // 6. What else differs from the ped you were (logged; copied with Copy Flags).
    std::string flags, attrs;
    int copied = 0;
    if (game::exists(s.from) && s.from != np) {
        for (int f = 0; f < kFlags; ++f) {
            const BOOL a = PED::GET_PED_CONFIG_FLAG(s.from, f), b = PED::GET_PED_CONFIG_FLAG(np, f);
            if ((a != FALSE) == (b != FALSE)) continue;
            flags += util::fmt("%s%d=%d", flags.empty() ? "" : " ", f, a != FALSE);
            if (g_copyFlags) { PED::SET_PED_CONFIG_FLAG(np, f, a); ++copied; }
        }
        for (int c = 0; c < kAttributes; ++c) {
            const BOOL a = PED::_GET_PED_COMBAT_ATTRIBUTE(s.from, c), b = PED::_GET_PED_COMBAT_ATTRIBUTE(np, c);
            if ((a != FALSE) == (b != FALSE)) continue;
            attrs += util::fmt("%s%d=%d", attrs.empty() ? "" : " ", c, a != FALSE);
            if (g_copyFlags) { PED::SET_PED_COMBAT_ATTRIBUTES(np, c, a); ++copied; }
        }
    }
    const Own after = read(np);
    util::log("as player: %s ped %llX:%llX: side %08X -> %08X (yours %08X), personality %08X -> %08X (yours %08X), brawling style %08X -> %08X "
              "(yours %08X), melee stamina %d -> %d (yours %d), max health %d -> %d, blocking flags cleared [%s], %d of %zu weapons given%s",
              borrowed ? "borrowed" : animal ? "animal" : "new", (unsigned long long)np.a, (unsigned long long)np.b, before.group, after.group, s.group,
              before.personality, after.personality, s.personality, before.brawl, after.brawl, s.brawl, before.ranks[2], after.ranks[2], s.ranks[2],
              before.maxHealth, after.maxHealth, cleared.c_str(), given, s.weapons.size(), animal ? " (animal: none)" : "");
    util::log("as player: flags differ from the ped you were [%s]; combat attributes differ [%s]%s", flags.c_str(), attrs.c_str(),
              g_copyFlags ? util::fmt(": %d copied (Copy Flags)", copied).c_str() : "");
}

// Before control moves into an NPC of the world: what's its own (once control has moved, the game may already treat it
// as the player's).
void keepOwn(const Ped& p) {
    if (game::exists(p) && !g_own.count({p.a, p.b})) g_own[{p.a, p.b}] = read(p);
}
// Control left `p` (an NPC you borrowed): its own side, personality and health back.
void release(const Ped& p) {
    const auto it = g_own.find({p.a, p.b});
    if (it == g_own.end()) return;
    const Own o = it->second;
    g_own.erase(it);
    if (!game::exists(p)) return;
    if (o.group) PED::SET_PED_RELATIONSHIP_GROUP_HASH(p, o.group);
    if (o.home) PED::SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(p, o.home);
    if (o.personality) PED::_SET_PED_INTERACTION_PERSONALITY(p, o.personality);
    if (o.brawl) PED::_SET_PED_BRAWLING_STYLE(p, o.brawl);
    for (int i = 0; i < kRankCount; ++i)
        if (o.ranks[i] > 0) ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(p, kRanks[i], o.ranks[i]);
    for (int i = 0; i < 4; ++i)
        if (o.blocked[i]) PED::SET_PED_CONFIG_FLAG(p, kBlockers[i], TRUE);
    if (o.maxHealth > 0 && ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE) != o.maxHealth) {
        ENTITY::SET_ENTITY_MAX_HEALTH(p, o.maxHealth);
        if (ENTITY::GET_ENTITY_HEALTH(p) > o.maxHealth) ENTITY::SET_ENTITY_HEALTH(p, o.maxHealth, Entity{}, FALSE, FALSE);
    }
    util::log("as player: %llX:%llX given back its side %08X and personality %08X", (unsigned long long)p.a, (unsigned long long)p.b, o.group, o.personality);
}

// Lab / the menu's check: the ped you control against the story character you were, now.
std::string compare() {
    const Ped me = game::me(), was = game::basePed();
    if (!game::exists(me) || me == was || !game::exists(was)) return "you're your own character: nothing to compare";
    const Own a = read(was), b = read(me);
    int nf = 0, na = 0;
    std::string flags;
    for (int f = 0; f < kFlags; ++f)
        if ((PED::GET_PED_CONFIG_FLAG(was, f) != FALSE) != (PED::GET_PED_CONFIG_FLAG(me, f) != FALSE)) {
            ++nf;
            flags += util::fmt("%s%d=%d", flags.empty() ? "" : " ", f, PED::GET_PED_CONFIG_FLAG(was, f) != FALSE);
        }
    for (int c = 0; c < kAttributes; ++c) na += (PED::_GET_PED_COMBAT_ATTRIBUTE(was, c) != FALSE) != (PED::_GET_PED_COMBAT_ATTRIBUTE(me, c) != FALSE);
    std::string ranks;
    for (int i = 0; i < kRankCount; ++i)
        if (a.ranks[i] != b.ranks[i]) ranks += util::fmt("%s%d=%d/%d", ranks.empty() ? "" : " ", kRanks[i], b.ranks[i], a.ranks[i]);
    util::log("as player check: side %08X / yours %08X, home %08X / %08X, personality %08X / %08X, brawling style %08X / %08X, attribute ranks "
              "differ [%s], max health %d / %d, flags differ [%s], %d combat attributes differ, weapons carried %zu / %zu, in melee %d",
              b.group, a.group, b.home, a.home, b.personality, a.personality, b.brawl, a.brawl, ranks.c_str(), b.maxHealth, a.maxHealth, flags.c_str(), na,
              weapons::carriedList(me).size(), weapons::carriedList(was).size(), PED::IS_PED_IN_MELEE_COMBAT(me) ? 1 : 0);
    return util::fmt("side %s, moves %s, personality %s, max health %d/%d, %d flags and %d combat attributes differ (ViceHook.log)",
                     a.group == b.group ? "yours" : "NOT yours", a.brawl == b.brawl ? "yours" : "NOT yours", a.personality == b.personality ? "yours" : "NOT yours",
                     b.maxHealth, a.maxHealth, nf, na);
}
}  // namespace asplayer
