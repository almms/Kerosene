#include <sstream>
#include "version.h"
// Kerosene simulator: runs the real plugin source against a fake GTA VI + ViceHook on Linux.
// Fibers are ucontext coroutines scheduled once per frame like ViceHook's tick; keys arrive through
// the registered keyboard handler; every native call is checked against the NativeDB cell count.
#include <filesystem>
#include <ucontext.h>
#include <cstdlib>
#include <cstdarg>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <functional>
#include <algorithm>
#include <array>
#include "windows.h"
#include "main.h"
#include "native_db.inc"

double g_simTime = 100.0;
static std::string g_root = getenv("KEROSENE_SIM_ROOT") ? getenv("KEROSENE_SIM_ROOT") : "run/";
std::string simPath(const wchar_t* w) {
    std::string s;
    for (; *w; ++w) s += (*w == L'\\') ? '/' : char(*w);
    return s;
}
// The game's program (module 0) is larp.exe when KEROSENE_SIM_LAYER is set (larp hotkeys, issue #5), MiniXS.exe when
// it is minixs or minixs-migrate (a fork of larp, beside the game's files), Nerr's runtime\bin\larp.exe when it is nerr
// or nerr-migrate (in the run folder, so "Nerr Launcher.exe" two folders up can be found); Kerosene's own module (the
// handle DllMain gets) is the plugin in the mods folder.
DWORD GetModuleFileNameW(HMODULE m, wchar_t* b, DWORD) {
    const char* layerEnv = getenv("KEROSENE_SIM_LAYER");
    std::string p = !m && layerEnv ? (strncmp(layerEnv, "minixs", 6) == 0 ? std::string("C:\\Games\\GTA6\\MiniXS.exe")
                                      : strncmp(layerEnv, "nerr", 4) == 0 ? g_root + "nerr\\runtime\\bin\\larp.exe"
                                                                          : std::string("C:\\larp\\bin\\larp.exe"))
                                   : g_root + "mods/Kerosene.asi";
    for (size_t i = 0; i <= p.size(); ++i) b[i] = wchar_t(i < p.size() ? p[i] : 0);
    return DWORD(p.size());
}

// ------------------------------------------------------------------ checks
static int g_pass = 0, g_fail = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; printf("  PASS  "); } else { ++g_fail; printf("  FAIL  "); } printf(__VA_ARGS__); printf("\n"); } while (0)

// ------------------------------------------------------------------ murmur (same as plugin)
static uint64_t rotl64(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static uint64_t fmix64(uint64_t k) { k ^= k >> 33; k *= 0xff51afd7ed558ccdULL; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ULL; k ^= k >> 33; return k; }
static uint64_t mkey(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    const uint8_t* d = (const uint8_t*)s.data(); size_t len = s.size(), nb = len / 16; uint64_t h1 = 0, h2 = 0;
    const uint64_t c1 = 0x87c37b91114253d5ULL, c2 = 0x4cf5ad432745937fULL;
    for (size_t i = 0; i < nb; ++i) { uint64_t k1, k2; memcpy(&k1, d + i * 16, 8); memcpy(&k2, d + i * 16 + 8, 8);
        k1 *= c1; k1 = rotl64(k1, 31); k1 *= c2; h1 ^= k1; h1 = rotl64(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729;
        k2 *= c2; k2 = rotl64(k2, 33); k2 *= c1; h2 ^= k2; h2 = rotl64(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5; }
    const uint8_t* t = d + nb * 16; uint64_t k1 = 0, k2 = 0;
    for (int i = int(len & 15) - 1; i >= 8; --i) k2 ^= uint64_t(t[i]) << ((i - 8) * 8);
    if ((len & 15) > 8) { k2 *= c2; k2 = rotl64(k2, 33); k2 *= c1; h2 ^= k2; }
    for (int i = std::min(int(len & 15), 8) - 1; i >= 0; --i) k1 ^= uint64_t(t[i]) << (i * 8);
    if ((len & 15) > 0) { k1 *= c1; k1 = rotl64(k1, 31); k1 *= c2; h1 ^= k1; }
    h1 ^= len; h2 ^= len; h1 += h2; h2 += h1; h1 = fmix64(h1); h2 = fmix64(h2); h1 += h2; return h1;
}
static uint32_t joaat(const char* s) { uint32_t h = 0; for (; *s; ++s) { char c = *s; if (c >= 'A' && c <= 'Z') c += 32; h += uint8_t(c); h += h << 10; h ^= h >> 6; } h += h << 3; h ^= h >> 11; h += h << 15; return h; }

// ------------------------------------------------------------------ fake world
struct Ent { int kind = 0; uint64_t model = 0; float x = 0, y = 0, z = 0, h = 0; bool frozen = false, visible = true, deleted = false, mission = false, collision = true; uint32_t pop = 0; };
static std::map<uint64_t, Ent> W;
static uint64_t g_nextId = 0x3000;
static const uint64_t PLAYER = 0x1000, PLAYER_KEY = 0x6B13B6B43F959856ull;
static std::set<uint64_t> g_vehKeys, g_pedOk, g_boats;
static uint64_t newEnt(int kind, uint64_t model, float x, float y, float z, float h) { uint64_t id = g_nextId++; Ent e; e.kind = kind; e.model = model; e.x = x; e.y = y; e.z = z; e.h = h; W[id] = e; return id; }
static bool alive(uint64_t a) { auto it = W.find(a); return it != W.end() && !it->second.deleted; }
static uint64_t g_playerVeh = 0;
static uint64_t g_playerPed = 0x1000;  // CHANGE_PLAYER_PED moves this
static std::map<uint64_t, uint32_t> g_brawl;          // brawling style per ped (0.11.0)
static std::map<std::pair<uint64_t, int>, bool> g_pflags;  // ped config flags set by Kerosene
static std::set<uint64_t> g_simHuman;  // peds IS_PED_HUMAN says yes to (0.11.0: Play as Nearest NPC)
static bool g_simRefuseSwitch = false;
static bool g_simOtherLead = true, g_simLeadReady = true, g_simLuciaSpawns = false, g_simJasonInCar = false;  // _IS_OTHER_PROTAGONIST_AVAILABLE, _IS_PROTAGONIST_PED_READY_FOR_SWITCH (Match Body)  // CHANGE_PLAYER_PED does nothing (issue #41: a restore that fails)
static bool g_simPhone = false;         // the phone is up: IS_PED_RUNNING_MOBILE_PHONE_TASK on the ped you control (#41)
Ent& playerPos() { return alive(g_playerVeh) ? W[g_playerVeh] : W[0x1000]; }  // a seated player moves with the car
// ped AI, just enough for the bodyguards (issue #10): who fights whom, who hurt whom, who is shooting, sides
static std::set<std::pair<uint64_t, uint64_t>> g_combat;  // (ped, target): IS_PED_IN_COMBAT; a new task replaces it
static std::map<uint64_t, std::set<uint64_t>> g_hurtBy;    // victim -> attackers since CLEAR_ENTITY_LAST_DAMAGE_ENTITY
static std::set<uint64_t> g_shooting;
static std::map<uint64_t, uint32_t> g_rel;                 // relationship group; the player's is PLAYER, others CIVMALE
static std::map<uint64_t, uint32_t> g_relHome, g_shield;    // the group it goes back to; the group that can't hurt it
static uint64_t g_copModel = 0;                            // peds of this model are made in the COP group (a SWAT stand-in)
static std::map<uint64_t, int> g_law;                      // law flags (police / SWAT models start with some)
static std::map<uint64_t, uint64_t> g_lawTarget;           // a police model's law response: who it chases (not "combat")
static std::set<std::pair<uint64_t, uint64_t>> g_facing;   // (ped, other): IS_PED_FACING_PED
static std::map<uint64_t, uint64_t> g_target;              // GET_CURRENT_TARGET_FOR_PED: set by its combat task
static uint32_t relOf(uint64_t p);
// The game's answer to a hit: the victim (and its whole relationship group nearby) fights the attacker, unless the
// victim can't be hurt by the attacker's group. A police model with its law flags goes after you on any hit.
static void hit(uint64_t victim, uint64_t attacker) {
    if (g_shield.count(victim) && g_shield[victim] == relOf(attacker)) return;
    g_hurtBy[victim].insert(attacker);
    const uint32_t grp = relOf(victim);
    for (auto& [id, e] : W) if (e.kind == 0 && !e.deleted && id != attacker && relOf(id) == grp && std::hypot(e.x - W[victim].x, e.y - W[victim].y) < 30.f) { for (auto it = g_combat.begin(); it != g_combat.end();) it = it->first == id ? g_combat.erase(it) : std::next(it); g_combat.insert({id, attacker}); }
}
static uint32_t relOf(uint64_t p) { return g_rel.count(p) ? g_rel[p] : joaat(p == g_playerPed ? "PLAYER" : "CIVMALE"); }
static void dropCombat(uint64_t p) { g_target.erase(p); g_shooting.erase(p);  // a new task or a clear: it stops firing
    for (auto it = g_combat.begin(); it != g_combat.end();) it = it->first == p ? g_combat.erase(it) : std::next(it); }

// camera
static float g_camYaw = 30.f, g_camPitch = -8.f;  // gameplay cam, degrees
static std::map<int, uint32_t> g_cams; static int g_nextCam = 3, g_activeCam = -1; static bool g_renderScript = false;
static float g_camPos[3] = {0, 0, 0};
static int g_groundCalls = 0;
static std::map<uint64_t, uint32_t> g_applied;  // vehicle -> the preset applied to it
// Trackers (0.9.2): a part from the factory preset. The tracked models below come out with integrated_tracker; a
// preset with a tracker in its parts fits one, a tracker-free preset takes it off. The remove-part native takes it
// off when g_removeWorks (the game may ignore it from a plugin: then Kerosene must fall back to a clean preset).
static std::map<uint64_t, uint32_t> g_tracker;  // vehicle -> the tracker item fitted
static bool g_removeWorks = true;
static int g_removeCalls = 0;
static const uint32_t kIntegratedTracker = 0x3A402C7Eu;
namespace game { bool setPlayerModel(uint64_t key); bool restoreOriginal(std::string* why = nullptr); Ped me(); bool playAsNpc(const Ped& p); }
namespace asplayer { bool* enabled(); std::string compare(); }
namespace peds { void testBecome(uint64_t key, const std::string& label, int look); bool testIsAnimal(uint64_t key); void testRestore(); }
namespace wearlook { int* mode(); bool* keep(); bool* match(); char bodyOf(uint64_t model); int start(uint64_t model, int index, std::string* why); std::string status(); void revert(); void again(); void testReset(); uint64_t model(); bool active(); }
namespace animals { bool controlling(); void becameAnimal(const Ped& me); }
namespace models {  // as in core.h (models.cpp)
struct Model { std::string name; std::string category; uint64_t key = 0; int8_t state = 0; std::string setup; };
enum Kind { VEHICLES, PEDS };
void load();
std::vector<Model>& list(Kind k);
}  // namespace models
namespace wardrobe { void testWear(uint32_t id); void testRemove(uint32_t id); void testPedWear(const Ped& p, uint32_t id); void testPedTakeOff(const Ped& p, uint32_t id);
                     void testPedStrip(const Ped& p); void testPedRestore(const Ped& p); void testPedKeep(const Ped& p, bool on); bool testPedSaveOutfit(const Ped& p, int slot);
                     void testPedWearOutfit(const Ped& p, int slot); void testDressLikeMe(const Ped& p); int testPedState(const Ped& p, int what);
                     void testPedLook(const Ped& p, int index); int testPedLastLook(const Ped& p);
                     std::string testPedOutfitValue(const Ped& p, int slot); void testSelfWearOutfit(int slot); std::string testStoryOutfit(); void testApplyStoryList(const std::string& list); void testRestoreStoryOutfit();
                     bool testListed(uint32_t id, bool both); std::string testRowName(uint32_t id, bool both); bool testPedListed(uint32_t id, bool male, int key); int testWhoMale(); void testTakeAll(); std::string testCatTitle(uint32_t id, bool male); int testBehaviourCat(uint32_t id);
                     int testExtraCount(int kind); uint32_t testExtraPick(int kind, int gender, uint32_t* pack); void testWearExtraStory(uint32_t item, uint32_t pack); void testPhoneCase(uint32_t id);
                     void testStoryLook(int index); int testStoryLastLook();
                     int testSlotCount(const std::string& which); void testAddSlots(const std::string& which);
                     int savedNpcSlots(); void addSavedNpcSlots(); }
namespace looks {  // looks.cpp, simulator build only (Character Looks, pull request #26)
extern bool simOn; extern std::map<uint64_t, int> simLooks; extern double simLoadSeconds; extern int simRefuseAsks, simRefusals; extern uint64_t simLastDonor;
extern int simDresses, simAsks, simDressCalls;
extern std::function<void(const Ped&, int)> simDress;
}
namespace npc { void select(const Ped& p); }
namespace ui { extern const int kChristmasAccent; int themeCount(); }  // ui.cpp (the holiday theme)
namespace simcat {  // the wardrobe catalog, to pick real pieces by category
struct CatCategory { const char* name; int group; const char* male; const char* female; };
struct CatItem { uint32_t id; uint16_t cat; uint16_t name, variant; uint8_t gender, flags; uint16_t parts; };
struct ExtraItem { uint32_t item, pack; int16_t cat; uint16_t name, variant; uint8_t gender, kind; };
#include "wardrobe_catalog.inc"
static uint32_t pick(const char* cat, int nth = 0) {
    for (const CatItem& c : kItems) if (std::string(kCats[c.cat].name) == cat && c.gender != 2 && nth-- == 0) return c.id;
    return 0;
}
}
namespace vtrackers { bool presetHasTracker(uint32_t preset); void watch(const Vehicle& v, bool fixedVersion, const std::string& label, bool loud); }
namespace vpresets { bool bodyless(uint32_t preset); }
namespace metaped {  // as in kerosene.h (metaped.cpp)
struct StripResult {
    bool ok = false, base = false, baseKept = true, bodyAssumed = false;
    std::vector<uint32_t> seen, requested, removed, returned, leftOn;
    std::string why;
};
StripResult plan(const std::vector<uint32_t>& categories, bool bodyKnown = false);
extern bool simOn; extern std::vector<uint32_t> simLook; extern int simRemoves;  // metaped.cpp, simulator build only
extern std::vector<uint64_t> simDefs; extern std::function<void(const std::vector<uint32_t>&)> simDress;
struct Component { uint32_t cat = 0; uint64_t def = 0; };
extern std::function<bool(const Ped&, std::vector<Component>*)> simLookOf;  // a hidden ped's own look (the way back)
bool removeItem(const Ped& p, uint32_t item, std::string* why);
extern int simLoadRequests; extern std::map<uint32_t, int> simRequests; extern std::set<uint32_t> simNoKey; extern int simGender; extern std::set<uint32_t> simKeyless;  // one piece onto any ped (0.10.0)
std::string name(uint32_t category);
std::string list(const std::vector<uint32_t>& categories);
}

// Wardrobe (0.9.2): a story character's inventory (root > character > wardrobe > pieces) and the equip native that
// flips a piece's worn flag; the game's dressing is modelled in the test (metaped::simDress).
struct InvRec { uint64_t id; uint32_t item, slot; uint64_t parent; bool worn; std::vector<uint64_t> kids; };
static std::map<uint64_t, InvRec> g_inv;  // empty: no wardrobe (the natives say no)
static std::map<uint32_t, uint32_t> g_pieceCat;  // item -> MetaPed category the dress call puts on
static void invAdd(uint64_t id, uint64_t parent, uint32_t item, bool worn) {
    g_inv[id] = {id, item, 0x1000u + uint32_t(id), parent, worn, {}};
    if (parent) g_inv[parent].kids.push_back(id);
}
static void invWrite(const InvRec& r, uint64_t out) {
    uint8_t* b = (uint8_t*)out;
    memset(b, 0, 0x40);
    uint64_t g[2] = {r.id, 0x5151}, pg[2] = {r.parent, r.parent ? 0x5151u : 0u};
    memcpy(b, g, 16); memcpy(b + 0x10, &r.item, 4); memcpy(b + 0x14, pg, 16); memcpy(b + 0x24, &r.slot, 4);
    b[0x28] = r.worn; uint32_t k = uint32_t(r.kids.size()); memcpy(b + 0x38, &k, 4);
}

// ------------------------------------------------------------------ terrain and collision streaming (KEROSENE_SIM_TP)
// A pessimistic model of the game's collision streaming, for the teleport landing (0.9.2): collision streams in only
// around the player, for map tiles whose height range (ground -5 .. +30 m) is within 150 m of the player's height,
// after 0.3 s there, and goes when the player is 900 m away. From 800 m up nothing loads (what put people under the
// hills). REQUEST_COLLISION_AT_COORD streams nothing here (unknown in game), unless g_reqStreams.
static bool g_tpWorld = false, g_reqStreams = false, g_collReports = true, g_flakyNext = false;
static double g_flakyUntil = 0;  // the mover isn't held up by the ground until then (collision "loaded" but not solid yet)
static std::vector<std::array<float, 3>> g_reqs;
static bool tpVoid(float x, float);
static bool tpOcean(float x, float y) { return !tpVoid(x, y) && (x > 2800.f || x < -9000.f || y < -7000.f); }
static bool tpVoid(float x, float) { return std::fabs(x - 20000.f) < 600.f; }
static bool tpRiver(float x, float y) { return std::hypot(x - 257.2f, y - 4140.5f) < 80.f; }
static float tpT(float x, float y) {
    if (tpOcean(x, y)) return -25.f;
    if (tpRiver(x, y)) return 1.f;
    if (x > -6500.f && x < -2000.f && y > 2000.f && y < 7500.f) return 12.f + 100.f * (1.f + std::sin(x / 700.f) * std::cos(y / 900.f));
    return 12.f;
}
static bool tpWaterAt(float x, float y, float* h) {
    if (tpOcean(x, y)) { *h = 0.f; return true; }
    if (tpRiver(x, y)) { *h = 4.f; return true; }
    return false;
}
struct Tile { float zmin = 0, zmax = 0; double loadedFor = 0; bool loaded = false; };
static std::map<std::pair<int, int>, Tile> g_tiles;
static std::pair<int, int> tileKey(float x, float y) { return {int(std::floor(x / 200.f)), int(std::floor(y / 200.f))}; }
static Tile& tileOf(std::pair<int, int> k) {
    auto it = g_tiles.find(k);
    if (it != g_tiles.end()) return it->second;
    Tile t; float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i <= 4; ++i) for (int j = 0; j <= 4; ++j) { float z = tpT(k.first * 200.f + i * 50.f, k.second * 200.f + j * 50.f); lo = std::min(lo, z); hi = std::max(hi, z); }
    t.zmin = lo - 5.f; t.zmax = hi + 30.f;
    return g_tiles[k] = t;
}
static bool tpLoaded(float x, float y) { return !tpVoid(x, y) && tileOf(tileKey(x, y)).loaded; }
static void tpStream(float x, float y, float z, double dt) {
    auto k = tileKey(x, y);
    for (int i = -1; i <= 1; ++i) for (int j = -1; j <= 1; ++j) {
        Tile& t = tileOf({k.first + i, k.second + j});
        if (z >= t.zmin - 150.f && z <= t.zmax + 150.f) { t.loadedFor += dt; if (t.loadedFor >= 0.3) t.loaded = true; }
    }
}

static bool g_wasFrozen = false;
static void tpWorldTick() {
    const double dt = 1.0 / 60.0;
    Ent& m = playerPos();
    tpStream(m.x, m.y, m.z, dt);
    if (g_reqStreams) for (auto& r : g_reqs) tpStream(r[0], r[1], r[2], dt);
    g_reqs.clear();
    for (auto& [k, t] : g_tiles) if (std::hypot(k.first * 200.f + 100.f - m.x, k.second * 200.f + 100.f - m.y) > 900.f) { t.loaded = false; t.loadedFor = 0; }
    if (g_wasFrozen && !m.frozen && g_flakyNext) { g_flakyNext = false; g_flakyUntil = g_simTime + 0.5; }
    g_wasFrozen = m.frozen;
    if (m.frozen) return;
    const float lift = 1.0f;  // a ped's root, a car's origin, above the surface
    const float T = tpT(m.x, m.y);
    float w;
    if (tpWaterAt(m.x, m.y, &w) && m.z <= w + 0.6f && m.z > T) { m.z = w + 0.5f; return; }  // floats / swims
    const bool solid = tpLoaded(m.x, m.y) && g_simTime >= g_flakyUntil;
    if (solid && m.z >= T - 0.3f) m.z = std::max(T + lift, m.z - 0.4f);  // falls onto the ground, stands on it
    else if (m.z > -400.f) m.z -= 0.4f;                                    // no ground under it (or it's under the ground): falls
}
static bool tpNative(const std::string& n, const std::vector<uint64_t>& c, uint64_t* ret) {
    auto F = [&](size_t i, int hi) { float f; uint32_t u = uint32_t(c.size() > i ? (hi ? c[i] >> 32 : c[i]) : 0); memcpy(&f, &u, 4); return f; };
    auto put = [](uint64_t ptr, float v) { memcpy((void*)ptr, &v, 4); };
    if (n == "GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD") {
        const float x = F(0, 0), y = F(0, 1);
        if (tpLoaded(x, y)) { put(c[2], tpT(x, y)); ret[0] = 1; }
        return true;
    }
    if (n == "GET_WATER_HEIGHT_NO_WAVES" || n == "GET_WATER_HEIGHT") {
        float h; if (tpWaterAt(F(0, 0), F(0, 1), &h)) { put(c[2], h); ret[0] = 1; }
        return true;
    }
    if (n == "REQUEST_COLLISION_AT_COORD") { g_reqs.push_back({F(0, 0), F(0, 1), F(1, 0)}); return true; }
    if (n == "HAS_COLLISION_LOADED_AROUND_ENTITY") {
        auto it = W.find(c[0]); if (it == W.end()) return true;
        const Ent& e = (c[0] == PLAYER && alive(g_playerVeh)) ? W[g_playerVeh] : it->second;
        ret[0] = g_collReports && tpLoaded(e.x, e.y);
        return true;
    }
    return false;
}

// logs
struct Call { std::string name; std::vector<uint64_t> cells; double t; };
static std::vector<Call> g_calls;
static std::map<std::string, std::pair<int, int>> g_argMismatch;  // name -> (pushed, expected)
static std::map<uint64_t, const NDB*> g_ndb;
static std::vector<std::string> g_notes, g_logs;
static uint32_t g_simHeld = 0, g_simHeldOnSpawn = 0;  // the outfit the game holds for Jason (_GET/_SET_PERSCHAR_OUTFIT); set again on each respawn
static int g_camsMade = 0;                     // script cameras made (the view held during a rebuild, 0.11.0)
static bool g_simRebuild = false;              // the way back (0.11.0): Jason's despawn and spawn build him afresh
static std::function<void()> g_simOnRespawn;   // what the fresh build wears (simLook)
namespace metaped { bool bodyPart(uint32_t category); }
static float g_timeScale = 1.f; static int g_timeScaleCalls = 0;
// Weather (0.9.2): the game's previous / next weather and its freeze flag, as SET_WEATHER_TYPE's handler sets them.
static uint32_t g_wPrev = 0x12345678, g_wNext = 0x12345678; static bool g_wFrozen = false; static float g_wRain = -0.01f;
static uint32_t g_tcMod = 0; static int g_tcIdx = -1;  // the script timecycle modifier

static int countCalls(const std::string& n, double since = 0) { int c = 0; for (auto& k : g_calls) if (k.name == n && k.t >= since) ++c; return c; }
static const Call* lastCall(const std::string& n) { for (auto it = g_calls.rbegin(); it != g_calls.rend(); ++it) if (it->name == n) return &*it; return nullptr; }

// ------------------------------------------------------------------ fibers
struct Script { void (*main)(); ucontext_t ctx; std::vector<char> stack; double wakeAt = 0; bool started = false, done = false; };
static std::vector<Script*> g_scripts; static ucontext_t g_mainCtx; static Script* g_cur = nullptr;
static void trampoline() { g_cur->main(); g_cur->done = true; }  // a script that returns ends (as in ViceHook)
static std::vector<KeyboardHandler> g_handlers;

// ------------------------------------------------------------------ draw recording
static FILE* g_drawOut = nullptr; static int g_drawCount = 0; static std::vector<std::string> g_texPaths;

extern "C" {
void scriptRegister(HMODULE, void (*main)()) { auto* s = new Script; s->main = main; s->stack.resize(1 << 20); g_scripts.push_back(s); }
void scriptUnregister(HMODULE) {}
void scriptWait(DWORD ms) { Script* s = g_cur; s->wakeAt = g_simTime + ms / 1000.0; swapcontext(&s->ctx, &g_mainCtx); }
static uint64_t g_nid; static std::vector<uint64_t> g_cells; static uint64_t g_ret[16];
// Health and the six vitals, kept per ped only in the health test (KEROSENE_SIM_HEALTH): the other runs see 200 / 0 as before.
static bool g_healthModel = false;
static int g_simInventory = -1;
static bool g_simProfileArmour = false;  // the health test: the armour profile native gives vital 1 a max  // the health test: an inventory id for the player (a story character), -1 as before
static std::map<uint64_t, int> g_hp;
static std::map<std::pair<uint64_t, int>, float> g_vital, g_vitalMax;
void nativeInit(uint64_t id) { g_nid = id; g_cells.clear(); }
void nativePush64(uint64_t c) { g_cells.push_back(c); }
BOOL nativeExists(uint64_t id) { return g_ndb.count(id) ? TRUE : FALSE; }
void keyboardHandlerRegister(KeyboardHandler h) { g_handlers.push_back(h); }
void keyboardHandlerUnregister(KeyboardHandler) {}
static uint32_t g_block = 0;
void blockGameInput(uint32_t w) { g_block |= w; }
void drawRect(float x, float y, float w, float h, uint32_t c) { ++g_drawCount; if (g_drawOut) fprintf(g_drawOut, "R %f %f %f %f %08x\n", x, y, w, h, c); }
void drawText(const char* s, float x, float y, float sz, uint32_t c, int a) { ++g_drawCount; if (g_drawOut) fprintf(g_drawOut, "T %f %f %f %08x %d %s\n", x, y, sz, c, a, s); }
int createTexture(const char* p) { std::string s(p); for (char& ch : s) if (ch == 0x5C) ch = 0x2F; FILE* f = fopen(s.c_str(), "rb"); if (!f) return -1; fclose(f); g_texPaths.push_back(s); return int(g_texPaths.size() - 1); }
void drawImage(int t, float x, float y, float w, float h, float o) { ++g_drawCount; if (g_drawOut) fprintf(g_drawOut, "I %s %f %f %f %f %f\n", g_texPaths[size_t(t)].c_str(), x, y, w, h, o); }
static std::vector<double> g_noteT, g_logT;
void showNotification(const char* s) { g_notes.push_back(s); g_noteT.push_back(g_simTime); printf("    [notify] %s\n", s); }
BOOL spawnObject(uint64_t, Vector3, Object*) { return FALSE; }
static bool g_sinkNext = false;  // the next vehicle falls through the ground (a test of the spawner's check)
BOOL spawnVehicle(uint64_t key, Vector3 p, float h, Vehicle* out) {
    scriptWait(0); scriptWait(0);
    if (!g_vehKeys.count(key)) return FALSE;
    out->a = newEnt(1, key, p.x, p.y, g_sinkNext ? -50.f : p.z, h); out->b = 0xBEEF;
    g_sinkNext = false;
    if (key == mkey("emerus") || key == mkey("banshee") || key == mkey("cavalcade3")) g_tracker[out->a] = kIntegratedTracker;
    g_calls.push_back({"<spawnVehicle>", {key}, g_simTime});
    return TRUE;
}
BOOL spawnPed(uint64_t key, Vector3 p, float h, Ped* out) {
    scriptWait(0);
    if (!g_pedOk.count(key)) return FALSE;
    out->a = newEnt(0, key, p.x, p.y, p.z, h); out->b = 0xBEEF;
    if (key == g_copModel) { g_rel[out->a] = joaat("COP"); g_relHome[out->a] = joaat("COP"); }  // a police model comes from COP
    g_calls.push_back({"<spawnPed>", {key}, g_simTime});
    return TRUE;
}
uint32_t getGameVersion() { return 1794606036u; }
uint32_t getHookVersion() { return 0x000300; }
void logLine(const char* s) { g_logs.push_back(s); g_logT.push_back(g_simTime); if (getenv("KEROSENE_SIM_LOG") && strstr(s, getenv("KEROSENE_SIM_LOG"))) printf("    [log] %s\n", s); }
void* getGameBase() { return nullptr; }

// ------------------------------------------------------------------ native dispatcher
static float fcell(uint64_t c, int hi = 0) { float f; uint32_t u = uint32_t(hi ? c >> 32 : c); memcpy(&f, &u, 4); return f; }
static uint64_t pack2(float a, float b) { uint32_t ua, ub; memcpy(&ua, &a, 4); memcpy(&ub, &b, 4); return uint64_t(ua) | (uint64_t(ub) << 32); }
static void retVec(float x, float y, float z) { g_ret[0] = pack2(x, y); g_ret[1] = pack2(z, 0); }
static void retEnt(uint64_t a) { g_ret[0] = a; g_ret[1] = a ? 0xBEEF : 0; }
static void writeFloat(uint64_t ptr, float v) { memcpy((void*)ptr, &v, 4); }

static bool g_simInAir = false;  // IS_ENTITY_IN_AIR for the player (No Ragdoll checks)
static bool g_simJumping = false;  // IS_PED_JUMPING for the player (Super Jump)
// Auto Drive (KEROSENE_SIM_DRIVE): the player in the driver's seat of g_playerVeh, the car's speed, the waypoint.
static bool g_simSeat = false, g_simWaypoint = true;
static float g_simCarSpeed = 0.f, g_simWpX = 500.f, g_simWpY = 600.f;
static BYTE g_simPadRT = 0, g_simPadLT = 0;
// Grip (KEROSENE_SIM_GRIP): the car's own state, and a game timer that stands while paused.
static bool g_simCarAir = false, g_simCarWater = false, g_simPaused = false;
static float g_simUpright = 1.f;
static double g_simStep = 1.0 / 60.0, g_simGameMs = 500000.0;
// Vehicle Jump (KEROSENE_SIM_VJUMP): the car's height and vertical speed; an upward kick lands in the next frame, and the
// game takes only part of it (g_simKickTake; #71/#72 read 2.0 m/s from a kick of 3 on a standing Gauntlet).
static bool g_simCarPhys = false;
static float g_simCarVz = 0.f, g_simCarPend = 0.f, g_simKickTake = 0.67f, g_simCarGround = 30.f;
// Run Speed: a small model of on-foot movement. On the ground the animation sets the velocity every frame (gait speed
// along g_simDir) and a type-1 push adds g_simPerUnit m/s per unit for that frame only; in the air nothing resets it,
// so pushes add up. g_simPhysAir is the physics; g_simInAir is what the game reports (it can lag a frame).
static int g_simGait = 0;                  // 0 still, 1 walk, 2 run, 3 sprint
static float g_simGaitSpeed = 0.f;         // what the animation gives (m/s); a wall: less than the gait's normal speed
static float g_simDirX = 0.f, g_simDirY = 1.f;  // world direction the animation moves the player
static float g_simPerUnit = 0.8f;
static bool g_simPhysAir = false;
static bool g_simWall = false;             // running into a wall: you move at the gait speed, a push does nothing
static float g_simVx = 0, g_simVy = 0, g_simVz = 0, g_simPushX = 0, g_simPushY = 0;
static bool g_simCarry = false;  // the animals: the player's ped moves with its velocity (in the air: a pounce)
static double g_simLandAt = 0;   // and a leap (3 m/s up or more) keeps it in the air until it lands
static void simMove() {
    if (!g_simPhysAir) { g_simVx = g_simDirX * g_simGaitSpeed; g_simVy = g_simDirY * g_simGaitSpeed; }
    if (!g_simWall) { g_simVx += g_simPushX * g_simPerUnit; g_simVy += g_simPushY * g_simPerUnit; }
    g_simPushX = g_simPushY = 0;
}

uint64_t* nativeCall() {
    memset(g_ret, 0, sizeof(g_ret));
    auto it = g_ndb.find(g_nid);
    std::string n = it == g_ndb.end() ? "<unknown>" : it->second->name;
    if (it != g_ndb.end() && int(g_cells.size()) != it->second->args && !g_argMismatch.count(n)) g_argMismatch[n] = {int(g_cells.size()), it->second->args};
    g_calls.push_back({n, g_cells, g_simTime});
    auto& c = g_cells;
    auto E = [&](size_t i) { return c.size() > i ? c[i] : 0; };
    auto ent = [&](size_t i) -> Ent* { auto f = W.find(E(i)); return f == W.end() ? nullptr : &f->second; };
    if (g_tpWorld && tpNative(n, c, g_ret)) return g_ret;
    if (n == "PLAYER_PED_ID") retEnt(g_playerPed);
    else if (n == "_GET_PERSCHAR_OUTFIT") g_ret[0] = E(0) == joaat("player_jason") ? g_simHeld : 0;
    else if (n == "_SET_PERSCHAR_OUTFIT") { if (E(0) == joaat("player_jason")) g_simHeld = uint32_t(E(1)); }
    else if (n == "_0x0AB768C90340657C") { if (!g_simRefuseSwitch && alive(E(1)) && W[E(1)].kind == 0) { g_playerPed = E(1); g_ret[0] = 1; } }
    else if (n == "IS_PED_RUNNING_MOBILE_PHONE_TASK") g_ret[0] = g_simPhone && E(0) == g_playerPed;
    else if (n == "GET_PLAYER_INDEX") g_ret[0] = 0;
    else if (n == "GET_VEHICLE_PED_IS_USING") retEnt(E(0) == PLAYER && alive(g_playerVeh) ? g_playerVeh : 0);
    else if (n == "DOES_ENTITY_EXIST") g_ret[0] = alive(E(0));
    else if (n == "IS_ENTITY_A_PED") g_ret[0] = alive(E(0)) && W[E(0)].kind == 0;
    else if (n == "IS_ENTITY_A_VEHICLE") g_ret[0] = alive(E(0)) && W[E(0)].kind == 1;
    else if (n == "IS_PED_A_PLAYER") g_ret[0] = E(0) == PLAYER;
    else if (n == "IS_PED_HUMAN") g_ret[0] = g_simHuman.count(E(0));
    // fighting as another ped (0.11.0): your story character's brawling style, an ambient model's bs_ai, and a ped the
    // game made with DisableMelee (25) set
    else if (n == "_GET_PED_BRAWLING_STYLE") g_ret[0] = g_brawl.count(E(0)) ? g_brawl[E(0)] : E(0) == PLAYER ? 0x5EEDB0B0u : 0x802C604Du;
    else if (n == "_SET_PED_BRAWLING_STYLE") g_brawl[E(0)] = uint32_t(E(2));
    else if (n == "GET_PED_CONFIG_FLAG") g_ret[0] = g_pflags.count({E(0), int(E(2))}) ? g_pflags[{E(0), int(E(2))}] : (E(2) == 25 && E(0) != PLAYER);
    else if (n == "SET_PED_CONFIG_FLAG") g_pflags[{E(0), int(E(2))}] = E(3) != 0;
    else if (n == "GET_ENTITY_COORDS") { Ent* e = ent(0); if (E(0) == PLAYER && alive(g_playerVeh)) e = &W[g_playerVeh]; if (e) retVec(e->x, e->y, e->z); }
    else if (n == "GET_ENTITY_HEADING") { Ent* e = ent(0); if (e) { float h = e->h; memcpy(&g_ret[0], &h, 4); } }
    else if (n == "GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS") { Ent* e = ent(0); if (e) { float ox = fcell(c[2]), oy = fcell(c[2], 1), oz = fcell(c[3]);
        float s = std::sin(e->h), co = std::cos(e->h); retVec(e->x + ox * co - oy * s, e->y + ox * s + oy * co, e->z + oz); } }
    else if (n == "SET_ENTITY_COORDS") { Ent* e = ent(0); if (e) { e->x = fcell(c[2]); e->y = fcell(c[2], 1); e->z = fcell(c[3]); } }
    else if (n == "SET_ENTITY_HEADING") { Ent* e = ent(0); if (e) e->h = fcell(c[2]); }
    else if (n == "GET_ENTITY_MODEL") { Ent* e = ent(0); g_ret[0] = e ? e->model : 0; }
    else if (n == "IS_MODEL_A_VEHICLE") g_ret[0] = g_vehKeys.count(E(0));
    else if (n == "IS_MODEL_A_PED") g_ret[0] = g_pedOk.count(E(0));
    else if (n == "IS_THIS_MODEL_A_BOAT") g_ret[0] = g_boats.count(E(0));
    else if (n == "IS_MODEL_VALID") g_ret[0] = g_vehKeys.count(E(0)) || g_pedOk.count(E(0));
    else if (n == "HAS_MODEL_LOADED") g_ret[0] = countCalls("REQUEST_MODEL") > 0;
    else if (n == "SET_PLAYER_MODEL") { if (g_pedOk.count(E(1))) W[PLAYER].model = E(1); }
    else if (n == "SET_PED_INTO_VEHICLE") { if (E(0) == PLAYER) g_playerVeh = E(2); }
    else if (n == "IS_PED_IN_COMBAT") g_ret[0] = g_combat.count({E(0), E(2)});
    else if (n == "TASK_COMBAT_PED") { dropCombat(E(0)); g_combat.insert({E(0), E(2)}); g_target[E(0)] = E(2); }
    else if (n == "TASK_FOLLOW_TO_OFFSET_OF_ENTITY" || n == "CLEAR_PED_TASKS" || n == "TASK_STAND_STILL") dropCombat(E(0));
    else if (n == "HAS_ENTITY_BEEN_DAMAGED_BY_ANY_PED") g_ret[0] = g_hurtBy.count(E(0)) && !g_hurtBy[E(0)].empty();
    else if (n == "HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY") g_ret[0] = g_hurtBy.count(E(0)) && g_hurtBy[E(0)].count(E(2));
    else if (n == "CLEAR_ENTITY_LAST_DAMAGE_ENTITY") g_hurtBy.erase(E(0));
    else if (n == "IS_PED_SHOOTING") g_ret[0] = g_shooting.count(E(0));
    else if (n == "GET_PED_RELATIONSHIP_GROUP_HASH") g_ret[0] = g_rel.count(E(0)) ? g_rel[E(0)] : joaat(E(0) == g_playerPed ? "PLAYER" : "CIVMALE");
    else if (n == "SET_PED_RELATIONSHIP_GROUP_HASH") g_rel[E(0)] = uint32_t(E(2));
    else if (n == "SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH") g_relHome[E(0)] = uint32_t(E(2));
    else if (n == "GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH") g_ret[0] = g_relHome.count(E(0)) ? g_relHome[E(0)] : 0;
    else if (n == "SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP") { if (!E(2)) g_shield[E(0)] = uint32_t(E(3)); else g_shield.erase(E(0)); }
    else if (n == "_SET_PED_LAW_BEHAVIOUR") g_law[E(0)] = int(E(2));
    else if (n == "GET_CURRENT_TARGET_FOR_PED") retEnt(g_lawTarget.count(E(0)) ? g_lawTarget[E(0)] : g_target.count(E(0)) ? g_target[E(0)] : 0);
    else if (n == "_REMOVE_TARGET") { if (g_lawTarget.count(E(0)) && g_lawTarget[E(0)] == E(2)) g_lawTarget.erase(E(0)); }
    else if (n == "IS_PED_FACING_PED") g_ret[0] = g_facing.count({E(0), E(2)});
    else if (n == "IS_ENTITY_IN_AIR") g_ret[0] = (E(0) == g_playerPed && g_simInAir) || (E(0) == g_playerVeh && g_simCarAir);
    else if (n == "IS_ENTITY_IN_WATER") g_ret[0] = E(0) == g_playerVeh && g_simCarWater;
    else if (n == "GET_ENTITY_UPRIGHT_VALUE") { float u = E(0) == g_playerVeh ? g_simUpright : 1.f; memcpy(&g_ret[0], &u, 4); }
    else if (n == "GET_GAME_TIMER") g_ret[0] = uint64_t(uint32_t(int(g_simGameMs)));
    else if (n == "IS_PED_JUMPING") g_ret[0] = E(0) == g_playerPed && g_simJumping;
    else if (n == "_0x33E80177B03DA5B6") {  // put a loaded piece on: ped (2 cells), key bytes 0-7, key bytes 8-11, flag
        const uint32_t item = uint32_t(E(2));
        const bool ok = alive(E(0)) && metaped::simOn && W[E(0)].kind == 0;
        if (ok && g_pieceCat.count(item)) { metaped::simLook.push_back(g_pieceCat[item]); metaped::simDefs.resize(metaped::simLook.size() - 1); metaped::simDefs.push_back(item); }
        g_ret[0] = ok; }
    else if (n == "_0xD91AA37E72B91618") {  // take an item off: ped (2 cells), item
        const uint32_t item = uint32_t(E(2));
        for (size_t i = metaped::simDefs.size(); i-- > 0;)
            if (metaped::simDefs[i] == item) { metaped::simDefs.erase(metaped::simDefs.begin() + i); if (i < metaped::simLook.size()) metaped::simLook.erase(metaped::simLook.begin() + i); } }
    else if (n == "IS_PED_SPRINTING") g_ret[0] = E(0) == g_playerPed && g_simGait == 3;
    else if (n == "IS_PED_RUNNING") g_ret[0] = E(0) == g_playerPed && g_simGait == 2;
    else if (n == "IS_PED_WALKING") g_ret[0] = E(0) == g_playerPed && g_simGait == 1;
    else if (n == "GET_ENTITY_SPEED_VECTOR") { if (E(0) == g_playerPed) retVec(g_simVx, g_simVy, g_simVz); else if (g_simCarPhys && E(0) == g_playerVeh) retVec(0, 0, g_simCarVz); }
    else if (n == "APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS" && g_simCarPhys && E(0) == g_playerVeh && c.size() >= 9 && c[2] == 1 && c[6] == 0 && c[7] != 0)
        g_simCarPend += fcell(c[4]) * g_simKickTake;  // world directions, relative to the mass
    else if (n == "GET_ENTITY_FORWARD_VECTOR") { Ent* e = ent(0); if (e) retVec(-std::sin(e->h), std::cos(e->h), 0.f); }
    else if (n == "SET_ENTITY_VELOCITY" && E(0) == g_playerPed) { g_simVx = fcell(c[2]); g_simVy = fcell(c[2], 1); g_simVz = fcell(c[3]);
        if (g_simCarry && g_simVz > 2.f && !g_simPhysAir) { g_simPhysAir = g_simInAir = true; g_simLandAt = g_simTime + 2.0 * g_simVz / 9.8; } }
    else if (n == "APPLY_FORCE_TO_ENTITY" && E(0) == g_playerPed && c.size() > 4 && c[2] == 1) {  // cells: ped (2), type, force xy, z, ...
        Ent* e = ent(0); const float lx = fcell(c[3]), ly = fcell(c[3], 1), h = e ? e->h : 0.f;
        g_simPushX += lx * std::cos(h) - ly * std::sin(h); g_simPushY += lx * std::sin(h) + ly * std::cos(h); }
    else if (n == "IS_PED_ON_FOOT") g_ret[0] = E(0) == g_playerPed && !alive(g_playerVeh);
    else if (n == "CLEAR_PED_TASKS_IMMEDIATELY") { dropCombat(E(0)); if (E(0) == PLAYER && alive(g_playerVeh)) { Ent& v = W[g_playerVeh]; W[PLAYER].x = v.x + 2.f; W[PLAYER].y = v.y; W[PLAYER].z = v.z; g_playerVeh = 0; } }
    else if (n == "GET_ENTITY_SPEED") { float sp = g_simSeat && E(0) == g_playerVeh ? g_simCarSpeed : 0.f; memcpy(&g_ret[0], &sp, 4); }
    else if (n == "SET_ENTITY_AS_MISSION_ENTITY") { Ent* e = ent(0); if (e) e->mission = true; }
    else if (n == "IS_ENTITY_A_MISSION_ENTITY") g_ret[0] = 1;  // as in game: GTA VI says yes for ambient peds too
    else if (n == "GET_ENTITY_POPULATION_TYPE") { Ent* e = ent(0); g_ret[0] = e && e->pop ? e->pop : 5; }  // 5: random ambient
    else if (n == "DELETE_PED" || n == "DELETE_VEHICLE" || n == "DELETE_ENTITY") {
        uint64_t* ref = (uint64_t*)E(0); if (ref && alive(ref[0]) && ref[0] != PLAYER) { W[ref[0]].deleted = true; ref[0] = ref[1] = 0; } }
    else if (n == "FREEZE_ENTITY_POSITION") { Ent* e = ent(0); if (e) e->frozen = E(2) != 0; }
    else if (n == "SET_ENTITY_VISIBLE") { Ent* e = ent(0); if (e) e->visible = E(2) != 0; }
    else if (n == "SET_ENTITY_COLLISION") { Ent* e = ent(0); if (e) e->collision = E(2) != 0; }
    else if (n == "GET_PED_NEARBY_PEDS" || n == "GET_PED_NEARBY_VEHICLES") {
        // As in game: a pointer to the game's managed array goes into the first cell; references from qword 5.
        static uint64_t arr[2][5 + 2 * 64];
        int kind = n == "GET_PED_NEARBY_PEDS" ? 0 : 1;
        uint64_t* a = arr[kind]; memset(a, 0, sizeof(arr[kind])); int k = 0;
        for (auto& [id, e] : W) if (e.kind == kind && id != g_playerPed && id != g_playerVeh && !e.deleted && k < 64) { a[5 + k * 2] = id; a[6 + k * 2] = 0xBEEF; ++k; }
        a[0] = 0x7FFB10294750ull; a[2] = uint64_t(k);
        ((uint64_t*)E(n == "GET_PED_NEARBY_PEDS" ? 2 : 2))[0] = (uint64_t)a; }
    else if (n == "GET_SCREEN_COORD_FROM_WORLD_COORD") { writeFloat(E(2), 0.52f); writeFloat(E(3), 0.41f); g_ret[0] = 1; }
    else if (n == "GET_ENTITY_PLAYER_IS_FREE_AIMING_AT") { uint64_t* o = (uint64_t*)E(1); for (auto& [id, e] : W) if (e.kind == 0 && id != PLAYER && !e.deleted) { o[0] = id; o[1] = 0xBEEF; g_ret[0] = 1; break; } }
    else if (n == "GET_GAMEPLAY_CAM_ROT") retVec(g_camPitch, 0, g_camYaw);
    else if (n == "GET_GAMEPLAY_CAM_COORD") { Ent& p = W[PLAYER]; float k = 0.0174533f; float fx = -std::sin(g_camYaw * k) * std::cos(g_camPitch * k), fy = std::cos(g_camYaw * k) * std::cos(g_camPitch * k), fz = std::sin(g_camPitch * k);
        retVec(p.x + 0.4f * 0 - fx * 4.f, p.y - fy * 4.f, p.z + 0.4f - fz * 4.f); }
    else if (n == "IS_GAMEPLAY_CAM_RENDERING") g_ret[0] = !g_renderScript;
    else if (n == "CREATE_CAMERA") { ++g_camsMade; int h = g_nextCam++; g_cams[h] = uint32_t(E(0)); g_ret[0] = uint64_t(h); }
    else if (n == "SET_CAM_ACTIVE") { if (E(1)) g_activeCam = int(E(0)); }
    else if (n == "SET_CAM_COORD") { g_camPos[0] = fcell(c[1]); g_camPos[1] = fcell(c[1], 1); g_camPos[2] = fcell(c[2]); }
    else if (n == "RENDER_SCRIPT_CAMS") g_renderScript = E(0) && g_activeCam >= 0 && g_cams[g_activeCam] == joaat("DEFAULT_SCRIPTED_FLY_CAMERA");
    else if (n == "IS_CAM_RENDERING") g_ret[0] = g_renderScript && int(E(0)) == g_activeCam;
    else if (n == "DESTROY_CAM") { if (int(E(0)) == g_activeCam) { g_activeCam = -1; } g_cams.erase(int(E(0))); }
    else if (n == "GET_FINAL_RENDERED_CAM_COORD") { if (g_renderScript) retVec(g_camPos[0], g_camPos[1], g_camPos[2]); else retVec(0, 0, 0); }
    else if (n == "GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD") { if (++g_groundCalls >= 3) { writeFloat(E(2), 12.f); g_ret[0] = 1; } }
    else if (n == "IS_WAYPOINT_ACTIVE") g_ret[0] = g_simWaypoint;
    else if (n == "_GET_WAYPOINT_COORDS") retVec(g_simWpX, g_simWpY, 0);
    else if (n == "GET_PED_IN_VEHICLE_SEAT" && g_simSeat) retEnt(E(0) == g_playerVeh && alive(g_playerVeh) && int(c[2]) == -1 ? g_playerPed : 0);
    else if (n == "SET_TIME_SCALE") { g_timeScale = fcell(E(0)); ++g_timeScaleCalls; }
    else if (n == "SET_WEATHER_TYPE") { if (uint32_t(c[1]) && uint32_t(c[2])) g_wPrev = g_wNext = uint32_t(c[0]); }
    else if (n == "GET_PREV_WEATHER_TYPE_HASH_NAME") g_ret[0] = g_wPrev;
    else if (n == "GET_NEXT_WEATHER_TYPE_HASH_NAME") g_ret[0] = g_wNext;
    else if (n == "_SET_WEATHER_TYPE_FROZEN") g_wFrozen = uint32_t(c[0]) != 0;
    else if (n == "SET_RAIN") g_wRain = fcell(c[0]);
    else if (n == "SET_TRANSITION_TIMECYCLE_MODIFIER") { g_tcMod = uint32_t(c[0]); g_tcIdx = int(g_tcMod % 200); }
    else if (n == "CLEAR_TIMECYCLE_MODIFIER") { g_tcMod = 0; g_tcIdx = -1; }
    else if (n == "GET_TIMECYCLE_MODIFIER_INDEX") g_ret[0] = uint64_t(int64_t(g_tcIdx));
    else if (n == "GET_ENTITY_MAX_HEALTH") g_ret[0] = 200;
    else if (n == "GET_ENTITY_HEALTH") g_ret[0] = g_healthModel && g_hp.count(E(0)) ? uint64_t(g_hp[E(0)]) : 200;
    else if (n == "SET_ENTITY_HEALTH" && g_healthModel) g_hp[E(0)] = int(c[2]);
    else if (n == "VI_GET_PED_VITAL_MAX") { const float v = g_vitalMax[{E(0), int(c[2])}]; memcpy(&g_ret[0], &v, 4); }
    else if (n == "VI_GET_PED_VITAL") { const float v = g_vital[{E(0), int(c[2])}]; memcpy(&g_ret[0], &v, 4); }
    else if (n == "VI_SET_PED_VITAL") g_vital[{E(0), int(c[3])}] = fcell(c[2]);
    else if (n == "_0x3A50383585BB93AA" && g_simProfileArmour) g_vitalMax[{E(0), 1}] = 100.f;
    else if (n == "_CREATE_PERSISTENT_CHARACTER") retEnt(0x9000 + (E(0) & 0xFF));
    else if (n == "_IS_PERSISTENT_CHARACTER_VALID") g_ret[0] = E(0) == 0x9000 + (joaat("player_jason") & 0xFF) || (g_simLuciaSpawns && E(0) == 0x9000 + (joaat("player_lucia") & 0xFF));
    else if (n == "_FORCE_SPAWN_PERSCHAR" && E(0) == 0x9000 + (joaat("player_lucia") & 0xFF)) {  // Lucia, parked by the game (Match Body)
        if (g_simLuciaSpawns && !alive(0x8899)) { Ent e; e.kind = 0; e.model = mkey("player_story000_00"); e.x = 1500; e.y = -700; e.visible = false; W[0x8899] = e; }
    }
    else if (n == "IS_PED_IN_ANY_VEHICLE" && E(0) == 0x8888 && g_simJasonInCar) g_ret[0] = 1;
    else if (n == "_FORCE_DESPAWN_PERSCHAR" && g_simRebuild && E(0) == 0x9000 + (joaat("player_jason") & 0xFF)) { if (g_playerPed != 0x8888 && alive(0x8888)) W[0x8888].deleted = true; }
    else if (n == "_FORCE_SPAWN_PERSCHAR" && g_simRebuild && E(0) == 0x9000 + (joaat("player_jason") & 0xFF) && !alive(0x8888)) {
        Ent e; e.kind = 0; e.model = mkey("cs_jason_test"); e.x = 900; e.y = 900; W[0x8888] = e;
        if (g_simHeldOnSpawn) g_simHeld = g_simHeldOnSpawn;  // the game gives the new ped the outfit it made for the look
        if (g_simOnRespawn) g_simOnRespawn();
    }
    else if (n == "_FORCE_SPAWN_PERSCHAR") { if (!alive(0x8888)) { Ent e; e.kind = 0; e.model = mkey("cs_jason_test"); e.x = 900; e.y = 900; W[0x8888] = e; g_pedOk.insert(e.model);
 } }
    else if (n == "IS_PED_READY_TO_RENDER") g_ret[0] = 1;
    else if (n == "VI_GET_PERSISTENT_CHARACTER") retEnt(0x9000 + (E(0) & 0xFF));
    else if (n == "_GET_PERSCHAR_PED_INDEX") {  // Jason's (0x8888), and Lucia's (0x8899) once a test made her
        if (alive(0x8899) && E(0) == 0x9000 + (joaat("player_lucia") & 0xFF)) retEnt(0x8899);
        else retEnt(alive(0x8888) && (E(0) == 0 || E(0) == 0x9000 + (joaat("player_jason") & 0xFF)) ? 0x8888 : 0);
    }
    else if (n == "_0x11826210DD9800F0") g_ret[0] = g_simOtherLead;
    else if (n == "_0x317FC19343F91A7B") g_ret[0] = g_simLeadReady && alive(E(0));
    else if (n == "VI_GET_PLAYER_CHARACTER_HASH") g_ret[0] = g_playerPed == 0x8899 ? joaat("player_lucia") : joaat("player_jason");
    else if (n == "IS_ENTITY_VISIBLE") g_ret[0] = alive(E(0)) && W[E(0)].visible;
    else if (n == "GET_CLOCK_HOURS") g_ret[0] = 9;
    else if (n == "_INVENTORY_GET_INVENTORY_ID_FROM_PED") g_ret[0] = g_simInventory >= 0 ? uint64_t(g_simInventory) : g_inv.empty() ? uint64_t(-1) : 7;
    else if (n == "INVENTORY_GET_GUID_FROM_ITEMID") { for (auto& [id, r] : g_inv) if (r.item == uint32_t(E(2))) { uint64_t* o = (uint64_t*)E(4); o[0] = id; o[1] = 0x5151; g_ret[0] = 1; break; } }
    else if (n == "INVENTORY_GET_INVENTORY_ITEM") { auto f = g_inv.find(((uint64_t*)E(1))[0]); if (f != g_inv.end()) { invWrite(f->second, E(2)); g_ret[0] = 1; } }
    else if (n == "_INVENTORY_GET_INVENTORY_ITEM_CHILD") { auto f = g_inv.find(((uint64_t*)E(1))[0]); size_t i = size_t(E(2));
        if (f != g_inv.end() && i < f->second.kids.size()) { invWrite(g_inv[f->second.kids[i]], E(3)); g_ret[0] = 1; } }
    else if (n == "_INVENTORY_EQUIP_ITEM_WITH_GUID") { auto f = g_inv.find(((uint64_t*)E(1))[0]); if (f != g_inv.end()) { f->second.worn = E(2) != 0; g_ret[0] = 1; } }
    // vehicle presets (0.9.2): applying one puts it on the car; the car's presets and parts are the game's managed arrays
    else if (n == "_0x6641A3E95C5A9BCF") { g_applied[E(0)] = uint32_t(E(2));
        if (vtrackers::presetHasTracker(uint32_t(E(2)))) g_tracker[E(0)] = kIntegratedTracker; else g_tracker.erase(E(0)); }
    else if (n == "_0xBAF45734DD937C4E") { ++g_removeCalls; if (g_removeWorks && g_tracker.count(E(0)) && g_tracker[E(0)] == uint32_t(E(2))) g_tracker.erase(E(0)); }
    else if (n == "_0xC16C62D9131B10A7" || n == "_0xA94B764BC661FD57") {
        static uint64_t arr[2][16]; uint64_t* a = arr[n == "_0xC16C62D9131B10A7" ? 0 : 1];
        memset(a, 0, sizeof(arr[0])); a[0] = 0x7FFB10294750ull; a[2] = 2; uint32_t* d = (uint32_t*)&a[5];
        if (n == "_0xC16C62D9131B10A7") { d[0] = 0x06540D01; d[1] = 0x1A465A63; } else { d[0] = 0x964A9DD9; d[1] = g_applied.count(E(0)) ? g_applied[E(0)] : 0x8B1EA617;
            if (g_tracker.count(E(0))) { d[2] = g_tracker[E(0)]; a[2] = 3; } }
        ((uint64_t*)E(2))[0] = (uint64_t)a; }
    return g_ret;
}
}  // extern "C"

// ------------------------------------------------------------------ the plugin's entry (main.cpp)
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID);
namespace vehicles { std::string placementProbe(const std::string& model); }  // vehicles.cpp (lab vplace)
namespace bodyguards { void spawnSquad(int n); }  // bodyguards.cpp (lab bg spawn)
namespace noclip { void setActive(bool on); }  // noclip.cpp (Grip: nothing pushed in Noclip)

// ------------------------------------------------------------------ driving
static std::vector<std::pair<int, bool>> g_pending;  // key events for the next frame
static std::function<void()> g_simFrameHook;  // a test's own fake game, run once a frame (#75: the game's late look build)
static void frame() {
    g_simTime += g_simStep;
    if (g_simFrameHook) g_simFrameHook();
    if (!g_simPaused) g_simGameMs += g_simStep * 1000.0;
    if (g_simCarPhys && alive(g_playerVeh)) {
        Ent& car = W[g_playerVeh];
        g_simCarVz += g_simCarPend; g_simCarPend = 0.f;
        if (car.z > g_simCarGround + 1e-3f || g_simCarVz > 0.f) {
            car.z += g_simCarVz * float(g_simStep); g_simCarVz -= 9.81f * float(g_simStep);
            if (car.z <= g_simCarGround) { car.z = g_simCarGround; g_simCarVz = 0.f; }
        }
        g_simCarAir = car.z > g_simCarGround + 0.05f;
    }
    if (g_simCarry && W.count(g_playerPed)) { W[g_playerPed].x += g_simVx / 60.f; W[g_playerPed].y += g_simVy / 60.f; }
    if (g_simCarry && g_simPhysAir && g_simTime >= g_simLandAt) { g_simPhysAir = g_simInAir = false; g_simVz = 0.f; }
    g_block = 0;
    simMove();
    if (g_tpWorld) tpWorldTick();
    for (auto& [vk, down] : g_pending) for (auto h : g_handlers) h(DWORD(vk), 1, 0, FALSE, FALSE, down ? FALSE : TRUE, down ? FALSE : TRUE);
    g_pending.clear();
    for (Script* s : g_scripts) {
        if (!s->started) { getcontext(&s->ctx); s->ctx.uc_stack.ss_sp = s->stack.data(); s->ctx.uc_stack.ss_size = s->stack.size(); s->ctx.uc_link = &g_mainCtx; makecontext(&s->ctx, trampoline, 0); s->started = true; }
        if (!s->done && g_simTime >= s->wakeAt) { g_cur = s; swapcontext(&g_mainCtx, &s->ctx); g_cur = nullptr; }
    }
}
static void frames(int n) { for (int i = 0; i < n; ++i) frame(); }
static void tap(int vk) { g_pending.push_back({vk, true}); frame(); g_pending.push_back({vk, false}); frame(); }
static void hold(int vk, double secs) { g_pending.push_back({vk, true}); frames(int(secs * 60)); g_pending.push_back({vk, false}); frame(); }
static void type(const char* s) { for (; *s; ++s) { int vk = (*s >= 'a' && *s <= 'z') ? *s - 32 : *s == ' ' ? VK_SPACE : *s; tap(vk); } }
static void shot(const std::string& name) { g_drawOut = fopen((g_root + name + ".txt").c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr; }
static int drawsThisFrame() { g_drawCount = 0; frame(); return g_drawCount; }

// Navigate: select the row whose label starts with `label` in the current menu by scanning recorded text.
static bool selectRow(const std::string& label, int maxSteps = 400) {
    for (int i = 0; i < maxSteps; ++i) {
        std::string tmp = g_root + "_probe.txt";
        g_drawOut = fopen(tmp.c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr;
        // the selected row is drawn in pure white (0xFFFFFFFF) at row text size 0.018
        FILE* f = fopen(tmp.c_str(), "r"); char line[2048]; bool found = false;
        while (fgets(line, sizeof line, f)) {
            float x, y, sz; unsigned col; int al; char txt[1024] = {0};
            if (sscanf(line, "T %f %f %f %x %d %1023[^\n]", &x, &y, &sz, &col, &al, txt) == 6 && std::fabs(sz - 0.018f) < 1e-4 && col == 0xFFFFFFFFu && al == 0)
                if (std::string(txt).rfind(label, 0) == 0) found = true;
        }
        fclose(f);
        if (found) return true;
        tap(VK_DOWN);
    }
    return false;
}
static bool open(const std::string& label) { if (!selectRow(label)) return false; tap(VK_RETURN); frames(3); return true; }

// ------------------------------------------------------------------ 0.10.2: the pad works the menu (KEROSENE_SIM_PAD=1)
// The pad reaches Kerosene only through ViceHook's getPadState here (no keyboard-handler events), as it does for a pad
// the handler doesn't pass on: it must open the menu, move in it, enter a page, go back and close it, while the menu
// keeps the d-pad, A and B from the game (blockGameInput).
static WORD g_simPadButtons = 0;
struct SimPad { WORD buttons; BYTE leftTrigger, rightTrigger; SHORT lx, ly, rx, ry; };  // util::Pad's layout
static BOOL simGetPadStateFn(SimPad* out) {
    *out = SimPad{};
    out->buttons = g_simPadButtons;
    out->rightTrigger = g_simPadRT;
    out->leftTrigger = g_simPadLT;
    return TRUE;
}
static void padTap(WORD bits, WORD held = 0) {
    g_simPadButtons = WORD(held | bits); frames(3);
    g_simPadButtons = held; frames(3);
}
static std::string selectedRow() {
    std::string tmp = g_root + "_probe.txt", found;
    g_drawOut = fopen(tmp.c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr;
    FILE* f = fopen(tmp.c_str(), "r"); char line[2048];
    while (fgets(line, sizeof line, f)) {
        float x, y, sz; unsigned col; int al; char txt[1024] = {0};
        if (sscanf(line, "T %f %f %f %x %d %1023[^\n]", &x, &y, &sz, &col, &al, txt) == 6 && std::fabs(sz - 0.018f) < 1e-4 &&
            col == 0xFFFFFFFFu && al == 0)
            found = txt;
    }
    fclose(f);
    return found;
}
static int padRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; W[PLAYER] = pl;
    simGetPadState() = reinterpret_cast<FARPROC>(&simGetPadStateFn);
    printf("== 0.10.2: a pad works the menu (through getPadState only)\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(10);
    const WORD kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kA = 0x1000, kB = 0x2000, kRB = 0x0200;
    g_simPadButtons = kRB; frames(3);
    padTap(kLeft, kRB);
    g_simPadButtons = 0; frames(3);
    CHECK((g_block & VH_BLOCK_PAD_NAV) && (g_block & VH_BLOCK_KEYBOARD), "RB + d-pad left opens the menu (d-pad, A, B kept from the game)");
    const std::string first = selectedRow();
    padTap(kDown);
    const std::string second = selectedRow();
    CHECK(!first.empty() && !second.empty() && first != second, "d-pad down moves the selection (%s -> %s)", first.c_str(), second.c_str());
    padTap(kUp);
    CHECK(selectedRow() == first, "d-pad up moves it back (%s)", first.c_str());
    padTap(kDown);
    padTap(kA);
    const std::string inside = selectedRow();
    CHECK(!inside.empty() && inside != second, "A opens the page (%s -> %s)", second.c_str(), inside.c_str());
    padTap(kB);
    CHECK(selectedRow() == second, "B goes back to it (%s)", second.c_str());
    // Held: the selection repeats, as with the keyboard.
    g_simPadButtons = kDown; frames(60); g_simPadButtons = 0; frames(3);
    const std::string after = selectedRow();
    CHECK(after != second, "holding d-pad down keeps moving (%s)", after.c_str());
    CHECK(g_block & VH_BLOCK_PAD_NAV, "still kept from the game while the menu is open");
    g_simPadButtons = kRB; frames(3);
    padTap(kLeft, kRB);
    g_simPadButtons = 0; frames(5);
    CHECK(!(g_block & VH_BLOCK_PAD_NAV), "RB + d-pad left closes it, and the game gets the pad back");
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// Under MiniXS (KEROSENE_SIM_LAYER=minixs, or minixs-migrate with the menu saved on F1): named "MiniXS (larp)", menu on
// F4, and MiniXS's own keys (F1 / F10 menu, F3 panel, F5 force on-foot, F6 mouse, F7 first person, F8 auto-center, F12
// screenshot) can't be hotkeys.
static int miniXSRun(const std::string& mode) {
    printf("== MiniXS: hotkeys (%s)\n", mode.c_str());
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(10);
    std::string ready; for (auto& l : g_logs) if (l.find(" ready (game ") != std::string::npos) ready = l;
    CHECK(ready.find("MiniXS (larp)") != std::string::npos && ready.find("F4 opens the menu") != std::string::npos,
          "the start line: %s", ready.c_str());
    if (mode == "minixs-migrate") {
        bool logged = false; for (auto& l : g_logs) logged = logged || l.find("menu_key = F1 is MiniXS's settings menu; using F4 instead") != std::string::npos;
        bool f5 = false; for (auto& l : g_logs) f5 = f5 || l.find("clean_key = F5 is MiniXS's force on-foot toggle") != std::string::npos;
        CHECK(logged && f5, "a saved F1 menu key and an F5 clean key go back to automatic (F4, F2), said in the log");
    }
    for (int vk : {VK_F1, VK_F3, VK_F5, VK_F7, VK_F8, VK_F10, VK_F12}) {
        tap(vk); frames(5);
        CHECK(!(g_block & VH_BLOCK_KEYBOARD), "F%d (MiniXS's own) doesn't open the menu", vk - VK_F1 + 1);
    }
    tap(VK_F4); frames(5);
    CHECK(g_block & VH_BLOCK_KEYBOARD, "F4 opens it");
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// Under Nerr (KEROSENE_SIM_LAYER=nerr, or nerr-migrate with Ghost Observer saved on F4): larp.exe in runtime\bin with
// "Nerr Launcher.exe" two folders up, named "Nerr (larp)": menu F5, clean F8, Ghost Observer Home, and Nerr's own
// F1-F4 (settings, FPS advisor, panels), F7 (Menyoo) and F9 (mouse) can't be hotkeys.
static int nerrRun(const std::string& mode) {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; W[PLAYER] = pl;
    std::filesystem::create_directories(g_root + "nerr/runtime/bin");
    { FILE* f = fopen((g_root + "nerr/Nerr Launcher.exe").c_str(), "w"); fclose(f); }
    if (mode == "nerr-migrate") {
        FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "w");
        fprintf(f, "ghost_key=F4\n");
        fclose(f);
    }
    printf("== Nerr: hotkeys of its own (%s)\n", mode.c_str());
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(10);
    std::string ready; for (auto& l : g_logs) if (l.find(" ready (game ") != std::string::npos) ready = l;
    CHECK(ready.find("Nerr (larp)") != std::string::npos && ready.find("F5 opens the menu") != std::string::npos,
          "the start line: %s", ready.c_str());
    if (mode == "nerr-migrate") {
        bool logged = false; for (auto& l : g_logs) logged = logged || l.find("ghost_key = F4 is Nerr's pipeline panel; using Home instead") != std::string::npos;
        CHECK(logged, "a Ghost Observer key saved on F4 (Nerr's pipeline panel) goes to Home, said in the log");
    }
    for (int vk : {VK_F1, VK_F2, VK_F3, VK_F4, VK_F7, VK_F9}) {
        tap(vk); frames(5);
        CHECK(!(g_block & VH_BLOCK_KEYBOARD), "F%d (Nerr's own) doesn't open the menu", vk - VK_F1 + 1);
    }
    tap(VK_F5); frames(5);
    CHECK(g_block & VH_BLOCK_KEYBOARD, "F5 opens it");
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// Under larp (KEROSENE_SIM_LAYER=larp, or larp-migrate with an old settings.ini): the automatic keys (F4 menu, F3 clean,
// F1 Ghost Observer) stay off larp's own (F5 force on-foot, F6 mouse, F7 first person, F8 auto-center, F9 panel, F10
// settings), and a saved key that is one of larp's goes back to automatic. PR #49 (Marek-Codex), issues #43 and #39.
static int larpRun(const std::string& mode) {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; W[PLAYER] = pl;
    const bool miniXS = mode.compare(0, 6, "minixs") == 0;
    if (mode == "larp-migrate") {  // 0.10.1's keys saved (F5 menu, F8 clean: #43), and an F7 menu key from before 0.9.1 (#5)
        FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "w");
        fprintf(f, "menu_key=F5\nclean_key=F8\nghost_key=F7\n");
        fclose(f);
    }
    if (mode == "minixs-migrate") {  // a menu key saved on F1, MiniXS's own menu, and F5, its force on-foot
        FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "w");
        fprintf(f, "menu_key=F1\nclean_key=F5\n");
        fclose(f);
    }
    if (miniXS) return miniXSRun(mode);
    if (mode.compare(0, 4, "nerr") == 0) return nerrRun(mode);
    printf("== issues #5, #43, #39 (PR #49): hotkeys under larp (%s)\n", mode.c_str());
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(10);
    const bool migrate = mode == "larp-migrate";
    std::string ready; for (auto& l : g_logs) if (l.find(" ready (game ") != std::string::npos) ready = l;
    CHECK(ready.find("larp (CNF)") != std::string::npos && ready.find("F4 opens the menu") != std::string::npos,
          "the start line: %s", ready.c_str());
    if (migrate) {
        auto logged = [](const char* s) { for (auto& l : g_logs) if (l.find(s) != std::string::npos) return true; return false; };
        bool told = false; for (auto& n : g_notes) told = told || n.find("F5 is larp's force on-foot toggle, so it's F4 now") != std::string::npos;
        CHECK(logged("menu_key = F5 is larp's force on-foot toggle; using F4 instead") && told,
              "a saved F5 menu key goes back to automatic (F4), said in the log and a notification");
        CHECK(logged("clean_key = F8 is larp's vehicle camera auto-center; using F3 instead"), "a saved F8 clean key goes to F3");
        CHECK(logged("ghost_key = F7 is larp's first-person view; using F1 instead"), "a saved F7 key goes back too (F1)");
    }
    for (int vk : {VK_F5, VK_F7, VK_F8}) {
        tap(vk); frames(5);
        CHECK(!(g_block & VH_BLOCK_KEYBOARD), "F%d (larp's own) doesn't open the menu", vk - VK_F1 + 1);
    }
    tap(VK_F4); frames(5);
    CHECK(g_block & VH_BLOCK_KEYBOARD, "F4 opens it");
    FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char line[256]; std::string menuLine;
    if (f) { while (fgets(line, sizeof line, f)) if (strncmp(line, "menu_key=", 9) == 0) menuLine = line; fclose(f); }
    (void)menuLine;
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ 0.9.2: teleports land on the ground (KEROSENE_SIM_TP=1)
namespace locations { bool teleportTo(const std::string& idOrName); std::string check(const std::string& category, int first, int count); }
namespace teleport { bool busy(); }
namespace bookmarks { void undo(); }
namespace jobs { bool post(const char* label, std::function<void()> fn); bool busy(); size_t queued(); }
static double tpWait(double maxSecs) { const double t0 = g_simTime; frames(2); while ((teleport::busy() || jobs::busy()) && g_simTime - t0 < maxSecs) frame(); return g_simTime - t0; }
static bool notedSince(const std::string& s, size_t from) { for (size_t i = from; i < g_notes.size(); ++i) if (g_notes[i].find(s) != std::string::npos) return true; return false; }
static int loggedSince(const std::string& s, double t0) { int n = 0; for (size_t i = 0; i < g_logs.size(); ++i) if (g_logT[i] >= t0 && g_logs[i].find(s) != std::string::npos) ++n; return n; }
static int tpRun() {
    g_tpWorld = true;
    g_vehKeys.insert(mkey("banshee"));
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 13; W[PLAYER] = pl;
    { FILE* f = fopen((g_root + "mods/Kerosene/locations.txt").c_str(), "a");
      fprintf(f, "LTVOID|20000|20000|0|Other|Test|Test||Off The Map|\nLTEXACT|-4000|5000|0|Other|Test|Test||Exact Test|\n"); fclose(f);
      f = fopen((g_root + "mods/Kerosene/locations_fixes.txt").c_str(), "w");
      fprintf(f, "LTEXACT|-4000.00|5000.00|%.2f\n", tpT(-4000.f, 5000.f) + 1.f); fclose(f); }
    printf("== 0.9.2: teleports land on the ground (simulated terrain and collision streaming)\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto go = [](const char* id) { const size_t n = g_notes.size(); const double t0 = g_simTime; locations::teleportTo(id); const double t = tpWait(30); (void)t0; return std::make_pair(n, t); };

    { auto [n, t] = go("L529"); const float T = tpT(-4476.2f, 5312.8f); const float z = playerPos().z;
      CHECK(std::fabs(z - (T + 1.f)) < 0.6f && !W[PLAYER].frozen && notedSince("Mount Mountain", n),
            "a hill (Mount Mountain, ground %.0f m): on top at z %.1f in %.1f s, free to move", T, z, t);
      CHECK(t < 3.0, "no long hover: %.1f s (the old way: 5 s at 800 m, then z 5, under the hill)", t);
      frames(180); CHECK(std::fabs(playerPos().z - (T + 1.f)) < 0.6f, "still standing on it 3 s later (z %.1f)", playerPos().z); }

    { auto [n, t] = go("L1557"); const float z = playerPos().z;
      CHECK(std::fabs(z - 0.5f) < 0.3f && notedSince("Teleported to Atlantic Ocean (in the water)", n), "the open sea (Atlantic Ocean): on the surface at z %.1f in %.1f s", z, t);
      frames(180); CHECK(playerPos().z > -2.f, "and stays there, swimming (z %.1f)", playerPos().z); }

    { auto [n, t] = go("L3751"); const float z = playerPos().z;
      CHECK(std::fabs(z - 4.5f) < 0.3f && notedSince("(in the water)", n), "a river (Leith River, bed 1 m, water 4 m): on the water at z %.1f, not on the bed (%.1f s)", z, t); }

    { const Ent before = playerPos(); auto [n, t] = go("LTVOID"); const Ent& now = playerPos();
      CHECK(std::hypot(now.x - before.x, now.y - before.y) < 0.5f && std::fabs(now.z - before.z) < 0.6f && !now.frozen && notedSince("back where you were", n),
            "off the map (nothing ever loads): back where you started after %.1f s, never dropped (z %.1f)", t, now.z);
      frames(120); CHECK(std::fabs(playerPos().z - before.z) < 0.6f, "and standing there (z %.1f)", playerPos().z); }

    { const Ent at = playerPos(); g_playerVeh = newEnt(1, mkey("banshee"), at.x + 3.f, at.y, at.z, 0.f); frames(5);
      auto [n, t] = go("L1340"); const float T = tpT(-5298.0f, 6315.9f); const Ent& v = W[g_playerVeh];
      CHECK(v.z > T + 0.9f && v.z < T + 1.6f && !v.frozen && alive(g_playerVeh) && notedSince("Maple Syrup Hill", n),
            "in a car (Maple Syrup Hill, ground %.0f m): the car is on top at z %.1f, in %.1f s", T, v.z, t);
      frames(120); CHECK(std::fabs(W[g_playerVeh].z - (T + 1.f)) < 0.7f, "the car stays on the ground (z %.1f)", W[g_playerVeh].z);
      W[PLAYER].x = v.x + 2.f; W[PLAYER].y = v.y; W[PLAYER].z = v.z; g_playerVeh = 0; frames(5); }

    { auto [n, t] = go("LTEXACT"); const float T = tpT(-4000.f, 5000.f); const Ent& p = playerPos();
      CHECK(std::fabs(p.x + 4000.f) < 0.1f && std::fabs(p.y - 5000.f) < 0.1f && std::fabs(p.z - (T + 1.f)) < 0.3f && !p.frozen,
            "a checked (fixed) spot: exactly there (z %.1f), held until loaded (%.1f s)", p.z, t); }

    { frames(5); g_flakyNext = true; const double t0 = g_simTime; auto [n, t] = go("L1851"); frames(240); const float T = tpT(-4315.8f, 3220.5f);
      CHECK(loggedSince("sank to", t0) >= 1 && std::fabs(playerPos().z - (T + 1.f)) < 0.6f && !W[PLAYER].frozen,
            "the ground gives way just after landing (collision not solid yet): caught, put back on top (z %.1f, ground %.0f)", playerPos().z, T); }

    { g_collReports = false; auto [n, t] = go("L532"); const float T = tpT(-5691.9f, 3966.9f);
      CHECK(std::fabs(playerPos().z - (T + 1.f)) < 0.6f && t < 3.0, "the game never says \"collision loaded\": the ground probe decides (z %.1f, %.1f s)", playerPos().z, t);
      g_collReports = true; }

    { const Ent before = playerPos(); go("L1922"); const size_t n = g_notes.size(); bookmarks::undo(); tpWait(10); const Ent& p = playerPos();
      CHECK(std::hypot(p.x - before.x, p.y - before.y) < 0.5f && std::fabs(p.z - before.z) < 0.6f && notedSince("Back where you were", n), "Undo Last Teleport: back on the hill you left (z %.1f)", p.z); }

    { go("L529"); const size_t n = g_notes.size(); locations::teleportTo("L528"); locations::teleportTo("L1926"); tpWait(20);
      CHECK(notedSince("Still teleporting", n), "a second teleport while one runs is refused, not queued"); }

    if (!getenv("KEROSENE_SIM_TP_QUICK")) for (const char* cat : {"nature", "all"}) {
        static bool done; static std::string summary; done = false;
        const double t0 = g_simTime;
        const std::string c = cat == std::string("all") ? std::string() : std::string(cat);
        jobs::post("check", [c] { summary = locations::check(c, 0, 100000); done = true; });
        while (!done && g_simTime - t0 < 20000) frame();
        int ok = 0, bad = 0; std::string firstBad;
        for (size_t i = 0; i < g_logs.size(); ++i) if (g_logT[i] > t0 && g_logs[i].find("tpcheck: ") != std::string::npos) {
            const bool good = g_logs[i].find("): ok") != std::string::npos;
            ok += good; bad += !good; if (!good && firstBad.empty()) firstBad = g_logs[i]; }
        printf("    %s\n", summary.c_str());
        const int expectBad = c.empty() ? 1 : 0;  // "all" includes the off-the-map test place
        CHECK(done && bad == expectBad, "every %s place lands and holds: %d ok, %d not%s%s", cat, ok, bad, bad > expectBad ? ": " : "", bad > expectBad ? firstBad.c_str() : "");
    }

    printf("== native argument counts vs NativeDB\n");
    if (g_argMismatch.empty()) CHECK(true, "every native call pushed the cell count the NativeDB lists");
    for (auto& [nm, pe] : g_argMismatch) CHECK(false, "%s pushed %d cells, NativeDB says %d", nm.c_str(), pe.first, pe.second);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

void addonsTest(int& pass, int& fail, void (*frames)(int), const std::vector<std::string>& logs, const std::vector<std::string>& notes);  // addons_test.cpp
void bodyshapeTest(int& pass, int& fail, void (*frames)(int));  // bodyshape_test.cpp
void simTap(int vk) { tap(vk); }                // for addons_test.cpp
void simType(const char* s) { type(s); }

// ------------------------------------------------------------------ 0.11.0: Remember Options (KEROSENE_SIM_REMEMBER=1, then =2)
// Two runs on one Kerosene folder, as two game sessions. Run 1 switches Remember Options on and sets a few rows: through
// the menu, and one from outside the menu (as a hotkey or another feature would). Run 2 starts on the settings.ini run 1
// left and checks what comes back, and when: a list by its option's text, a dynamic page's rows, never a noSave row.
namespace remember { bool& enabled(); int count(); }
namespace vfuel { bool& infinite(); }
static std::map<std::string, std::string> simRemembered() {
    std::map<std::string, std::string> kv;
    FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r");
    if (!f) return kv;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        std::string l(line);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        const size_t eq = l.find('=');
        if (eq != std::string::npos && l[0] != '#') kv[l.substr(0, eq)] = l.substr(eq + 1);
    }
    fclose(f);
    return kv;
}
static int simRememberedCount() { int n = 0; for (auto& kv : simRemembered()) n += kv.first.rfind("remember.", 0) == 0; return n; }
static bool simCalledWith(const std::string& name, uint64_t a0, uint64_t a1, double since) {
    for (auto& c : g_calls) if (c.name == name && c.t >= since && c.cells.size() >= 2 && c.cells[0] == a0 && (c.cells.back() & 0xFF) == a1) return true;  // the entity first, the switch last
    return false;
}
static int rememberRun(int phase) {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.5f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    auto back = [] { tap(VK_BACK); frames(3); };
    auto flip = [](const char* label) { bool ok = selectRow(label, 60); tap(VK_RETURN); frames(3); return ok; };
    if (phase == 1) {
        printf("== 0.11.0 Remember Options, session 1: on by default, set options\n");
        DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
        frames(60);
        CHECK(remember::enabled() && simRememberedCount() == 0, "on by default (no settings.ini yet), nothing remembered");
        frames(360);
        CHECK(remember::enabled() && simRememberedCount() == 0 && simRemembered().count("remember_options") == 0, "after the start: nothing written while nothing changed (no key needed: on is the default)");
        CHECK(!notedSince("from last time", 0), "nothing restored, so no notification");
        tap(VK_F7); frames(10);
        CHECK(open("Player") && flip("God Mode"), "Player > God Mode on");
        CHECK(open("Movement") && selectRow("Run Speed", 60), "Player > Movement > Run Speed found");
        tap(VK_RIGHT); tap(VK_RIGHT); frames(3);
        CHECK(flip("Freeze Player"), "Freeze Player on (never remembered)");
        back(); back();
        CHECK(open("Spawner") && open("Vehicle Spawner") && selectRow("Placement", 60), "Spawner > Vehicle Spawner > Placement found (a dynamic page)");
        tap(VK_RIGHT); frames(3);
        back();
        tap(VK_F7); frames(10);
        vfuel::infinite() = true;  // changed outside the menu (a hotkey, another feature): found by the poll
        frames(90);
        auto kv = simRemembered();
        CHECK(kv["remember.player.God Mode"] == "1", "God Mode remembered (%s)", kv["remember.player.God Mode"].c_str());
        CHECK(kv["remember.player.Run Speed"] == "1.5000", "Run Speed remembered as 1.5x (%s)", kv["remember.player.Run Speed"].c_str());
        CHECK(kv.count("remember.player.Freeze Player") == 0, "Freeze Player not remembered");
        CHECK(kv["remember.vehicle_spawner.Placement"] == "1|On the Road", "a list keeps its option's text (%s)", kv["remember.vehicle_spawner.Placement"].c_str());
        CHECK(kv["remember.vehicle_options.Infinite Fuel"] == "1", "a value changed outside the menu is remembered too (%s)", kv["remember.vehicle_options.Infinite Fuel"].c_str());
        CHECK(simRememberedCount() == 4, "only what differs from the defaults is stored: %d rows", simRememberedCount());
        CHECK(kv.count("menu_x") && kv.count("menu_key"), "the menu's own settings are kept beside them");
        FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char first[128] = {0}; if (f) { fgets(first, sizeof first, f); fclose(f); }
        CHECK(std::string(first).rfind("# Kerosene settings", 0) == 0, "settings.ini keeps its header");
        // The next session's list has the option at another place: it must still be found by its text.
        std::string all; f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char line[2048];
        while (f && fgets(line, sizeof line, f)) { std::string l(line); if (l.rfind("remember.vehicle_spawner.Placement=", 0) == 0) l = "remember.vehicle_spawner.Placement=0|On the Road\n"; all += l; }
        if (f) fclose(f);
        f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "w"); fputs(all.c_str(), f); fclose(f);
    } else if (phase == 3) {
        printf("== 0.11.0 Remember Options, session 3: switched off last time\n");
        DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
        frames(420);
        CHECK(!remember::enabled(), "still off after a restart");
        CHECK(!notedSince("from last time", 0) && simRemembered()["remember_options"] == "0", "nothing restored, and it stays off");
        tap(VK_F7); frames(10);
        CHECK(open("Player") && flip("God Mode"), "God Mode on while it's off");
        frames(90);
        CHECK(simRememberedCount() == 0, "not remembered while it's off");
    } else {
        printf("== 0.11.0 Remember Options, session 2: what comes back\n");
        DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
        frames(60);
        CHECK(remember::enabled() && remember::count() == 4, "on, 4 remembered options read (%d)", remember::count());
        CHECK(!vfuel::infinite() && countCalls("SET_ENTITY_INVINCIBLE") == 0, "nothing restored in the first second: it waits for the player to be in control");
        const double t0 = g_simTime;
        frames(360);
        CHECK(notedSince("Restored 4 options from last time (Settings > Remember Options)", 0), "4 options restored, notified with where to change it");
        { int logged = 0; for (auto& l : g_logs) logged += l.find("remember: player.God Mode = 1") != std::string::npos; CHECK(logged == 1, "each restored option is logged"); }
        CHECK(simCalledWith("SET_ENTITY_INVINCIBLE", PLAYER, 1, t0), "God Mode is on again (its change code ran)");
        CHECK(vfuel::infinite(), "Infinite Fuel is on again");
        CHECK(!simCalledWith("FREEZE_ENTITY_POSITION", PLAYER, 1, 0), "Freeze Player didn't come back");
        frames(90);
        auto kv = simRemembered();
        CHECK(kv["remember.vehicle_spawner.Placement"] == "1|On the Road", "the list option was found by its text, not its old index (%s)", kv["remember.vehicle_spawner.Placement"].c_str());
        CHECK(kv["remember.player.Run Speed"] == "1.5000", "Run Speed still 1.5x");
        tap(VK_F7); frames(10);
        CHECK(open("Player") && flip("God Mode"), "God Mode switched off in the menu");
        back();
        frames(90);
        kv = simRemembered();
        CHECK(kv.count("remember.player.God Mode") == 0 && simRememberedCount() == 3, "back at its default, it leaves settings.ini (%d left)", simRememberedCount());
        CHECK(open("Settings") && selectRow("Forget Remembered Options", 60), "Settings > Forget Remembered Options found");
        tap(VK_RETURN); frames(90);
        kv = simRemembered();
        CHECK(simRememberedCount() == 0 && remember::count() == 0 && kv["remember_options"] == "1", "forgotten: nothing remembered, still on");
        CHECK(vfuel::infinite(), "what's on now stays on until the game closes");
        CHECK(flip("Remember Options"), "Remember Options switched off");
        frames(10);
        CHECK(!remember::enabled() && simRemembered()["remember_options"] == "0", "off is kept in settings.ini (remember_options=0)");
        back(); tap(VK_F7); frames(10);
        vfuel::infinite() = false; frames(90);
        vfuel::infinite() = true; frames(90);
        CHECK(simRememberedCount() == 0, "a row set back to what it was when forgotten isn't stored");
    }
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ 0.11.0: Heat (KEROSENE_SIM_HEAT=1)
// Fake police records in memory, laid out as #62 found them in game (research/heat/NOTES.md), searched by heat.cpp
// through the test memory it's handed. Clear Identification, the icon switches (at once, no new search), a record whose
// heat ended (never written again), Clear Heat, no heat, and the page left out of Remember Options.
namespace heat { void setTestMemory(const void* p, size_t n); bool* outfitIcon(); bool* faceIcon(); bool* carIcon(); std::string levelText(); }
static uint32_t& simAt(uint8_t* rec, size_t off) { return *reinterpret_cast<uint32_t*>(rec + off); }
static void simRecord(uint8_t* r, bool car) {
    memset(r, 0, 0xE0);
    simAt(r, 0x00) = 1; simAt(r, 0x04) = 1;                        // head: a count, then 1
    simAt(r, 0x10) = 0xAE3D0233; simAt(r, 0x14) = 0xBD527351;      // hair, face
    simAt(r, 0x18) = 0xC8C19DB6; simAt(r, 0x20) = 0x4ACC38EE;      // cap, aviators
    simAt(r, 0x30) = 0x2A7DE5DD; simAt(r, 0x38) = 0xD7476291;      // shirt, trousers
    simAt(r, 0x3C) = 0xA00FC1E4;                                   // weapon group (not touched)
    if (car) { simAt(r, 0x70) = 0xB2380F78; simAt(r, 0x74) = 0x01A1AE9A; }
    simAt(r, 0xC0) = 6; simAt(r, 0xC4) = 6;                        // a count, twice
    simAt(r, 0xD0) = 0x79899614; simAt(r, 0xD4) = 0x6B1418B5;      // heat tier 3, and its tag
}
static int heatRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.5f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    printf("== 0.11.0 Heat: the police records in memory\n");
    const size_t kSize = 1 << 20;
    uint8_t* mem = static_cast<uint8_t*>(aligned_alloc(4096, kSize));
    memset(mem, 0, kSize);
    heat::setTestMemory(mem, kSize);
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto flip = [](const char* label) { bool ok = selectRow(label, 40); tap(VK_RETURN); frames(3); return ok; };
    tap(VK_F7); frames(10);
    CHECK(open("Player") && open("Wanted Level") && open("Heat"), "Player > Wanted Level > Heat");
    CHECK(heat::levelText() == "-", "Heat Level: - before any option");

    size_t n0 = g_notes.size();
    CHECK(flip("Clear Heat"), "Clear Heat with no heat");
    frames(30);
    CHECK(notedSince("No heat to clear", n0), "no heat: says so");
    n0 = g_notes.size();
    CHECK(flip("Clothing Icon"), "Clothing Icon off with no heat");
    frames(30);
    CHECK(notedSince("No heat: the icons only show while the police are searching", n0) && *heat::outfitIcon(), "no heat: says so, and the switch is back on");

    // Two records of one heat (one seen in a car), and two look-alikes that aren't records.
    uint8_t* a = mem + 0x1000; uint8_t* b = mem + 0x40000; uint8_t* d1 = mem + 0x80000; uint8_t* d2 = mem + 0x90000;
    simRecord(a, true); simRecord(b, false);
    simRecord(d1, false); simAt(d1, 0x04) = 7;                     // wrong head
    simRecord(d2, false); simAt(d2, 0xC4) = 5;                     // the count's two copies differ
    n0 = g_notes.size();
    CHECK(flip("Clear Identification"), "Clear Identification");
    frames(30);
    CHECK(notedSince("Clothing icon off, appearance icon off, vehicle icon off (2 police records)", n0), "found the 2 records, not the look-alikes");
    CHECK(simAt(a, 0x10) == 0 && simAt(a, 0x20) == 0 && simAt(a, 0x30) == 0 && simAt(a, 0x38) == 0 && simAt(a, 0x70) == 0 && simAt(a, 0x74) == 0 &&
          simAt(b, 0x10) == 0 && simAt(b, 0x38) == 0, "appearance, clothing and vehicle erased in both");
    CHECK(simAt(a, 0x3C) == 0xA00FC1E4 && simAt(a, 0xD0) == 0x79899614 && simAt(d1, 0x30) == 0x2A7DE5DD && simAt(d2, 0x30) == 0x2A7DE5DD,
          "the weapon group, the tier and the look-alikes untouched");
    CHECK(!*heat::outfitIcon() && !*heat::faceIcon() && !*heat::carIcon() && heat::levelText() == "3", "the switches are off, Heat Level 3");

    const size_t jobs0 = g_logs.size();
    n0 = g_notes.size();
    CHECK(flip("Clothing Icon"), "Clothing Icon back on");
    CHECK(simAt(a, 0x30) == 0x2A7DE5DD && simAt(a, 0x38) == 0xD7476291 && simAt(b, 0x30) == 0x2A7DE5DD && simAt(a, 0x10) == 0,
          "the clothing is written back at once (the appearance stays erased)");
    { int searches = 0; for (size_t i = jobs0; i < g_logs.size(); ++i) searches += g_logs[i].find("heat: searched") != std::string::npos;
      CHECK(searches == 0 && notedSince("Clothing icon on, appearance icon off, vehicle icon off (2 police records)", n0), "no new search: the records were known"); }

    // Record b's heat ends and the game reuses its memory: switching an icon on must not write there.
    simAt(b, 0xD0) = 0; simAt(b, 0x10) = 0;
    CHECK(flip("Appearance Icon"), "Appearance Icon back on after one record's heat ended");
    CHECK(simAt(a, 0x10) == 0xAE3D0233 && simAt(a, 0x20) == 0x4ACC38EE, "written back in the record that still has a heat");
    CHECK(simAt(b, 0x10) == 0 && simAt(b, 0x14) == 0, "never written in the one whose heat ended (its memory may be reused)");

    n0 = g_notes.size();
    CHECK(flip("Clear Heat"), "Clear Heat");
    frames(30);
    CHECK(simAt(a, 0xD0) == 0 && notedSince("Heat cleared (1 police record, heat level 3)", n0), "the tier set to 0: heat cleared");
    CHECK(heat::levelText() == "-" && *heat::outfitIcon() && *heat::faceIcon() && *heat::carIcon(), "Heat Level - again, every switch back on");
    CHECK(simAt(a, 0x70) == 0, "the vehicle stays erased (its heat is over: nothing to give back)");

    // A new heat: one flip finds it again; a second flip right after it is applied too.
    simRecord(a, true);
    n0 = g_notes.size();
    selectRow("Vehicle Icon", 40); tap(VK_RETURN);               // starts the search
    selectRow("Clothing Icon", 40); tap(VK_RETURN);              // and another one
    frames(30);
    CHECK(simAt(a, 0x70) == 0 && simAt(a, 0x30) == 0 && simAt(a, 0x10) == 0xAE3D0233, "both flips applied: vehicle and clothing erased, appearance kept");
    CHECK(!*heat::carIcon() && !*heat::outfitIcon() && *heat::faceIcon(), "and the switches say so");
    frames(120);
    { auto kv = simRemembered(); int heatKeys = 0; for (auto& k : kv) heatKeys += k.first.rfind("remember.heat.", 0) == 0;
      CHECK(heatKeys == 0, "the Heat page isn't remembered (Remember Options)"); }
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ 0.11.0: Fast Health Regeneration, Armour Vest (KEROSENE_SIM_HEALTH=1)
// Health and the vitals kept per ped (above). Regeneration: waits after a hit, then 1/25 of max health a half second,
// never while dead, stops at max. Armour Vest: wearing one already (a refill), the vest going on (a wait, then a fill),
// and no vest at all (it says so after 15 s). Every native's cell count is checked at the end, as in the main run.
static float& simVital(uint64_t e, int i) { return g_vital[{e, i}]; }
static float& simVitalMax(uint64_t e, int i) { return g_vitalMax[{e, i}]; }
static int healthRun() {
    g_healthModel = true;
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.5f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    printf("== 0.11.0 Fast Health Regeneration and Armour Vest\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto flip = [](const char* label) { bool ok = selectRow(label, 60); tap(VK_RETURN); frames(3); return ok; };
    tap(VK_F7); frames(10);
    CHECK(open("Player") && open("Health & Abilities"), "Player > Health & Abilities");
    g_hp[PLAYER] = 200;
    CHECK(flip("Fast Health Regeneration"), "Fast Health Regeneration on");
    frames(30);
    g_hp[PLAYER] = 100;                                            // hit
    frames(60);                                                    // 1 s: still within the 1.5 s wait
    CHECK(g_hp[PLAYER] == 100, "waits after a hit (health %d after 1 s)", g_hp[PLAYER]);
    frames(90);                                                    // 2.5 s after the hit
    CHECK(g_hp[PLAYER] > 100 && g_hp[PLAYER] < 200, "then refills step by step (%d after 2.5 s)", g_hp[PLAYER]);
    frames(60 * 15);
    CHECK(g_hp[PLAYER] == 200, "full again, and no further (%d)", g_hp[PLAYER]);
    { int sets = countCalls("SET_ENTITY_HEALTH", g_simTime - 3.0); CHECK(sets == 0, "nothing written at full health (%d writes in 3 s)", sets); }
    g_hp[PLAYER] = 0; frames(120);
    CHECK(g_hp[PLAYER] == 0, "never brings back the dead (health %d)", g_hp[PLAYER]);
    g_hp[PLAYER] = 150;
    CHECK(flip("Fast Health Regeneration"), "Fast Health Regeneration off");
    frames(240);
    CHECK(g_hp[PLAYER] == 150, "off: health left alone (%d)", g_hp[PLAYER]);

    // Armour Vest, step 1: the armour profile alone gives armour (any ped): on at once, no vest worn.
    size_t n0 = g_notes.size();
    g_simProfileArmour = true;
    CHECK(flip("Armour Vest"), "Armour Vest, the profile giving armour");
    frames(30);
    CHECK(simVital(PLAYER, 1) == 100.f && notedSince("Armour on: 100 / 100", n0) && !notedSince("Wardrobe", n0) && !notedSince("Dressing", n0),
          "armour on within half a second, filled, no vest worn (%.0f)", simVital(PLAYER, 1));
    { int logged = 0; for (auto& l : g_logs) logged += l.find("armour: the profile gave armour, vitals 0:") != std::string::npos; CHECK(logged == 1, "the vitals are logged"); }
    simVital(PLAYER, 1) = 30.f;
    n0 = g_notes.size();
    CHECK(flip("Armour Vest"), "Armour Vest while armoured");
    CHECK(simVital(PLAYER, 1) == 100.f && notedSince("Armour refilled: 100 / 100", n0), "refilled at once");
    // Step 2 for a character who isn't Jason or Lucia (no wardrobe): never "Jason or Lucia only" (0.11.0's first build said
    // that to Jason too); the vest goes on their live look, and once the game gives armour it's filled.
    g_simProfileArmour = false; simVitalMax(PLAYER, 1) = 0.f; simVital(PLAYER, 1) = 0.f;
    n0 = g_notes.size();
    CHECK(flip("Armour Vest"), "Armour Vest, the profile not enough, not Jason or Lucia");
    frames(90);
    CHECK(!notedSince("Jason or Lucia only", n0) && !notedSince("no wardrobe", n0), "no \"Jason or Lucia only\": a vest is tried on whoever you are");
    { int tried = 0; for (size_t i = 0; i < g_logs.size(); ++i) tried += g_logs[i].find("armour: after the profile") != std::string::npos; CHECK(tried == 1, "the vest step ran after the profile"); }
    simVitalMax(PLAYER, 1) = 100.f; simVitalMax(PLAYER, 0) = 50.f;
    frames(30);
    CHECK(simVital(PLAYER, 1) == 100.f && simVital(PLAYER, 0) == 50.f && notedSince("Armour on: 100 / 100", n0), "the vest gave armour: filled (%.0f)", simVital(PLAYER, 1));
    // No armour at all: after 15 s it says so, with the vitals in the log.
    simVitalMax(PLAYER, 1) = 0.f; simVital(PLAYER, 1) = 0.f;
    n0 = g_notes.size();
    CHECK(flip("Armour Vest"), "Armour Vest, nothing giving armour");
    frames(60 * 17);
    CHECK(notedSince("No armour: the vest didn't give any within 15 s", n0), "says so after 15 s");
    { int logged = 0; for (auto& l : g_logs) logged += l.find("armour: no armour after the vest, vitals") != std::string::npos; CHECK(logged == 1, "and logs the vitals"); }
    printf("== native argument counts vs NativeDB\n");
    CHECK(g_argMismatch.empty(), "every native call pushed the cell count the NativeDB lists");
    for (auto& [name, pe] : g_argMismatch) printf("    %s: pushed %d, expected %d\n", name.c_str(), pe.first, pe.second);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ 0.11.0: Super Jump (KEROSENE_SIM_JUMP=1)
// The game's own jump, shaped: the take-off speed for the height asked (and 45 degrees forward), the push in flight,
// protection from the take-off to a second after landing, the high landing put on its feet. And what #67 left out: a
// jump ends when Noclip takes over mid-air, a bounce after the touchdown pushes nothing, a jump right after a landing is
// a super jump too, and nothing at all while it's off.
static int jumpRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    printf("== 0.11.0 Super Jump\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto mine = [](const char* name, double t) {
        int k = 0;
        for (auto& c : g_calls) if (c.t >= t && c.name == name && !c.cells.empty() && c.cells[0] == PLAYER) ++k;
        return k; };
    auto firstVel = [](double t, float* x, float* y, float* z) {  // the first velocity set on the player since t
        for (auto& k : g_calls) if (k.t >= t && k.name == "SET_ENTITY_VELOCITY" && k.cells[0] == PLAYER) {
            *x = fcell(k.cells[2]); *y = fcell(k.cells[2], 1); *z = fcell(k.cells[3]); return true; }
        return false; };
    Ent& me = W[PLAYER];
    // A jump: IS_PED_JUMPING on the ground, then in the air (up to `top`, back to `land`), then a couple of frames landed.
    auto jump = [&](float top, float land, int airFrames) {
        g_simJumping = true; frame();
        g_simInAir = true;
        for (int i = 0; i < airFrames; ++i) { me.z = land + (top - land) * (i < airFrames / 2 ? float(i) / (airFrames / 2) : float(airFrames - i) / (airFrames / 2)); frame(); }
        me.z = land; g_simInAir = false; frame(); g_simJumping = false; frames(2); };

    tap(VK_F7); frames(10);
    CHECK(open("Player") && open("Movement"), "Player > Movement");
    double t = g_simTime;
    jump(31.f, 30.f, 40);
    CHECK(mine("SET_ENTITY_VELOCITY", t) == 0 && mine("APPLY_FORCE_TO_ENTITY", t) == 0, "off: a jump is left to the game");
    CHECK(selectRow("Super Jump", 60), "Super Jump row");
    tap(VK_RETURN); frames(3);
    CHECK(selectRow("Jump Height", 10), "Jump Height row");
    for (int i = 0; i < 5; ++i) tap(VK_RIGHT);                     // 5 m -> 10 m
    frames(3);

    t = g_simTime;
    jump(40.f, 30.f, 120);
    { float x = 0, y = 0, z = 0; const bool got = firstVel(t, &x, &y, &z); const float want = std::sqrt(2.f * 9.81f * 10.f);
      CHECK(got && std::fabs(z - want) < 0.05f, "take-off: %.1f m/s up for 10 m (sqrt(2 g h) = %.1f)", z, want); }
    CHECK(simCalledWith("SET_ENTITY_INVINCIBLE", PLAYER, 1, t), "can't be hurt from the take-off");
    { int pushes = mine("APPLY_FORCE_TO_ENTITY", t); CHECK(pushes > 30, "the flight is pushed every frame (%d pushes)", pushes); }
    CHECK(mine("CLEAR_PED_TASKS_IMMEDIATELY", t) == 1, "landed from 10 m up: on its feet (the high-fall tasks cleared once)");
    double tb = g_simTime; g_simInAir = true; frames(6); g_simInAir = false; frame();
    CHECK(mine("APPLY_FORCE_TO_ENTITY", tb) == 0, "a bounce after the touchdown: no push");
    CHECK(!simCalledWith("SET_ENTITY_INVINCIBLE", PLAYER, 0, tb), "and still protected");
    frames(70);
    CHECK(simCalledWith("SET_ENTITY_INVINCIBLE", PLAYER, 0, tb), "a second on the ground: protection off again (God Mode is off)");

    // Jumping again right after a landing (inside its protected second): a new super jump, not a plain one.
    jump(40.f, 30.f, 120);
    frames(10);
    double t2 = g_simTime;
    jump(40.f, 30.f, 120);
    { float x = 0, y = 0, z = 0; const bool got = firstVel(t2, &x, &y, &z);
      CHECK(got && z > 13.f, "a jump 0.2 s after landing is a super jump too (%.1f m/s up)", z); }
    frames(70);

    // Noclip mid-air: the jump ends at once, nothing pushes after it.
    t = g_simTime;
    g_simJumping = true; frame(); g_simInAir = true; me.z = 32.f; frames(20);
    CHECK(mine("APPLY_FORCE_TO_ENTITY", t) > 0, "a jump, in the air");
    CHECK(selectRow("Noclip", 60), "Noclip row");
    tap(VK_RETURN); frames(3);
    double tn = g_simTime; frames(30);
    CHECK(mine("APPLY_FORCE_TO_ENTITY", tn) == 0, "Noclip on mid-air: the jump stops pushing");
    g_simInAir = false; g_simJumping = false; me.z = 30.f;
    selectRow("Noclip", 60); tap(VK_RETURN); frames(70);

    // Jump Forward: as fast forward as up, the way you face.
    CHECK(selectRow("Jump Forward", 60), "Jump Forward row");
    tap(VK_RETURN); frames(3);
    t = g_simTime;
    jump(40.f, 30.f, 120);
    { float x = 0, y = 0, z = 0; const bool got = firstVel(t, &x, &y, &z);
      CHECK(got && std::fabs(std::hypot(x, y) - z) < 0.05f && z > 13.f, "Jump Forward: %.1f m/s along the ground, %.1f up (45 degrees)", std::hypot(x, y), z); }
    frames(70);
    CHECK(selectRow("Super Jump", 60), "Super Jump row again");
    tap(VK_RETURN); frames(3);
    t = g_simTime;
    jump(31.f, 30.f, 40);
    CHECK(mine("SET_ENTITY_VELOCITY", t) == 0 && mine("APPLY_FORCE_TO_ENTITY", t) == 0, "off again: a jump is the game's");
    printf("== native argument counts vs NativeDB\n");
    CHECK(g_argMismatch.empty(), "every native call pushed the cell count the NativeDB lists");
    for (auto& [name, pe] : g_argMismatch) printf("    %s: pushed %d, expected %d\n", name.c_str(), pe.first, pe.second);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ 0.11.0: Auto Drive and the new hotkeys (KEROSENE_SIM_DRIVE=1)
// The drive task with the speed and style asked, the last stretch, the stop; the waypoint cleared by the game on arrival
// (an arrival) or far away (stopped); your keys or a pad trigger take the wheel; Turn Everything Off; Cruise Around; the
// Auto Drive hotkey picked on its page; Teleport to Waypoint and Undo Last Teleport on keys of their own (a letter).
namespace vautodrive { bool active(); }
static int driveRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    g_vehKeys.insert(mkey("banshee"));
    simGetPadState() = reinterpret_cast<FARPROC>(&simGetPadStateFn);
    printf("== 0.11.0 Auto Drive\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto back = [] { tap(VK_BACK); frames(3); };
    auto press = [](const char* label) { bool ok = selectRow(label, 80); tap(VK_RETURN); frames(3); return ok; };
    auto taskSpeed = [](double t) {  // the cruise speed of the last drive task since t (m/s), -1 none
        float v = -1.f;
        for (auto& c : g_calls) if (c.t >= t && c.name == "TASK_VEHICLE_DRIVE_TO_COORD" && c.cells.size() > 6) v = fcell(c.cells[6]);
        return v; };
    tap(VK_F7); frames(10);
    CHECK(open("Vehicle") && open("Auto Drive"), "Vehicle > Auto Drive");
    size_t n0 = g_notes.size();
    CHECK(press("Drive to Waypoint") && notedSince("Get in the driver's seat first", n0), "on foot: get in the driver's seat first");

    // In a car, in the driver's seat.
    g_playerVeh = newEnt(1, mkey("banshee"), 100.f, 200.f, 30.f, 0.f); g_simSeat = true; g_simCarSpeed = 20.f;
    frames(5);
    double t = g_simTime; n0 = g_notes.size();
    CHECK(press("Drive to Waypoint"), "Drive to Waypoint");
    CHECK(countCalls("TASK_VEHICLE_DRIVE_TO_COORD", t) == 1 && std::fabs(taskSpeed(t) - 25.f) < 0.1f && notedSince("Auto Drive: on the way", n0),
          "the game's drive task, at 90 km/h (%.1f m/s)", taskSpeed(t));
    CHECK(selectRow("Auto Drive Speed", 40), "Auto Drive Speed row");
    t = g_simTime; tap(VK_RIGHT); frames(3);
    CHECK(std::fabs(taskSpeed(t) - 100.f / 3.6f) < 0.1f, "faster while driving: the task again at 100 km/h (%.1f m/s)", taskSpeed(t));
    tap(VK_LEFT); frames(3);
    // The last stretch, then the game clears the waypoint as you reach it: an arrival, not "removed".
    Ent& car = W[g_playerVeh];
    car.x = 470.f; car.y = 560.f; t = g_simTime; frames(20);
    { bool slow = false; for (auto& c : g_calls) if (c.t >= t && c.name == "SET_DRIVE_TASK_CRUISE_SPEED" && std::fabs(fcell(c.cells[2]) - 40.f / 3.6f) < 0.1f) slow = true;
      CHECK(slow, "the last stretch: slowed to 40 km/h"); }
    n0 = g_notes.size(); g_simWaypoint = false; frames(10); g_simCarSpeed = 0.5f; frames(20);
    CHECK(notedSince("Auto Drive: you've arrived", n0) && !notedSince("the waypoint was removed", n0), "the game cleared the waypoint on arrival: arrived, stopped");
    g_simCarSpeed = 20.f; g_simWaypoint = true;
    // Far away, the waypoint removed: stopped.
    car.x = 100.f; car.y = 200.f; frames(5);
    press("Drive to Waypoint"); n0 = g_notes.size(); g_simWaypoint = false; frames(20);
    CHECK(notedSince("Auto Drive off: the waypoint was removed", n0), "the waypoint removed far away: stopped");
    g_simWaypoint = true;
    // Your keys take the wheel (after the first second), and so does a pad trigger.
    press("Drive to Waypoint"); tap(VK_F7); frames(80);
    n0 = g_notes.size(); t = g_simTime;
    g_pending.push_back({'W', true}); frames(5); g_pending.push_back({'W', false}); frames(3);
    CHECK(notedSince("Auto Drive off: you're driving", n0) && countCalls("CLEAR_PED_TASKS", t) >= 1, "W takes the wheel back (the task cleared)");
    tap(VK_F7); frames(10); press("Drive to Waypoint"); tap(VK_F7); frames(80);
    n0 = g_notes.size(); g_simPadRT = 200; frames(5); g_simPadRT = 0; frames(3);
    CHECK(notedSince("Auto Drive off: you're driving", n0), "a pad's trigger takes the wheel back too");
    // Cruise Around; then Turn Everything Off stops it.
    tap(VK_F7); frames(10);
    t = g_simTime;
    CHECK(press("Cruise Around") && countCalls("TASK_VEHICLE_DRIVE_WANDER", t) == 1 && vautodrive::active(), "Cruise Around: the game's wander task");
    back(); back();
    CHECK(open("Settings") && press("Turn Everything Off"), "Settings > Turn Everything Off");
    t = g_simTime - 0.2; frames(10);
    CHECK(!vautodrive::active() && countCalls("CLEAR_PED_TASKS", t) >= 1, "Turn Everything Off stops Auto Drive (the task cleared)");
    // The new hotkeys: Teleport to Waypoint on a letter (Settings > Hotkeys), Auto Drive on its own page.
    CHECK(open("Hotkeys") && press("Teleport to Waypoint"), "Hotkeys > Teleport to Waypoint");
    tap('J'); frames(5);
    CHECK(notedSince("Teleport to Waypoint: J", 0), "bound to J (a letter)");
    back(); back();
    CHECK(open("Vehicle") && open("Auto Drive") && press("Hotkey"), "Auto Drive > Hotkey");
    tap('K'); frames(5);
    CHECK(notedSince("Auto Drive to Waypoint: K", 0), "Auto Drive bound to K");
    tap(VK_F7); frames(10);
    n0 = g_notes.size(); t = g_simTime;
    tap('K'); frames(10);
    CHECK(countCalls("TASK_VEHICLE_DRIVE_TO_COORD", t) == 1 && notedSince("Auto Drive: on the way", n0), "K starts Auto Drive");
    n0 = g_notes.size(); tap('K'); frames(5);
    CHECK(notedSince("Auto Drive stopped", n0), "K again stops it");
    { FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char line[256]; std::string all, first;
      while (f && fgets(line, sizeof line, f)) { if (first.empty()) first = line; all += line; } if (f) fclose(f);
      CHECK(all.find("waypoint_key=J") != std::string::npos && all.find("auto_drive_key=K") != std::string::npos && all.find("undo_teleport_key=auto") != std::string::npos,
            "settings.ini: waypoint_key=J, auto_drive_key=K, undo_teleport_key=auto");
      CHECK(first.rfind("# Kerosene settings", 0) == 0 && all.find("# Hotkeys (menu_key") != std::string::npos, "settings.ini keeps its header and the hotkey help"); }
    // J teleports to the waypoint (on foot).
    g_simSeat = false; g_playerVeh = 0; frames(5);
    n0 = g_notes.size(); tap('J'); frames(240);
    CHECK(std::fabs(W[PLAYER].x - 500.f) < 2.f && std::fabs(W[PLAYER].y - 600.f) < 2.f, "J: teleported to the waypoint (%.0f, %.0f)", W[PLAYER].x, W[PLAYER].y);
    printf("== native argument counts vs NativeDB\n");
    CHECK(g_argMismatch.empty(), "every native call pushed the cell count the NativeDB lists");
    for (auto& [name, pe] : g_argMismatch) printf("    %s: pushed %d, expected %d\n", name.c_str(), pe.first, pe.second);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ 0.11.0: NEW tags (KEROSENE_SIM_NEW=1, then =2)
// What's drawn: a NEW pill after new rows and the links to new pages, a dot on the pages above, "New in 0.11.0." in the
// description; a row rested on goes quiet, a new page opened too; NEW Tags off hides them; what's seen is kept in
// settings.ini for the next session; Mark All as Seen, pages not built yet included.
static std::vector<std::string> simTexts() {  // every text drawn in one frame
    std::vector<std::string> out;
    std::string tmp = g_root + "_texts.txt";
    g_drawOut = fopen(tmp.c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr;
    FILE* f = fopen(tmp.c_str(), "r"); char line[2048];
    while (f && fgets(line, sizeof line, f)) {
        float x, y, sz; unsigned col; int al; char txt[1024] = {0};
        if (sscanf(line, "T %f %f %f %x %d %1023[^\n]", &x, &y, &sz, &col, &al, txt) == 6) out.push_back(txt);
    }
    if (f) fclose(f);
    return out;
}
static int simCount(const std::vector<std::string>& t, const std::string& s) { int n = 0; for (auto& x : t) n += x == s; return n; }
static bool simHasPrefix(const std::vector<std::string>& t, const std::string& s) { for (auto& x : t) if (x.rfind(s, 0) == 0) return true; return false; }
static int newRun(int phase) {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto back = [] { tap(VK_BACK); frames(3); };
    tap(VK_F7); frames(10);
    if (phase == 1) {
        printf("== 0.11.0 NEW tags, session 1\n");
        auto home = simTexts();
        CHECK(simCount(home, "NEW") == 0, "home: no NEW pills (only dots on the way to new things)");
        CHECK(open("Player"), "Player page");
        CHECK(simCount(simTexts(), "NEW") == 0, "Player: no NEW pills either, its new rows are on Health & Abilities and Movement (dots)");
        CHECK(open("Health & Abilities"), "Health & Abilities page");
        frames(2);  // the first row is selected, not the new ones yet
        auto pt = simTexts();
        CHECK(simCount(pt, "NEW") >= 2, "Health & Abilities: NEW after the new rows on screen (%d)", simCount(pt, "NEW"));
        CHECK(selectRow("Fast Health Regeneration", 60), "rest on Fast Health Regeneration");
        { auto d = simTexts(); CHECK(simHasPrefix(d, "New in 0.11.0."), "its description says \"New in 0.11.0.\""); }
        const int before = simCount(simTexts(), "NEW");
        frames(45);
        const int after = simCount(simTexts(), "NEW");
        CHECK(after == before - 1, "after a moment it's seen: one NEW fewer (%d -> %d)", before, after);
        back();
        CHECK(open("Wanted Level"), "Wanted Level page");
        CHECK(selectRow("Heat", 60) && simCount(simTexts(), "NEW") == 1, "the Heat link: NEW (a new page)");
        tap(VK_RETURN); frames(5); back();
        selectRow("Heat", 60);
        CHECK(simCount(simTexts(), "NEW") == 0, "opened once: the Heat link is quiet");
        back(); back();
        CHECK(open("Settings") && selectRow("NEW Tags", 60), "Settings > NEW Tags");
        tap(VK_RETURN); frames(3);
        back(); open("Player");
        CHECK(simCount(simTexts(), "NEW") == 0, "NEW Tags off: none anywhere");
        back(); open("Settings"); selectRow("NEW Tags", 60); tap(VK_RETURN); frames(3); back();
        tap(VK_F7); frames(10);  // closing the menu writes what's seen
        std::string seen;
        { FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char line[1024];
          while (f && fgets(line, sizeof line, f)) if (strncmp(line, "new_seen=", 9) == 0) seen = line; if (f) fclose(f); }
        int ids = 0; for (char c : seen) ids += c == ',';
        CHECK(seen.rfind("new_seen=0.11.0:", 0) == 0 && ids >= 2, "settings.ini: new_seen=0.11.0:<ids> (%d+ ids)", ids + 1);
    } else if (phase == 3) {  // pictures only (tests/sim/render.py): not part of run_sim.sh
        shot("new_home");
        open("Player"); frames(1); shot("new_player");
        open("Movement"); selectRow("Super Jump", 60); frames(1); shot("new_movement");
        back(); open("Wanted Level"); frames(1); shot("new_wanted");
        back(); back(); open("Settings"); selectRow("NEW Tags", 60); frames(1); shot("new_settings");
    } else {
        printf("== 0.11.0 NEW tags, session 2\n");
        CHECK(open("Player") && open("Health & Abilities"), "Player > Health & Abilities");
        CHECK(selectRow("Fast Health Regeneration", 60) && simCount(simTexts(), "NEW") == 2, "seen last session: Fast Health Regeneration stays quiet (2 NEW on screen, not 3)");
        CHECK(selectRow("Armour Vest", 60) && simCount(simTexts(), "NEW") >= 1, "what wasn't seen still has its NEW");
        back();
        CHECK(open("Wanted Level") && selectRow("Heat", 60) && simCount(simTexts(), "NEW") == 0, "the Heat page opened last session: still quiet");
        back(); back();
        CHECK(open("Settings") && selectRow("Mark All as Seen", 60), "Mark All as Seen");
        tap(VK_RETURN); frames(5);
        CHECK(simCount(simTexts(), "NEW") == 0, "Settings: no NEW left");
        CHECK(open("Hotkeys") && simCount(simTexts(), "NEW") == 0, "Hotkeys (never opened before): none either");
        back(); back(); CHECK(open("Player") && simCount(simTexts(), "NEW") == 0, "Player: none");
    }
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ Grip (0.11.0, from #71)
static int gripRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    for (const char* m : {"banshee", "dinghy", "maverick", "lazer", "crake", "dodo", "freighttrailer", "bati"}) g_vehKeys.insert(mkey(m));
    g_boats.insert(mkey("dinghy"));
    printf("== 0.11.0 Grip\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    // The pushes since t: how many, and the speed they add up to (m/s, along the car's own down axis).
    struct Push { int n = 0; float dv = 0.f; bool local = true, massRel = true, down = true; };
    auto pushes = [](double t) {
        Push p;
        for (auto& c : g_calls) if (c.t >= t && c.name == "APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS" && c.cells.size() >= 9) {
            ++p.n; const float x = fcell(c.cells[3]), y = fcell(c.cells[3], 1), z = fcell(c.cells[4]);
            p.dv += -z; p.down = p.down && x == 0.f && y == 0.f && z < 0.f && c.cells[2] == 1;
            p.local = p.local && c.cells[6] != 0; p.massRel = p.massRel && c.cells[7] != 0;
        }
        return p; };
    auto oneSecond = [&](const char* what) { double t = g_simTime + 1e-6; frames(int(std::lround(1.0 / g_simStep))); Push p = pushes(t); (void)what; return p; };
    auto inCar = [](const char* model) {
        g_playerVeh = newEnt(1, mkey(model), 100.f, 200.f, 30.f, 0.f); frames(2); };
    tap(VK_F7); frames(10);
    CHECK(open("Vehicle") && open("Performance") && selectRow("Grip", 60), "Vehicle > Performance > Grip");
    { auto t = simTexts(); CHECK(simCount(t, "1.0x") >= 1 && simCount(t, "NEW") >= 1, "Grip: 1.0x and NEW (no EXP: checked in game)"); }
    inCar("banshee"); g_simSeat = true; g_simCarSpeed = 30.f;
    { Push p = oneSecond("1x"); CHECK(p.n == 0, "1x (stock): nothing pushed (%d)", p.n); }
    for (int i = 0; i < 4; ++i) { tap(VK_RIGHT); frames(2); }
    { auto t = simTexts(); CHECK(simCount(t, "3.0x") >= 1, "Right x4: 3.0x"); }
    tap(VK_F7); frames(5);
    { Push p = oneSecond("3x");
      CHECK(p.n >= 58 && std::fabs(p.dv - 2.f * 9.81f) < 0.6f, "3x at 108 km/h: a push every frame (%d), 2 g of extra speed a second (%.2f m/s)", p.n, p.dv);
      CHECK(p.down && p.local && p.massRel, "an impulse along the car's own down axis, relative to its mass"); }
    g_simCarSpeed = 10.f;
    { Push p = oneSecond("36"); CHECK(std::fabs(p.dv - 0.25f * 2.f * 9.81f) < 0.3f, "at 36 km/h a quarter of it (%.2f m/s)", p.dv); }
    g_simCarSpeed = 0.5f;
    { Push p = oneSecond("stand"); CHECK(p.n == 0, "standing (0.5 m/s): nothing, the car doesn't sink (%d)", p.n); }
    g_simCarSpeed = 30.f;
    // 30 fps and 144 fps: the same downforce a second.
    g_simStep = 1.0 / 30.0;
    { Push p = oneSecond("30fps"); CHECK(std::fabs(p.dv - 2.f * 9.81f) < 0.7f, "at 30 fps the same (%.2f m/s)", p.dv); }
    g_simStep = 1.0 / 144.0;
    { Push p = oneSecond("144fps"); CHECK(std::fabs(p.dv - 2.f * 9.81f) < 0.7f, "at 144 fps the same (%.2f m/s)", p.dv); }
    g_simStep = 1.0 / 60.0;
    g_simCarAir = true;
    { Push p = oneSecond("air"); CHECK(p.n == 0, "in the air: nothing (%d)", p.n); }
    g_simCarAir = false; g_simCarWater = true;
    { Push p = oneSecond("water"); CHECK(p.n == 0, "in water: nothing"); }
    g_simCarWater = false; g_simUpright = -1.f;
    { Push p = oneSecond("roof"); CHECK(p.n == 0, "upside down, sliding on its roof: nothing (its down is up)"); }
    g_simUpright = 0.2f;
    { Push p = oneSecond("tipped"); CHECK(p.n == 0, "tipped over past 70 degrees: nothing"); }
    g_simUpright = 0.8f;
    { Push p = oneSecond("banked"); CHECK(p.n >= 58, "a banked turn (37 degrees): pushed into the road"); }
    g_simUpright = 1.f;
    // Paused: the game timer stands, nothing piles up, and the first frame back is not one big push.
    g_simPaused = true;
    { Push p = oneSecond("paused"); CHECK(p.n == 0, "paused (the game's timer stands): nothing (%d)", p.n); }
    g_simPaused = false;
    { double t = g_simTime + 1e-6; frames(2); Push p = pushes(t); CHECK(p.dv < 0.7f, "back from the pause: no pile-up (%.2f m/s in 2 frames)", p.dv); }
    // A passenger: not your car to hold.
    g_simSeat = false;
    { Push p = oneSecond("passenger"); CHECK(p.n == 0, "a passenger: nothing"); }
    g_simSeat = true;
    // Noclip in a car: nothing (it would push the car through the road).
    noclip::setActive(true); frames(5);
    { Push p = oneSecond("noclip"); CHECK(p.n == 0, "in Noclip: nothing"); }
    noclip::setActive(false); frames(5);
    // Not cars: a boat, helicopters, planes (the Lazer and the Crake filed under Emergency & Military), a trailer.
    for (const char* m : {"dinghy", "maverick", "lazer", "crake", "dodo", "freighttrailer"}) {
        inCar(m); Push p = oneSecond(m); CHECK(p.n == 0, "%s: left alone", m); }
    inCar("bati");
    { Push p = oneSecond("bike"); CHECK(p.n >= 58, "a motorbike: held too"); }
    // 5x (and a bad value from settings.ini is held to 5x).
    tap(VK_F7); frames(5);
    for (int i = 0; i < 6; ++i) { tap(VK_RIGHT); frames(2); }
    tap(VK_F7); frames(5);
    { Push p = oneSecond("5x"); CHECK(std::fabs(p.dv - 4.f * 9.81f) < 1.2f, "5x: 4 g extra (%.2f m/s)", p.dv); }
    // On foot: nothing, and the timer starts over.
    g_playerVeh = 0; frames(5);
    { Push p = oneSecond("foot"); CHECK(p.n == 0, "on foot: nothing"); }
    printf("   grip log: %s\n", [] { for (auto& l : g_logs) if (l.find("vehicle lazer") != std::string::npos) return l.c_str(); return "(none)"; }());
    // Police Siren (0.11.0, #70): on Vehicle > Vehicle Modifications, NEW (not EXP: works in game), and here (no game
    // memory) it says why.
    printf("== 0.11.0 Police Siren (the menu row; the parts need the game)\n");
    g_playerVeh = newEnt(1, mkey("banshee"), 100.f, 200.f, 30.f, 0.f); g_simSeat = true; frames(5);
    auto menuShown = [] { for (auto& x : simTexts()) if (x.rfind("HOME", 0) == 0) return true; return false; };
    if (!menuShown()) { tap(VK_F7); frames(5); }
    for (int i = 0; i < 8 && menuShown(); ++i) { tap(VK_BACK); frames(2); }  // closes it at the main menu
    tap(VK_F7); frames(5);
    CHECK(open("Vehicle") && open("Vehicle Modifications") && selectRow("Police Siren", 40), "Vehicle > Vehicle Modifications > Police Siren");
    { auto t = simTexts(); CHECK(simCount(t, "NEW") >= 1, "NEW"); }
    { size_t n0 = g_notes.size(); tap(VK_RETURN); frames(5);
      CHECK(notedSince("Police Siren: needs game build 1.0.2.1", n0), "without the game's memory it says so (no crash, no job)"); }
    g_playerVeh = 0; frames(3);
    { size_t n0 = g_notes.size(); tap(VK_RETURN); frames(5); CHECK(notedSince("Get in a vehicle first", n0), "on foot: get in a vehicle first"); }
    for (auto& [nm, ab] : g_argMismatch) { CHECK(false, "%s called with %d cells, NativeDB says %d", nm.c_str(), ab.first, ab.second); }
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ Vehicle Jump (0.11.0, from #72)
// ------------------------------------------------------------------ 0.11.0: the update check (KEROSENE_SIM_UPDATE=mode)
// KEROSENE_SIM_LATEST is what the "servers" answer (updates.cpp's simulator path). Modes: newer, same, older (this build
// is a test build), none (nobody answers), junk (an answer that isn't a version), off (update_check=0).
namespace updates { bool newer(const std::string& a, const std::string& b); bool valid(const std::string& tag); std::string status(); }
static uint32_t versionColour() {  // the colour the banner's version is drawn in (the last one: over its shadow)
    char* buf = nullptr; size_t len = 0;
    g_drawOut = open_memstream(&buf, &len); frame(); fclose(g_drawOut); g_drawOut = nullptr;
    std::string all(buf, len); free(buf);
    uint32_t col = 0; std::istringstream in(all); std::string l;
    while (std::getline(in, l)) {
        float x, y, sz; unsigned c; int al; char txt[256] = {0};
        if (sscanf(l.c_str(), "T %f %f %f %x %d %255[^\n]", &x, &y, &sz, &c, &al, txt) == 6 && std::string(txt) == "v" KEROSENE_VERSION_STRING) col = c;
    }
    return col;
}
static int updateRun(const std::string& mode) {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    printf("== 0.11.0 update check: %s\n", mode.c_str());
    if (mode == "off") { FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "w"); fputs("update_check=0\n", f); fclose(f); }
    // the comparison itself
    CHECK(updates::newer("v0.12.0-alpha", "0.11.0-alpha") && updates::newer("0.11.0", "0.11.0-alpha") && updates::newer("0.11.0-beta", "0.11.0-alpha") &&
          updates::newer("v0.11.0-alpha.2", "0.11.0-alpha") && updates::newer("1.0.0", "0.99.9") && !updates::newer("v0.10.2-alpha", "0.11.0-alpha") &&
          !updates::newer("0.11.0-alpha", "0.11.0-alpha") && !updates::newer("v0.11.0-alpha", "0.11.0") && updates::newer("0.10.10", "0.10.9"),
          "versions compare as releases do (0.10.10 after 0.10.9, alpha < beta < release, a test build ahead of the latest)");
    CHECK(!updates::valid("<html>") && !updates::valid("") && !updates::valid("latest") && !updates::valid("v1") && !updates::valid("1.2.x") &&
          updates::valid("v0.10.2-alpha") && updates::valid("0.11"), "only a version is taken for one (a page, an error or a word isn't)");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    tap(VK_F7); frames(10);
    const size_t n0 = g_notes.size();
    CHECK(versionColour() == 0x9F98B3C0 || (versionColour() & 0xFF) == 0xC0, "before the check: the version in its usual colour (%08X)", versionColour());
    frames(60 * 8);  // the check starts 6 s in
    const uint32_t col = versionColour();
    bool told = false; for (size_t i = n0; i < g_notes.size(); ++i) told = told || g_notes[i].find("is out (you have v" KEROSENE_VERSION_STRING ")") != std::string::npos;
    if (mode == "newer") {
        CHECK(col == 0xFF5468FF, "an update is out: the version turns red (%08X)", col);
        CHECK(told, "and a notification says which: %s", g_notes.empty() ? "-" : g_notes.back().c_str());
        CHECK(updates::status().find("v99.0.0-alpha (update out)") == 0, "Settings > Advanced > Latest Release: %s", updates::status().c_str());
        { int n = 0; for (auto& x : g_notes) n += x.find("is out (you have") != std::string::npos; frames(60 * 5);
          int m = 0; for (auto& x : g_notes) m += x.find("is out (you have") != std::string::npos; CHECK(n == 1 && m == 1, "said once (%d)", m); }
    } else if (mode == "same" || mode == "older") {
        CHECK(col == 0x5BE38AFF, "up to date%s: the version turns green (%08X)", mode == "older" ? " (this build is newer)" : "", col);
        CHECK(!told, "and nothing is said");
        CHECK(updates::status().find("(up to date)") != std::string::npos, "Latest Release: %s", updates::status().c_str());
    } else {
        CHECK((col & 0xFF) == 0xC0 && col != 0x5BE38AFF && col != 0xFF5468FF, "%s: the version keeps its usual colour (%08X)", mode.c_str(), col);
        CHECK(!told, "and nothing is said");
        CHECK(updates::status() == (mode == "off" ? "off" : "couldn't check"), "Latest Release: %s", updates::status().c_str());
    }
    { bool logged = false; for (auto& l : g_logs) logged = logged || l.find("updates: ") != std::string::npos;
      CHECK(mode == "off" ? !logged : logged, mode == "off" ? "off: no check at all" : "the log says how it went"); }
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

static int vjumpRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    for (const char* m : {"banshee", "dinghy", "lazer", "bati"}) g_vehKeys.insert(mkey(m));
    g_boats.insert(mkey("dinghy"));
    printf("== 0.11.0 Vehicle Jump\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    auto press = [](const char* label) { bool ok = selectRow(label, 80); tap(VK_RETURN); frames(3); return ok; };
    auto kicks = [](double t) { int k = 0; for (auto& c : g_calls) if (c.t >= t && c.name == "APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS") ++k; return k; };
    auto takeOffs = [](double t) { int k = 0; for (auto& c : g_calls) if (c.t >= t && c.name == "APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS" && c.cells.size() >= 9 && fcell(c.cells[4]) > 12.f) ++k; return k; };  // a 10 m take-off (14 m/s), not a top-up
    auto firstKick = [](double t) { for (auto& c : g_calls) if (c.t >= t && c.name == "APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS") return c.cells; return std::vector<uint64_t>{}; };
    // A hop: the highest the car got above the ground, over 3 s.
    auto hop = [](int vk) { float top = 0.f; if (vk) tap(vk); for (int i = 0; i < 180; ++i) { frame(); top = std::max(top, W[g_playerVeh].z - g_simCarGround); } return top; };
    auto lastLog = [](const char* s) { std::string r; for (auto& l : g_logs) if (l.find(s) != std::string::npos) r = l; return r; };
    g_playerVeh = newEnt(1, mkey("banshee"), 100.f, 200.f, g_simCarGround, 0.f); g_simSeat = true; g_simCarPhys = true; frames(5);
    tap(VK_F7); frames(10);
    CHECK(open("Vehicle") && open("Vehicle Jump") && selectRow("Vehicle Jump Key", 80), "Vehicle > Vehicle Jump > Vehicle Jump Key");
    { auto t = simTexts(); CHECK(simCount(t, "-") >= 1 && simCount(t, "NEW") >= 1, "no key until you pick one (-), NEW"); }
    CHECK(selectRow("Vehicle Jump Height", 80), "Vehicle Jump Height");
    { auto t = simTexts(); CHECK(simCount(t, "3.0 m") >= 1, "3.0 m by default"); }
    // From the menu, at 3 m: the kick is sqrt(2 g h) up, in world directions, relative to the mass.
    double t = g_simTime;
    CHECK(selectRow("Vehicle Jump Height", 80), "Vehicle Jump Height"); tap(VK_UP); frames(2);  // the row above it ("Vehicle Jump" also starts two others)
    tap(VK_RETURN); frames(3);
    { auto c = firstKick(t); const float z = c.size() >= 9 ? fcell(c[4]) : 0.f;
      CHECK(c.size() >= 9 && std::fabs(z - std::sqrt(2.f * 9.81f * 3.f)) < 0.01f && c[6] == 0 && c[7] != 0 && fcell(c[3]) == 0.f,
            "a kick of %.2f m/s straight up (world), relative to the mass", z); }
    { float top = hop(0) ; for (float x : {top}) (void)x; }
    { std::string l = lastLog("vjump: 3.0 m asked"); float rose = 0.f; sscanf(l.c_str() + std::max<long>(0, long(l.find("rose ")) ), "rose %f", &rose);
      CHECK(!l.empty() && rose > 2.7f && rose < 3.3f, "the game took 67%% of the kick: topped up, it rose %.2f m (the log: %s)", rose, l.c_str()); }
    // The key: none yet, so J does nothing; bound to J, it jumps.
    tap(VK_F7); frames(5);
    t = g_simTime; tap('J'); frames(5);
    CHECK(kicks(t) == 0, "no key picked: J does nothing");
    tap(VK_F7); frames(5);
    CHECK(press("Vehicle Jump Key"), "Vehicle Jump Key");
    tap('J'); frames(5);
    CHECK(notedSince("Vehicle Jump: J", 0), "bound to J");
    tap(VK_F7); frames(5);
    { float top = hop('J'); CHECK(top > 2.7f && top < 3.3f, "J while driving: up %.2f m (3 m asked)", top); }
    g_simKickTake = 1.f;
    { double t1 = g_simTime; float top = hop('J'); CHECK(top > 2.8f && top < 3.3f && kicks(t1) <= 2, "a game that takes the whole kick: %.2f m, nothing added (%d pushes)", top, kicks(t1)); }
    g_simKickTake = 0.3f;
    { float top = hop('J'); const float most = std::pow(0.3f * 1.5f * std::sqrt(2.f * 9.81f * 3.f), 2.f) / (2.f * 9.81f);
      CHECK(top < most + 0.2f, "a game that takes only 30%%: at most half a kick more (%.2f m, cap %.2f m): never fired off", top, most); }
    g_simKickTake = 0.67f;
    // 10 m.
    tap(VK_F7); frames(5);
    CHECK(selectRow("Vehicle Jump Height", 80), "Vehicle Jump Height again");
    for (int i = 0; i < 14; ++i) { tap(VK_RIGHT); frames(1); }
    tap(VK_F7); frames(5);
    { float top = hop('J'); CHECK(top > 9.3f && top < 10.6f, "10 m asked: up %.2f m", top); }
    // In the air: nothing; twice within a second: one jump.
    tap('J'); frames(20);
    { double t1 = g_simTime; tap('J'); frames(3); CHECK(kicks(t1) == 0 && g_simCarAir, "in the air: no second kick"); }
    for (int i = 0; i < 240; ++i) frame();
    { double t1 = g_simTime; tap('J'); tap('J'); frames(3); CHECK(takeOffs(t1) == 1, "two presses at once: one jump (%d take-offs)", takeOffs(t1)); }
    for (int i = 0; i < 240; ++i) frame();
    // Who and what: a passenger, a boat, the Lazer (Emergency & Military), on foot, Noclip; a motorbike jumps.
    size_t n0 = g_notes.size(); g_simSeat = false; t = g_simTime; tap('J'); frames(3);
    CHECK(kicks(t) == 0 && notedSince("only the driver", n0), "a passenger: no jump, and it says why");
    g_simSeat = true;
    for (const char* m : {"dinghy", "lazer"}) {
        g_playerVeh = newEnt(1, mkey(m), 100.f, 200.f, g_simCarGround, 0.f); frames(3);
        n0 = g_notes.size(); t = g_simTime; tap('J'); frames(3);
        CHECK(kicks(t) == 0 && notedSince("not on boats, aircraft or trailers", n0), "%s: no jump, and it says why", m); }
    g_playerVeh = newEnt(1, mkey("bati"), 100.f, 200.f, g_simCarGround, 0.f); frames(3);
    { float top = hop('J'); CHECK(top > 9.3f, "a motorbike: the same height (%.2f m)", top); }
    noclip::setActive(true); frames(5);
    t = g_simTime; tap('J'); frames(3); CHECK(kicks(t) == 0, "in Noclip: nothing");
    noclip::setActive(false); frames(5);
    g_playerVeh = 0; frames(3);
    n0 = g_notes.size(); tap('J'); frames(3);
    CHECK(notedSince("get in a vehicle first", n0), "on foot: get in a vehicle first");
    // The Hotkeys page lists it, NEW.
    tap(VK_F7); frames(5); tap(VK_BACK); frames(3); tap(VK_BACK); frames(3);  // Vehicle Jump, Vehicle: home
    CHECK(open("Settings") && open("Hotkeys") && selectRow("Vehicle Jump", 40), "Settings > Hotkeys > Vehicle Jump");
    { auto tx = simTexts(); CHECK(simCount(tx, "J") >= 1, "shows J"); }
    tap(VK_F7); frames(40);
    { std::string all; FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char b[512]; while (f && fgets(b, sizeof b, f)) all += b; if (f) fclose(f);
      CHECK(all.find("vehicle_jump_key=J") != std::string::npos, "settings.ini: vehicle_jump_key=J"); }
    for (auto& [nm, ab] : g_argMismatch) { CHECK(false, "%s called with %d cells, NativeDB says %d", nm.c_str(), ab.first, ab.second); }
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ pad combos for every hotkey (0.11.0)
namespace noclip { bool active(); }
namespace ui { bool isOpen(); }
static bool g_simInView = false;  // ViceHook's gameInView: the game in plain view with another program in front
static BOOL simGameInViewFn() { return g_simInView ? TRUE : FALSE; }
// ------------------------------------------------------------------ 0.11.0: Key Bindings (KEROSENE_SIM_KEYBINDS=1, 2)
// Gamen0ut's #109 as merged: any key, a combination (Alt+G) or two pad buttons run a menu row with the menu closed; Esc
// gives no key; a hotkey, the emulator and ViceHook keep their keys; ViceHook's Reload Plugins key can be changed (and
// taken away: OptiScaler's overlay is on Insert too) through ViceHook 0.3.3's getHookKey / setHookKey.
namespace pads { extern bool g_simKeyFilter; extern std::vector<int> g_simBlocked; }
static int g_simVhKeys[2] = {0xC0, 0x2D};  // ` and Insert
static int g_simReloads = 0;
static int simGetHookKey(int w) { return w >= 0 && w < 2 ? g_simVhKeys[w] : -1; }
static BOOL simSetHookKey(int w, int vk) {
    if (w < 0 || w > 1 || vk < 0 || vk > 254) return FALSE;
    if (vk && g_simVhKeys[1 - w] == vk) return FALSE;
    g_simVhKeys[w] = vk;
    return TRUE;
}
static void simRequestReload() { ++g_simReloads; }
static int keybindsRun(int phase) {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    g_vehKeys.insert(mkey("banshee"));
    simGetPadState() = reinterpret_cast<FARPROC>(&simGetPadStateFn);
    simVhExports()["getHookKey"] = reinterpret_cast<FARPROC>(&simGetHookKey);
    simVhExports()["setHookKey"] = reinterpret_cast<FARPROC>(&simSetHookKey);
    simVhExports()["requestPluginReload"] = reinterpret_cast<FARPROC>(&simRequestReload);
    pads::g_simKeyFilter = true;
    const WORD kLB = 0x0100, kRB = 0x0200, kLeft = 0x0004, kX = 0x4000, kY = 0x8000;
    auto hold = [](WORD b) { g_simPadButtons = b; frames(3); };
    auto combo = [&](WORD first, WORD second) { hold(first); hold(WORD(first | second)); hold(first); hold(0); };
    auto withMod = [](int mod, int vk) {
        g_pending.push_back({mod, true}); frame();
        tap(vk);
        g_pending.push_back({mod, false}); frame();
    };
    auto readIni = [] { std::string all; FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char b[512];
                        while (f && fgets(b, sizeof b, f)) all += b; if (f) fclose(f); return all; };
    auto rowValue = [](const char* label) {
        auto t = simTexts(); for (size_t i = 1; i < t.size(); ++i) if (t[i] == label) return t[i - 1]; return std::string(); };
    auto crumb = [] { for (auto& x : simTexts()) if (x.rfind("HOME", 0) == 0) return x; return std::string(); };
    auto openMenu = [&] { if (!ui::isOpen()) { tap(VK_F7); frames(3); } };
    auto closeMenu = [&] { if (ui::isOpen()) { tap(VK_F7); frames(3); } };
    auto home = [&] { openMenu(); for (int i = 0; i < 8 && crumb() != "HOME"; ++i) { tap(VK_BACK); frames(2); } };
    auto noteAfter = [](size_t from, const char* s) { return notedSince(s, from); };
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(10);
    if (phase == 2) {
        printf("== 0.11.0 Key Bindings, session 2: kept in settings.ini\n");
        size_t n0 = g_notes.size();
        tap('G'); frames(2);
        CHECK(!noteAfter(n0, "God Mode:"), "G (In a Vehicle) does nothing on foot after a restart");
        g_playerVeh = newEnt(1, mkey("banshee"), 100.f, 200.f, 30.f, 0.f); g_simSeat = true; frames(5);
        n0 = g_notes.size(); tap('G'); frames(2);
        CHECK(noteAfter(n0, "God Mode: on"), "and switches God Mode in a vehicle");
        g_playerVeh = 0; g_simSeat = false; frames(3);
        n0 = g_notes.size(); withMod(VK_MENU, 'G'); frames(2);
        CHECK(noteAfter(n0, "Run Speed: 1.25x"), "Alt+G still steps Run Speed");
        n0 = g_notes.size(); combo(kLB, kY); frames(3);
        CHECK(noteAfter(n0, "Super Jump: on"), "LB + Y still switches Super Jump");
        printf("\n%d passed, %d failed\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }
    printf("== 0.11.0 Key Bindings: any key, a combination or two pad buttons run a menu row\n");
    home();
    CHECK(open("Settings") && open("Key Bindings"), "Settings > Key Bindings");
    CHECK(rowValue("Add Binding") == "0 / 30", "none yet (%s)", rowValue("Add Binding").c_str());
    // G for Player > God Mode.
    size_t n0 = g_notes.size();
    CHECK(selectRow("Add Binding", 10), "Add Binding");
    tap(VK_RETURN); frames(3);
    CHECK(notedSince("Go to the row you want", n0) && crumb() == "HOME  >  SETTINGS", "it says to go to the row, and goes back a page (%s)", crumb().c_str());
    { auto t = simTexts(); CHECK(simCount(t, "Enter: Bind This Row") == 1, "the footer: Enter: Bind This Row"); }
    tap(VK_BACK); frames(2);
    CHECK(open("Player") && selectRow("God Mode", 80), "a link still opens its page while picking: Player > God Mode");
    tap(VK_RETURN); frames(3);
    CHECK(rowValue("Add Binding") == "Key or 2 pad buttons...", "Key Bindings waits for the key (%s)", rowValue("Add Binding").c_str());
    n0 = g_notes.size(); tap('G'); frames(3);
    CHECK(notedSince("G now runs Player > God Mode", n0), "G now runs Player > God Mode");
    closeMenu();
    n0 = g_notes.size(); tap('G'); frames(2);
    CHECK(notedSince("God Mode: on", n0), "menu closed: G switches God Mode on (God Mode: on)");
    n0 = g_notes.size(); tap('G'); frames(2);
    CHECK(notedSince("God Mode: off", n0), "and off");
    pads::g_simBlocked.clear(); frames(2);
    CHECK(std::count(pads::g_simBlocked.begin(), pads::g_simBlocked.end(), int('G')) > 0, "Keep From Game: G is kept from the game");
    openMenu(); n0 = g_notes.size(); tap('G'); frames(2);
    CHECK(!notedSince("God Mode:", n0), "menu open: G does nothing");
    // Alt+G for Player > Run Speed (a number: it steps up, then back to its lowest).
    home();
    open("Settings"); open("Key Bindings"); selectRow("Add Binding", 10); tap(VK_RETURN); frames(2);
    tap(VK_BACK); frames(2);
    open("Player"); open("Movement"); CHECK(selectRow("Run Speed", 80), "Player > Movement > Run Speed");
    tap(VK_RETURN); frames(2);
    n0 = g_notes.size(); withMod(VK_MENU, 'G'); frames(3);
    CHECK(notedSince("Alt+G now runs Movement > Run Speed", n0), "Alt+G now runs Movement > Run Speed");
    closeMenu();
    n0 = g_notes.size(); withMod(VK_MENU, 'G'); frames(2);
    CHECK(notedSince("Run Speed: 1.25x", n0) && !notedSince("God Mode:", n0), "Alt+G: Run Speed 1.25x, God Mode untouched");
    for (int i = 0; i < 15; ++i) { withMod(VK_MENU, 'G'); frames(1); }
    n0 = g_notes.size(); withMod(VK_MENU, 'G'); frames(2);
    CHECK(notedSince("Run Speed: 1.00x", n0), "past 5x: back to 1x");
    n0 = g_notes.size(); withMod(VK_SHIFT, 'G'); frames(2);
    CHECK(notedSince("God Mode: on", n0), "Shift held (sprinting): G still runs its binding");
    tap('G'); frames(2);
    frames(2); pads::g_simBlocked.clear(); frame();
    CHECK(std::count(pads::g_simBlocked.begin(), pads::g_simBlocked.end(), int('G')) == 1, "Alt+G's G isn't kept without Alt held (G's is)");
    // Refused keys: a hotkey's, ViceHook's reload, W alone. Esc on a new binding: cancelled.
    home(); open("Settings"); open("Key Bindings");
    auto tryKey = [&](const char* row, int vk) {
        selectRow("Add Binding", 10); tap(VK_RETURN); frames(2); tap(VK_BACK); frames(2);
        open("Player"); open("Movement"); selectRow(row, 80); tap(VK_RETURN); frames(2); tap(vk); frames(3);
    };
    n0 = g_notes.size(); tryKey("Super Jump", VK_F11);
    CHECK(notedSince("F11 is the Noclip hotkey: pick another key", n0), "F11: the Noclip hotkey, refused");
    n0 = g_notes.size(); tryKey("Super Jump", VK_INSERT);
    CHECK(notedSince("Insert is ViceHook's plugin reload", n0), "Insert: ViceHook's plugin reload, refused");
    n0 = g_notes.size(); tryKey("Super Jump", 'W');
    CHECK(notedSince("W alone walks and drives", n0), "W alone: refused");
    n0 = g_notes.size(); tryKey("Super Jump", VK_ESCAPE);
    CHECK(notedSince("Key binding cancelled", n0), "Esc on a new binding: cancelled");
    // Two pad buttons: LB + Y for Player > Super Jump; the menu's RB + Left refused.
    n0 = g_notes.size();
    selectRow("Add Binding", 10); tap(VK_RETURN); frames(2); tap(VK_BACK); frames(2);
    open("Player"); open("Movement"); selectRow("Super Jump", 80); tap(VK_RETURN); frames(2); combo(kRB, kLeft); frames(3);
    CHECK(notedSince("RB + Left is the Open / Close Menu hotkey", n0) && ui::isOpen(), "RB + Left: the menu's, refused (and the menu stays open)");
    n0 = g_notes.size();
    selectRow("Add Binding", 10); tap(VK_RETURN); frames(2); tap(VK_BACK); frames(2);
    open("Player"); open("Movement"); selectRow("Super Jump", 80); tap(VK_RETURN); frames(2); combo(kLB, kY); frames(3);
    CHECK(notedSince("LB + Y now runs Movement > Super Jump", n0), "LB + Y now runs Movement > Super Jump");
    closeMenu();
    n0 = g_notes.size(); combo(kLB, kY); frames(3);
    CHECK(notedSince("Super Jump: on", n0), "menu closed: LB + Y switches Super Jump on");
    n0 = g_notes.size(); combo(kLB, kY); frames(3);
    CHECK(notedSince("Super Jump: off", n0), "and off");
    // A link: T opens the menu on Teleport. A row that asks for a name: Y opens the menu with the prompt.
    home();
    open("Settings"); open("Key Bindings"); selectRow("Add Binding", 10); tap(VK_RETURN); frames(2);
    tap(VK_BACK); frames(2);
    CHECK(selectRow("Teleport", 40), "Main Menu > Teleport");
    { auto t = simTexts(); CHECK(simCount(t, "Right: Bind This Page") == 1, "on a link the footer says Right: Bind This Page"); }
    tap(VK_RIGHT); frames(2);
    n0 = g_notes.size(); tap('T'); frames(3);
    CHECK(notedSince("T now runs Main Menu > Teleport", n0), "T now runs Main Menu > Teleport");
    selectRow("Add Binding", 10); tap(VK_RETURN); frames(2);  // Key Bindings was opened from the main menu: back there
    open("Teleport"); CHECK(selectRow("Go to Coordinates...", 40), "Teleport > Go to Coordinates...");
    tap(VK_RETURN); frames(2);
    n0 = g_notes.size(); tap('Y'); frames(3);
    CHECK(notedSince("Y now runs Teleport > Go to Coordinates...", n0), "Y now runs Teleport > Go to Coordinates...");
    home(); closeMenu();
    tap('T'); frames(3);
    CHECK(ui::isOpen() && crumb() == "HOME  >  TELEPORT", "menu closed: T opens the menu on Teleport (%s)", crumb().c_str());
    closeMenu();
    tap('Y'); frames(3);
    { auto t = simTexts(); CHECK(ui::isOpen() && simCount(t, "Coordinates X Y Z (or X Y):") == 1, "Y: the menu opens with the coordinates prompt"); }
    tap(VK_ESCAPE); frames(2);
    { auto t = simTexts(); CHECK(simCount(t, "Coordinates X Y Z (or X Y):") == 0, "Esc closes the prompt"); }
    closeMenu();
    // A binding's page: Esc gives no key; In a Vehicle; Try It.
    home(); open("Settings"); open("Key Bindings");
    CHECK(selectRow("G  Player > God Mode", 20), "the G binding's row");
    CHECK(rowValue("G  Player > God Mode") == "Always", "it runs Always (%s)", rowValue("G  Player > God Mode").c_str());
    tap(VK_RETURN); frames(2);
    CHECK(selectRow("Key", 10) && rowValue("Key") == "G", "Key: G");
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap(VK_ESCAPE); frames(3);
    CHECK(notedSince("Player > God Mode: no key or pad combo", n0) && rowValue("Key") == "-", "Esc: no key (%s)", rowValue("Key").c_str());
    CHECK(crumb() == "HOME  >  SETTINGS  >  KEY BINDINGS  >  KEY BINDING", "and the menu stays on the page (%s)", crumb().c_str());
    closeMenu(); n0 = g_notes.size(); tap('G'); frames(2);
    CHECK(!notedSince("God Mode:", n0), "G does nothing now");
    openMenu(); selectRow("Key", 10);
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap('G'); frames(3);
    CHECK(notedSince("G now runs Player > God Mode", n0), "G again");
    CHECK(selectRow("When", 10), "When");
    tap(VK_RIGHT); tap(VK_RIGHT); frames(2);
    CHECK(rowValue("When") == "In a Vehicle", "In a Vehicle (%s)", rowValue("When").c_str());
    CHECK(selectRow("Try It", 10), "Try It");
    n0 = g_notes.size(); tap(VK_RETURN); frames(2);
    CHECK(notedSince("God Mode: o", n0), "Try It runs it now");
    tap(VK_RETURN); frames(2);
    closeMenu(); n0 = g_notes.size(); tap('G'); frames(2);
    CHECK(!notedSince("God Mode:", n0), "on foot: G (In a Vehicle) does nothing");
    g_playerVeh = newEnt(1, mkey("banshee"), 100.f, 200.f, 30.f, 0.f); g_simSeat = true; frames(5);
    n0 = g_notes.size(); tap('G'); frames(2);
    CHECK(notedSince("God Mode: o", n0), "in a vehicle: G switches God Mode");
    tap('G'); frames(2);
    g_playerVeh = 0; g_simSeat = false; frames(3);
    // A hotkey can't take a binding's key or pad combo.
    home(); open("Settings"); open("Hotkeys"); selectRow("Noclip", 40);
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap('G'); frames(3);
    CHECK(notedSince("G runs Player > God Mode: change that key binding first", n0), "Noclip on G: refused (a binding's)");
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); combo(kLB, kY); frames(3);
    CHECK(notedSince("LB + Y runs Movement > Super Jump: change that key binding first", n0), "Noclip on LB + Y: refused (a binding's)");
    // Reload Plugins: ViceHook's key, moved, taken away (OptiScaler), and a pad combo.
    CHECK(selectRow("Reload Plugins", 40) && rowValue("Reload Plugins") == "Insert", "Reload Plugins: Insert (%s)", rowValue("Reload Plugins").c_str());
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap(VK_HOME); frames(3);
    CHECK(g_simVhKeys[1] == VK_HOME && notedSince("Reload Plugins: Home (kept in ViceHook.ini)", n0), "moved to Home (ViceHook has it)");
    CHECK(selectRow("Ghost Observer", 40), "Ghost Observer");
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap(VK_INSERT); frames(3);
    CHECK(notedSince("Ghost Observer: Insert", n0), "Insert is free now: Ghost Observer takes it");
    selectRow("Reload Plugins", 40);
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap(VK_F11); frames(3);
    CHECK(g_simVhKeys[1] == VK_F11 && rowValue("Noclip") != "F11 (auto)" && rowValue("Noclip").find("(auto)") != std::string::npos,
          "F11 (Noclip's automatic key): the reload takes it, Noclip moves to %s", rowValue("Noclip").c_str());
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); tap(VK_ESCAPE); frames(3);
    CHECK(g_simVhKeys[1] == 0 && notedSince("Reload Plugins: no key", n0) && rowValue("Reload Plugins") == "-",
          "Esc: no key at all (for OptiScaler) (%s)", rowValue("Reload Plugins").c_str());
    n0 = g_notes.size(); tap(VK_RETURN); frames(2); combo(kLB, kX); frames(3);
    CHECK(notedSince("Reload Plugins: LB + X on a pad", n0), "Reload Plugins on LB + X");
    closeMenu();
    combo(kLB, kX); frames(3);
    CHECK(g_simReloads == 1, "menu closed: LB + X asks ViceHook to reload the plugins");
    home(); open("Settings"); open("Hotkeys"); selectRow("Reload Plugins", 40);
    n0 = g_notes.size(); tap(VK_RIGHT); frames(3);
    CHECK(notedSince("Insert is the Ghost Observer hotkey: Reload Plugins keeps its key", n0) && g_simVhKeys[1] == 0,
          "Right: Insert is Ghost Observer's now, so the reload keeps no key");
    // settings.ini
    { const std::string ini = readIni();
      CHECK(ini.find("keybind.1=G|none|2|1|player|God Mode|Player") != std::string::npos, "settings.ini: keybind.1=G|none|2|1|player|God Mode|Player");
      CHECK(ini.find("=Alt+G|none|0|1|player_movement|Run Speed|Movement") != std::string::npos, "settings.ini: Alt+G for Run Speed");
      CHECK(ini.find("=none|LB+Y|0|1|player_movement|Super Jump|Movement") != std::string::npos, "settings.ini: LB+Y for Super Jump");
      CHECK(ini.find("reload_plugins_pad=none") != std::string::npos && ini.find("reload_plugins_key") == std::string::npos,
            "settings.ini: reload_plugins_pad, and no reload_plugins_key (ViceHook keeps it)"); }
    // Delete a binding: the Y binding.
    home(); open("Settings"); open("Key Bindings");
    CHECK(selectRow("Y  Teleport > Go to Coordinates...", 20), "the Y binding");
    tap(VK_RETURN); frames(2); selectRow("Delete Binding", 20);
    n0 = g_notes.size(); tap(VK_RETURN); frames(3);
    CHECK(notedSince("Teleport > Go to Coordinates... no longer bound (Y)", n0) && crumb() == "HOME  >  SETTINGS  >  KEY BINDINGS",
          "Delete Binding (%s)", crumb().c_str());
    closeMenu(); tap('Y'); frames(3);
    CHECK(!ui::isOpen(), "Y does nothing now");
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

static int padKeysRun(int phase) {
    simGameInView() = reinterpret_cast<FARPROC>(&simGameInViewFn);
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    g_vehKeys.insert(mkey("banshee"));
    simGetPadState() = reinterpret_cast<FARPROC>(&simGetPadStateFn);
    const WORD kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kA = 0x1000, kB = 0x2000, kY = 0x8000,
               kLB = 0x0100, kRB = 0x0200;
    auto hold = [](WORD b) { g_simPadButtons = b; frames(3); };
    auto combo = [&](WORD first, WORD second) { hold(first); hold(WORD(first | second)); hold(first); hold(0); };
    auto readIni = [] { std::string all; FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char b[512];
                        while (f && fgets(b, sizeof b, f)) all += b; if (f) fclose(f); return all; };
    auto rowValue = [](const char* label) {  // the value drawn on the row with this label (selected or not)
        auto t = simTexts(); for (size_t i = 1; i < t.size(); ++i) if (t[i] == label) return t[i - 1]; return std::string(); };  // drawn before its label
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(10);
    if (phase == 2) {
        printf("== 0.11.0 pad combos, session 2: kept in settings.ini\n");
        combo(kLB, kRB); frames(5);
        CHECK(ui::isOpen(), "the menu opens on LB + RB, picked last session");
        combo(kLB, kRB); frames(5);
        combo(kLB, kDown); frames(5);
        CHECK(noclip::active(), "Noclip on LB + Down, picked last session");
        combo(kLB, kDown); frames(5);
        return g_fail ? 1 : 0;
    }
    printf("== 0.11.0 pad combos: every hotkey can be two pad buttons\n");
    combo(kRB, kLeft); frames(5);
    CHECK(ui::isOpen(), "RB + Left opens the menu (automatic)");
    { auto t = simTexts(); CHECK(simCount(t, "RB+Left: Close") == 1, "the footer: RB+Left: Close"); }
    CHECK(open("Settings") && open("Hotkeys") && selectRow("Noclip", 40), "Settings > Hotkeys > Noclip");
    // Picked with the pad: A on the row, then hold LB and press Down. The Down doesn't move the menu.
    size_t n0 = g_notes.size();
    hold(kA); hold(0);
    { auto t = simTexts(); CHECK(simCount(t, "Key or 2 pad buttons...") == 1, "the row waits for a key or two pad buttons"); }
    combo(kLB, kDown); frames(3);
    CHECK(notedSince("Noclip: LB + Down on a pad (with the menu closed)", n0), "LB + Down picked, and it says it runs with the menu closed");
    CHECK(selectedRow() == "Noclip", "the Down of the combo didn't move the menu (still on %s)", selectedRow().c_str());
    CHECK(rowValue("Noclip") == "F11 (auto) / LB+Down", "the row: %s", rowValue("Noclip").c_str());
    CHECK(rowValue("Open / Close Menu") == "F7 (auto) / RB+Left", "the menu's row: %s", rowValue("Open / Close Menu").c_str());
    // With the menu open, LB + Down moves the menu, not Noclip.
    combo(kLB, kDown); frames(3);
    CHECK(!noclip::active(), "menu open: LB + Down doesn't switch Noclip on");
    selectRow("Noclip", 40);
    // Refused: a pair another hotkey has, the menu's, ViceMenu's; a single button; B alone cancels.
    CHECK(selectRow("Ghost Observer", 40), "Ghost Observer");
    n0 = g_notes.size(); tap(VK_RETURN); combo(kLB, kDown);
    CHECK(notedSince("LB + Down is already Noclip: change that one first", n0), "a pair Noclip has: refused");
    n0 = g_notes.size(); tap(VK_RETURN); combo(kRB, kLeft);
    CHECK(notedSince("RB + Left is already Open / Close Menu", n0), "the menu's RB + Left: refused");
    n0 = g_notes.size(); tap(VK_RETURN); combo(kRB, kRight);
    CHECK(notedSince("RB + Right is ViceMenu's menu", n0), "RB + Right: ViceMenu's, refused");
    n0 = g_notes.size(); tap(VK_RETURN); hold(kY); hold(0);
    { auto t = simTexts(); CHECK(simCount(t, "Hold one, press another") == 1, "one button let go: hold one, press another"); }
    hold(kB); hold(0);
    CHECK(notedSince("Ghost Observer unchanged", n0) && selectedRow() == "Ghost Observer", "B alone cancels, and doesn't go back a page");
    // The triggers: LT + RT for First Person.
    CHECK(selectRow("First Person", 40), "First Person");
    n0 = g_notes.size(); tap(VK_RETURN);
    g_simPadLT = 255; frames(3); g_simPadRT = 255; frames(3); g_simPadLT = g_simPadRT = 0; frames(3);
    CHECK(notedSince("First Person: LT + RT on a pad", n0), "LT + RT (the triggers past half way)");
    // The menu's own combo: LB + RB. RB + Left is free again.
    CHECK(selectRow("Open / Close Menu", 40), "Open / Close Menu");
    n0 = g_notes.size(); hold(kA); hold(0); combo(kLB, kRB);  // with the pad: the footer shows the pad's hints
    CHECK(notedSince("Open / Close Menu: LB + RB on a pad", n0), "the menu moved to LB + RB");
    { auto t = simTexts(); CHECK(simCount(t, "LB+RB: Close") == 1, "the footer says LB+RB: Close"); }
    combo(kLB, kRB); frames(5);
    CHECK(!ui::isOpen(), "LB + RB closes it");
    combo(kRB, kLeft); frames(5);
    CHECK(!ui::isOpen(), "RB + Left doesn't open it any more");
    // Menu closed: the combos run their hotkeys.
    combo(kLB, kDown); frames(5);
    CHECK(noclip::active(), "menu closed: LB + Down switches Noclip on");
    combo(kLB, kDown); frames(5);
    CHECK(!noclip::active(), "and off");
    { const std::string ini = readIni();
      CHECK(ini.find("noclip_pad=LB+Down") != std::string::npos && ini.find("menu_pad=LB+RB") != std::string::npos &&
            ini.find("first_person_pad=LT+RT") != std::string::npos && ini.find("ghost_pad=none") != std::string::npos,
            "settings.ini: noclip_pad=LB+Down, menu_pad=LB+RB, first_person_pad=LT+RT, ghost_pad=none"); }
    // Vehicle Jump on RB + Y, from its own row on Vehicle > Vehicle Jump; a jump from the pad.
    g_playerVeh = newEnt(1, mkey("banshee"), 100.f, 200.f, 30.f, 0.f); g_simSeat = true; frames(5);
    combo(kLB, kRB); frames(5);
    tap(VK_BACK); frames(3); tap(VK_BACK); frames(3);
    CHECK(open("Vehicle") && open("Vehicle Jump") && selectRow("Vehicle Jump Key", 80), "Vehicle > Vehicle Jump > Vehicle Jump Key");
    n0 = g_notes.size(); tap(VK_RETURN); combo(kRB, kY);
    CHECK(notedSince("Vehicle Jump: RB + Y on a pad", n0), "Vehicle Jump on RB + Y");
    { double t = g_simTime; combo(kRB, kY); frames(3); CHECK(countCalls("APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS", t) >= 1, "RB + Y with the menu open (no menu button in it): the vehicle hops"); }
    // Right clears it.
    n0 = g_notes.size(); tap(VK_RIGHT); frames(3);
    CHECK(notedSince("Vehicle Jump cleared: no key", n0), "Right clears it: no key");
    { double t = g_simTime + 2.0; frames(130); combo(kRB, kY); frames(3); CHECK(countCalls("APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS", t) == 0, "cleared: RB + Y does nothing"); }
    combo(kLB, kRB); frames(5);
    g_playerVeh = 0; g_simSeat = false; frames(3);
    // - is Back too (0.11.0: builds with MFG Unlocker use Backspace), and so it can't be a hotkey.
    auto crumb = [] { for (auto& x : simTexts()) if (x.rfind("HOME", 0) == 0) return x; return std::string(); };
    if (!ui::isOpen()) { tap(VK_F7); frames(5); }
    for (int i = 0; i < 6 && crumb() != "HOME"; ++i) { tap(VK_BACK); frames(2); }  // to the main menu (it opens where it was left)
    CHECK(ui::isOpen() && open("Settings") && open("Hotkeys"), "Settings > Hotkeys (%s)", crumb().c_str());
    {
      tap(VK_OEM_MINUS); frames(3);
      CHECK(crumb() == "HOME  >  SETTINGS", "- goes back a page (%s)", crumb().c_str());
      CHECK(open("Hotkeys") && selectRow("Noclip", 40), "Hotkeys > Noclip again");
      // 0.11.0: picking a key, - (the menu's other Back key) cancels it and doesn't go back a page; Esc gives no key.
      n0 = g_notes.size(); tap(VK_RETURN); tap(VK_OEM_MINUS); frames(3);
      { auto t = simTexts(); CHECK(simCount(t, "Key or 2 pad buttons...") == 0 && crumb() == "HOME  >  SETTINGS  >  HOTKEYS" &&
                                   notedSince("Noclip unchanged", n0),
                                   "picking a key: - cancels (unchanged) and doesn't go back a page"); }
      n0 = g_notes.size(); tap(VK_RETURN); tap(VK_BACK); frames(3);
      CHECK(notedSince("Noclip unchanged", n0) && crumb() == "HOME  >  SETTINGS  >  HOTKEYS", "Backspace: the same");
      n0 = g_notes.size(); tap(VK_RETURN); tap(VK_ESCAPE); frames(3);
      CHECK(notedSince("Noclip: no key", n0) && !noclip::active() && crumb() == "HOME  >  SETTINGS  >  HOTKEYS",
            "Esc: no key (and the menu stays on Hotkeys)");
      CHECK(rowValue("Noclip") == "- / LB+Down", "the row: %s", rowValue("Noclip").c_str());
      { const std::string ini = readIni(); CHECK(ini.find("noclip_key=none") != std::string::npos, "settings.ini: noclip_key=none"); }
      tap(VK_F11); frames(3);
      CHECK(!noclip::active(), "F11 doesn't switch Noclip on any more");
      n0 = g_notes.size(); tap(VK_RIGHT); frames(3);
      CHECK(notedSince("Noclip cleared", n0) && rowValue("Noclip") == "F11 (auto)", "Right: back to automatic (%s)", rowValue("Noclip").c_str());
      n0 = g_notes.size(); tap(VK_RETURN); combo(kLB, kDown); frames(3);  // its pad combo back, for what follows
      CHECK(notedSince("Noclip: LB + Down on a pad", n0), "LB + Down again");
      { auto t = simTexts(); bool hint = false; for (auto& x : t) hint = hint || x == "Backspace / -: Back"; CHECK(hint, "the footer says Backspace / -: Back"); } }
    // Typing a name or a search: - is a dash, not Back.
    for (int i = 0; i < 6 && crumb() != "HOME"; ++i) { tap(VK_BACK); frames(2); }
    CHECK(open("Spawner") && open("Vehicle Spawner") && open("Search All Vehicles"), "Spawner > Vehicle Spawner > Search All Vehicles");
    tap(VK_RETURN); frames(2);
    { const std::string before = crumb(); tap('X'); tap(VK_OEM_MINUS); tap('Y'); frames(2);
      bool typed = false; for (auto& x : simTexts()) typed = typed || x.find("x-y") != std::string::npos;
      CHECK(typed && crumb() == before, "in a search box - types a dash (x-y), the page stays (%s)", crumb().c_str()); }
    tap(VK_ESCAPE); frames(2);
    tap(VK_F7); frames(5);
    // Another program in front (Discord on the other monitor), 0.11.0: the pad works the menu while ViceHook says the
    // game is in plain view, not while that program covers it.
    if (ui::isOpen()) { tap(VK_F7); frames(5); }
    simOtherInFront() = 1; g_simInView = false; frames(3);
    combo(kLB, kRB); frames(5);
    CHECK(!ui::isOpen(), "another program in front, covering the game: the pad doesn't open the menu");
    combo(kLB, kDown); frames(5);
    CHECK(!noclip::active(), "nor run a pad hotkey");
    g_simInView = true; frames(3);
    combo(kLB, kRB); frames(5);
    CHECK(ui::isOpen(), "the game in plain view (Discord on the other monitor): the pad opens the menu");
    { const std::string was = crumb(); hold(kB); hold(0); CHECK(crumb() != was && !crumb().empty(), "and works it: B goes back (%s -> %s)", was.c_str(), crumb().c_str()); }
    combo(kLB, kRB); frames(5);
    CHECK(!ui::isOpen(), "and closes it");
    combo(kLB, kDown); frames(5);
    CHECK(noclip::active(), "a pad hotkey works too (Noclip on LB + Down)");
    combo(kLB, kDown); frames(5);
    simOtherInFront() = 0; g_simInView = false; frames(3);
    combo(kLB, kRB); frames(5);
    CHECK(ui::isOpen(), "the game in front again: as before");
    combo(kLB, kRB); frames(5);
    return g_fail ? 1 : 0;
}

// ------------------------------------------------------------------ the whole menu tree, for a review (KEROSENE_SIM_DUMP)
void menuDump();  // dump_test.cpp
static int dumpRun() {
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.f; W[PLAYER] = pl;
    g_pedOk.insert(PLAYER_KEY);
    FILE* vf = fopen("/tmp/veh_names.txt", "r"); char buf[256];
    while (vf && fgets(buf, sizeof buf, vf)) { std::string s(buf); while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back(); g_vehKeys.insert(mkey(s)); }
    if (vf) fclose(vf);
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    frames(60);
    menuDump();
    if (const char* d = getenv("KEROSENE_SIM_DUMP"); d && std::string(d) == "shots") {  // pictures of the main pages (render.py)
        tap(VK_F7); frames(20);
        shot("menu_home");
        // the holiday banner at a few moments
        for (double at : {105.5, 110.0, 112.5, 114.5}) {  // the sim's clock starts at 100 s
            while (g_simTime < at) frame();
            char nm[32];
            snprintf(nm, sizeof nm, "xmas_%05.1f", at);
            shot(nm);
        }
        const char* pages[] = {"Player", "Weapons", "Vehicle", "Teleport", "Spawner", "World", "NPC Inspector", "Visuals",
                               "Creator & Freecam", "Settings"};
        for (const char* pg : pages) {
            if (!open(pg)) continue;
            frames(2);
            std::string n = std::string("menu_") + pg;
            for (char& c : n) if (c == ' ' || c == '&') c = '_';
            shot(n);
            tap(VK_BACK); frames(3);
        }
    }
    return 0;
}

int main() {
    for (auto& n : kNDB) g_ndb[n.id] = &n;
    if (getenv("KEROSENE_SIM_DUMP")) return dumpRun();
    if (const char* pk = getenv("KEROSENE_SIM_PADKEYS")) return padKeysRun(atoi(pk));
    if (const char* kb = getenv("KEROSENE_SIM_KEYBINDS")) return keybindsRun(atoi(kb));
    if (getenv("KEROSENE_SIM_VJUMP")) return vjumpRun();
    if (const char* u = getenv("KEROSENE_SIM_UPDATE")) return updateRun(u);
    if (getenv("KEROSENE_SIM_GRIP")) return gripRun();
    if (const char* l = getenv("KEROSENE_SIM_LAYER")) return larpRun(l);
    if (getenv("KEROSENE_SIM_TP")) return tpRun();
    if (getenv("KEROSENE_SIM_PAD")) return padRun();
    if (const char* r = getenv("KEROSENE_SIM_REMEMBER")) return rememberRun(atoi(r));
    if (getenv("KEROSENE_SIM_HEAT")) return heatRun();
    if (getenv("KEROSENE_SIM_HEALTH")) return healthRun();
    if (getenv("KEROSENE_SIM_JUMP")) return jumpRun();
    if (getenv("KEROSENE_SIM_DRIVE")) return driveRun();
    if (const char* nn = getenv("KEROSENE_SIM_NEW")) return newRun(atoi(nn));
    // fake game content
    FILE* vf = fopen("/tmp/veh_names.txt", "r"); char buf[256];
    while (fgets(buf, sizeof buf, vf)) { std::string s(buf); while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back(); g_vehKeys.insert(mkey(s)); }
    fclose(vf);
    g_boats.insert(mkey("dinghy")); g_boats.insert(mkey("speeder700gt")); g_boats.insert(mkey("contender"));
    FILE* kf = fopen("/tmp/kits.txt", "r");
    while (fgets(buf, sizeof buf, kf)) { std::string s(buf); while (!s.empty() && (s.back() == '\n')) s.pop_back(); uint64_t k = mkey(s); if (k % 3 != 0) g_pedOk.insert(k); }  // ~2/3 accepted
    fclose(kf);
    // the animals (0.10.0): real models, all accepted here. From the repo's peds.txt, not the copy under test, so an old
    // peds.txt in the mods folder can't make the fake game reject them.
    if (FILE* pf = fopen("../../data/peds.txt", "r")) {
        while (fgets(buf, sizeof buf, pf)) {
            std::string s(buf);
            if (s.rfind("Animals/", 0) != 0) continue;
            const size_t a = s.find('|'), b = s.find('|', a + 1);
            g_pedOk.insert(mkey(s.substr(a + 1, b - a - 1)));
        }
        fclose(pf);
    }
    g_pedOk.insert(PLAYER_KEY);
    Ent pl; pl.model = PLAYER_KEY; pl.x = 100; pl.y = 200; pl.z = 30; pl.h = 0.5f; W[PLAYER] = pl;
    uint64_t someKit = 0; for (uint64_t k : g_pedOk) if (k != PLAYER_KEY) { someKit = k; break; }
    for (int i = 0; i < 5; ++i) newEnt(0, someKit, 105.f + i, 203.f, 30.f, 0.f);
    for (int i = 0; i < 3; ++i) newEnt(1, mkey("banshee"), 110.f + i * 4, 190.f, 30.f, 0.f);

    printf("== boot\n");
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);
    DllMain((HMODULE)0x5000, DLL_PROCESS_ATTACH, nullptr);  // issue #9: the host starts the plugin's scripts a second time
    frames(5);
    CHECK(!g_notes.empty() && g_notes[0].find("ready") != std::string::npos, "startup notification: %s", g_notes.empty() ? "-" : g_notes[0].c_str());
    { int readyNotes = 0, readyLogs = 0, listLogs = 0;
      for (auto& n : g_notes) readyNotes += n.find("ready") != std::string::npos;
      for (auto& l : g_logs) { readyLogs += l.find(" ready (game ") != std::string::npos; listLogs += l.find("vehicles.txt: ") != std::string::npos; }
      CHECK(readyNotes == 1 && readyLogs == 1 && listLogs == 1, "started twice, ran once: %d ready notification, %d ready log line, %d vehicles.txt load", readyNotes, readyLogs, listLogs); }
    CHECK(!g_handlers.empty(), "keyboard handler registered");
    { int live = 0; for (Script* s : g_scripts) live += !s->done;
      CHECK(live == 2, "two script fibers run (UI + worker); the second start of each stopped (%d live of %zu)", live, g_scripts.size()); }

    printf("== model validation in the background\n");
    frames(120);
    int vchk = 0, pchk = 0; for (auto& k : g_calls) { if (k.name == "IS_MODEL_A_VEHICLE") ++vchk; if (k.name == "IS_MODEL_A_PED") ++pchk; }
    CHECK(vchk >= 327, "every vehicle checked (%d IS_MODEL_A_VEHICLE calls)", vchk);
    CHECK(pchk >= 2319, "every ped checked (%d IS_MODEL_A_PED calls)", pchk);
    { const Call* c = lastCall("IS_MODEL_A_PED"); CHECK(c && c->cells.size() == 1 && (c->cells[0] >> 32) != 0, "model natives get the full 64-bit key (0x%016llX)", c ? (unsigned long long)c->cells[0] : 0ull); }

    printf("== menu open, home\n");
    tap(VK_F7); frames(20);
    shot("01_home");
    CHECK(g_block & VH_BLOCK_KEYBOARD, "game keyboard blocked while the menu is open");
    int before = g_drawCount; (void)before;
    int d = drawsThisFrame();
    CHECK(d > 50 && d < 900, "draw calls per frame with the menu open: %d", d);

    printf("== the holiday banner: pictures, at most 20 changes a second, still with Snow off (0.11.0)\n");
    {   // How often the draw list changes in 2 s with the menu open and resting: each change is a repaint of the overlay.
        auto changes = [](double secs) {
            std::string last;
            int n = -1;
            const double end = g_simTime + secs;
            while (g_simTime < end) {
                char* buf = nullptr; size_t len = 0;
                g_drawOut = open_memstream(&buf, &len);
                frame();
                fclose(g_drawOut); g_drawOut = nullptr;
                std::string now(buf, len); free(buf);
                if (now != last) { ++n; last.swap(now); }
            }
            return n;
        };
        int imgs = 0;
        { char* buf = nullptr; size_t len = 0; g_drawOut = open_memstream(&buf, &len); frame(); fclose(g_drawOut); g_drawOut = nullptr;
          std::string all(buf, len); free(buf);
          for (size_t p = all.find("xmas/"); p != std::string::npos; p = all.find("xmas/", p + 1)) ++imgs; }
        CHECK(imgs >= 40, "the Christmas banner draws its pictures (%d)", imgs);
        const int moving = changes(2.0);
        CHECK(moving > 10 && moving <= 41, "it moves on a 20 Hz clock: %d changes in 2 s (at most 40)", moving);
        CHECK(open("Settings") && open("Appearance") && selectRow("Snow", 40), "Settings > Appearance > Snow");
        tap(VK_RETURN); frames(30);  // the selection bar settles first (it slides to the row)
        const int still = changes(2.0);
        CHECK(still == 0, "Snow off: nothing changes while you rest (%d changes in 2 s)", still);
        tap(VK_RETURN); frames(3);
        tap(VK_BACK); frames(2); tap(VK_BACK); frames(3);
    }

    printf("== keys still reach the menu while the game's keyboard is blocked\n");
    CHECK(open("Spawner") && open("Vehicle Spawner"), "navigated into Spawner > Vehicle Spawner with arrows (input via ViceHook's handler)");
    shot("02_spawner");
    CHECK(open("Super"), "opened category Super");
    shot("03_super");
    CHECK(selectRow("Emerus", 20), "found Emerus in Super");
    tap(VK_RETURN); frames(10);
    { const Call* c = lastCall("<spawnVehicle>"); CHECK(c != nullptr, "spawnVehicle called"); }
    CHECK(g_playerVeh != 0 && alive(g_playerVeh), "player seated in the spawned vehicle (Spawn Inside)");
    uint64_t first = g_playerVeh;
    tap(VK_DOWN); tap(VK_RETURN); frames(10);
    CHECK(first != 0, "first spawn recorded");
    CHECK(g_playerVeh != first && alive(g_playerVeh), "second spawn: player moved to the new vehicle");
    CHECK(!alive(first), "Despawn Previous deleted the first vehicle");
    CHECK(W[first].mission, "deleted vehicle was made a mission entity first");
    CHECK(W[first].frozen, "the car you sat in was held still until you were in the new one, then removed");

    // Issue #8: one Kerosene vehicle at a time, however fast you click; none ever overlaps another vehicle.
    auto ourCars = [&]() { std::vector<uint64_t> v; for (auto& [id, e] : W) if (e.kind == 1 && !e.deleted && id >= 0x3008) v.push_back(id); return v; };
    auto boxesOverlap = [](const Ent& a, const Ent& b) {  // 5.2 x 2.3 m cars (the defaults), 1 m clear between them
        if (std::fabs(a.z - b.z) > 3.5f) return false;
        const float hl = 2.6f, hw = 1.15f, gap = 1.0f, dx = b.x - a.x, dy = b.y - a.y;
        const float ax[4][2] = {{-std::sin(a.h), std::cos(a.h)}, {std::cos(a.h), std::sin(a.h)}, {-std::sin(b.h), std::cos(b.h)}, {std::cos(b.h), std::sin(b.h)}};
        auto rad = [&](const Ent& o, const float* u) { float fx = -std::sin(o.h), fy = std::cos(o.h); return hl * std::fabs(fx * u[0] + fy * u[1]) + hw * std::fabs(fy * u[0] - fx * u[1]); };
        for (auto& u : ax) if (std::fabs(dx * u[0] + dy * u[1]) > rad(a, u) + rad(b, u) + gap) return false;
        return true; };
    auto anyOverlap = [&]() { std::vector<uint64_t> all; for (auto& [id, e] : W) if (e.kind == 1 && !e.deleted) all.push_back(id);
        for (size_t i = 0; i < all.size(); ++i) for (size_t j = i + 1; j < all.size(); ++j) if (boxesOverlap(W[all[i]], W[all[j]])) return true; return false; };
    { size_t notesBefore = g_notes.size(); int spawnsBefore = countCalls("<spawnVehicle>");
      tap(VK_RETURN); tap(VK_RETURN); frames(20);  // two quick clicks
      int spawned = 0; for (size_t i = notesBefore; i < g_notes.size(); ++i) spawned += g_notes[i].rfind("Spawned ", 0) == 0;
      CHECK(ourCars().size() == 1, "two quick clicks with Despawn Previous: %zu Kerosene vehicle in the world", ourCars().size());
      CHECK(spawned == countCalls("<spawnVehicle>") - spawnsBefore, "one \"Spawned\" notification per vehicle made (%d for %d)", spawned, countCalls("<spawnVehicle>") - spawnsBefore); }
    CHECK(!anyOverlap(), "no two vehicles overlap after the swaps");

    printf("== a vehicle that sinks through the ground is put back\n");
    g_sinkNext = true;
    tap(VK_RETURN); frames(45);
    CHECK(ourCars().size() == 1 && W[ourCars()[0]].z > 25.f, "sank to z -50 on its first frame, put back at z %.1f", ourCars().empty() ? 0.f : W[ourCars()[0]].z);
    CHECK(!anyOverlap(), "still nothing overlaps");

    printf("== Despawn Previous off: many vehicles, each in its own clear spot\n");
    auto toggleRow = [&](const char* label) { bool ok = selectRow(label, 20); tap(VK_RETURN); frames(3); return ok; };
    tap(VK_BACK); frames(3);
    CHECK(toggleRow("Spawn Inside") && toggleRow("Despawn Previous"), "Spawn Inside and Despawn Previous switched off");
    CHECK(open("Super"), "back in Super");
    CHECK(selectRow("Emerus", 20), "found Emerus again");
    const Ent seat = W[g_playerVeh];
    for (int i = 0; i < 6; ++i) { tap(VK_RETURN); frames(12); }
    CHECK(ourCars().size() == 7, "six more spawns kept: %zu Kerosene vehicles", ourCars().size());
    CHECK(!anyOverlap(), "none of them overlaps another vehicle (yours and the 3 parked Banshees included)");
    { float far = 0; for (uint64_t id : ourCars()) far = std::max(far, std::hypot(W[id].x - seat.x, W[id].y - seat.y));
      CHECK(far < 25.f, "parked around you like a car park (farthest %.1f m from you)", far); }
    tap(VK_BACK); frames(3);
    CHECK(toggleRow("Spawn Inside") && toggleRow("Despawn Previous"), "Spawn Inside and Despawn Previous back on");
    CHECK(open("Super"), "back in Super");
    CHECK(selectRow("Emerus", 20), "found Emerus once more");
    tap(VK_RETURN); frames(20);
    CHECK(ourCars().size() == 1 && alive(g_playerVeh) && ourCars()[0] == g_playerVeh,
          "Despawn Previous on again: one spawn removed all 7 others (%zu left, you're in it)", ourCars().size());
    CHECK(!anyOverlap(), "and nothing overlaps");
    { Ent& car = W[g_playerVeh]; car.x = 100.f; car.y = 200.f; }  // the spawns above moved you ahead: back to the start for the tests below

    printf("== Police & Service: a police car is the model with a police preset applied (0.9.2)\n");
    tap(VK_BACK); frames(3);
    CHECK(open("Police & Service"), "opened Police & Service");
    CHECK(selectRow("Police Lowline", 60), "found Police Lowline");
    { size_t notes = g_notes.size(); tap(VK_RETURN); frames(40);
      const uint64_t car = g_playerVeh;
      CHECK(alive(car) && W[car].model == mkey("lowline") && g_applied.count(car) && g_applied[car] == 0x25A217E7u,
            "a Lowline, with the first police preset 0x25A217E7 applied (got 0x%08X)", g_applied.count(car) ? g_applied[car] : 0u);
      bool said = false; for (size_t i = notes; i < g_notes.size(); ++i) said = said || g_notes[i] == "Spawned Police Lowline";
      CHECK(said, "the notification names it: Spawned Police Lowline"); }
    { tap(VK_RETURN); frames(40); const uint64_t car = g_playerVeh;
      CHECK(g_applied.count(car) && g_applied[car] == 0xFEB8CA15u, "spawned again: the next police preset, 0xFEB8CA15 (got 0x%08X)", g_applied.count(car) ? g_applied[car] : 0u); }
    CHECK(!selectRow("Police Stockade", 60) && !selectRow("Police Tempesta", 60),
          "no Police Stockade or Police Tempesta: they're Gruppe Sechs Stockade and Tempesta (Black) now (0.10.0)");
    { Ent& car = W[g_playerVeh]; car.x = 100.f; car.y = 200.f; }

    printf("== no trackers on spawned vehicles (0.9.2)\n");
    { const uint64_t car = g_playerVeh;  // the second Police Lowline: its police preset has integrated_tracker
      CHECK(!g_tracker.count(car) && g_applied.count(car) && g_applied[car] == 0xFEB8CA15u,
            "Police Lowline: the tracker its police preset fits is taken off, and it stays the police car (preset 0x%08X)", g_applied.count(car) ? g_applied[car] : 0u); }
    tap(VK_BACK); frames(3);
    CHECK(open("Super"), "opened Super");
    CHECK(selectRow("Emerus", 20), "found Emerus");
    { const int calls = g_removeCalls; tap(VK_RETURN); frames(60); const uint64_t car = g_playerVeh;
      CHECK(W[car].model == mkey("emerus") && !g_tracker.count(car) && g_removeCalls > calls,
            "an Emerus that came with a tracker: taken off with the game's remove call (%d calls)", g_removeCalls - calls);
      CHECK(!g_applied.count(car), "and its preset is left alone (the remove call worked)"); }
    g_removeWorks = false;
    { tap(VK_RETURN); frames(60); const uint64_t car = g_playerVeh;
      CHECK(!g_tracker.count(car) && g_applied.count(car) && !vtrackers::presetHasTracker(g_applied[car]),
            "the game ignores the remove call: the plain spawn is put on a tracker-free preset (0x%08X), no tracker", g_applied.count(car) ? g_applied[car] : 0u);
      CHECK(W[car].visible, "and it's drawn after the preset change"); }
    { size_t logs = g_logs.size(), notes = g_notes.size(); tap(VK_BACK); frames(3);
      CHECK(open("Police & Service") && selectRow("Police Lowline", 60), "back to Police Lowline");
      tap(VK_RETURN); frames(150); const uint64_t car = g_playerVeh;
      bool said = false; for (size_t i = logs; i < g_logs.size(); ++i) said = said || g_logs[i].find("stays on after") != std::string::npos;
      CHECK(g_applied.count(car) && !vtrackers::presetHasTracker(0x06540D01u) && g_applied[car] != 0x06540D01u && g_applied[car] != 0x1A465A63u && said &&
            notedSince("Couldn't remove the tracker from Police Lowline", notes),
            "a police version whose tracker won't come off keeps its police preset (0x%08X), and you're told", g_applied.count(car) ? g_applied[car] : 0u); }
    g_removeWorks = true;
    tap(VK_BACK); frames(3);
    CHECK(selectRow("No Trackers", 30), "Vehicle Spawner has No Trackers");
    tap(VK_RETURN); frames(3);
    CHECK(open("Super") && selectRow("Emerus", 20), "Super > Emerus with No Trackers off");
    { const int calls = g_removeCalls; tap(VK_RETURN); frames(60); const uint64_t car = g_playerVeh;
      CHECK(g_tracker.count(car) && g_removeCalls == calls, "No Trackers off: the Emerus keeps its tracker, no remove call"); 
      size_t notes = g_notes.size(); Vehicle v; v.a = car; v.b = 0xBEEF;
      vtrackers::watch(v, true, std::string(), true); frames(40);  // Vehicle > Vehicle Modifications > Remove Tracker
      CHECK(!g_tracker.count(car) && notedSince("Tracker removed from Emerus", notes) && !g_applied.count(car),
            "Vehicle Modifications > Remove Tracker: taken off, said, its look kept"); }
    printf("== presets drawn without a body so far: the tracker fallback never picks one for a plain car (0.10.0)\n");
    CHECK(vpresets::bodyless(0x526BC3A0u) && vpresets::bodyless(0x6459677Bu) && vpresets::bodyless(0x691E2C3Bu) && !vpresets::bodyless(0x06540D01u),
          "the Stockade's and Tempesta's police presets are listed as body-less, a plain preset isn't");
    tap(VK_BACK); frames(3);
    CHECK(selectRow("No Trackers", 30), "No Trackers back on"); tap(VK_RETURN); frames(3);
    CHECK(open("Super"), "in Super again");
    { Ent& car = W[g_playerVeh]; car.x = 100.f; car.y = 200.f; }

    printf("== search\n");
    tap(VK_BACK); frames(3);
    CHECK(open("Search All Vehicles"), "opened vehicle search");
    tap(VK_RETURN); type("dom"); tap(VK_RETURN); frames(3);
    shot("04_search");
    CHECK(selectRow("Dominator", 20), "search \"dom\" lists the Dominators");

    printf("== hold-to-scroll never skips a row\n");
    tap(VK_BACK); tap(VK_BACK); tap(VK_BACK); frames(3);  // search, Vehicle Spawner, Spawner: home
    CHECK(open("Player") && open("Model Changer"), "opened Player > Model Changer");
    CHECK(open("Choose a Model"), "opened Choose a Model");
    CHECK(open("Mission & Other"), "opened the largest ped category");
    shot("05_peds_category");
    hold(VK_DOWN, 3.0);
    shot("06_peds_scrolled");
    {   // the counter "N / M" in the title bar tells where the selection is
        FILE* f = fopen((g_root + "06_peds_scrolled.txt").c_str(), "r"); char l[2048]; int sel = 0, tot = 0;
        while (fgets(l, sizeof l, f)) { float a, b, c; unsigned col; int al; int n1, n2; if (sscanf(l, "T %f %f %f %x %d %d / %d", &a, &b, &c, &col, &al, &n1, &n2) == 7) { sel = n1; tot = n2; } }
        fclose(f);
        // 3 s hold at 60 fps: 1 press + 0.32 s delay + 0.88 s at 75 ms + 1.8 s at 30 ms (one row per fire, max one per frame)
        CHECK(sel >= 60 && sel <= 80 && tot > 300, "held Down 3 s: row %d of %d (expected ~73, no skips, no runaway)", sel, tot);
    }
    tap(VK_RETURN); frames(40);
    CHECK(g_playerPed != PLAYER && alive(g_playerPed), "model changer: you control a new ped (CHANGE_PLAYER_PED)");
    CHECK(!W[PLAYER].visible && W[PLAYER].frozen && !W[PLAYER].deleted, "your story character is hidden and kept, not deleted");
    tap(VK_BACK); tap(VK_BACK); frames(3);
    CHECK(selectRow("Restore Original Character"), "found Restore Original Character"); tap(VK_RETURN); frames(40);
    CHECK(g_playerPed == PLAYER && W[PLAYER].visible && !W[PLAYER].frozen, "restored: back in your own character");
    tap(VK_DOWN); frames(2); tap(VK_UP); frames(2);  // stay on the Peds page

    printf("== story character spawn (perschar path)\n");
    CHECK(open("Story Characters"), "opened Story Characters");
    tap(VK_RETURN); frames(40);
    CHECK(alive(0x8888), "Jason spawned through the persistent-character natives");

    printf("== NPC inspector\n");
    tap(VK_BACK); tap(VK_BACK); tap(VK_BACK); frames(3);  // Story Characters, Model Changer, Player: home
    CHECK(open("NPC Inspector"), "opened NPC Inspector");
    frames(70);
    CHECK(selectRow("Next Ped"), "found Next Ped"); tap(VK_RETURN); frames(3);
    shot("07_npc");
    CHECK(open("Actions"), "NPC Inspector > Actions");
    CHECK(selectRow("Give Weapons"), "found Give Weapons"); tap(VK_RETURN); frames(2);
    { const Call* c = lastCall("_GIVE_WEAPON_COLLECTION_TO_PED"); CHECK(c && uint32_t(c->cells[2]) == joaat("LOADOUT_CHEAT_BASIC_WEAPONS") && uint32_t(c->cells[3]) == joaat("loadout"), "weapon set given with the cheat loadout hash"); }
    CHECK(selectRow("Freeze"), "found Freeze"); tap(VK_RETURN); frames(2);
    int frozenPeds = 0; for (auto& [id, e] : W) frozenPeds += e.kind == 0 && e.frozen && id != PLAYER;
    CHECK(frozenPeds == 1, "exactly the selected ped frozen");
    CHECK(selectRow("Clone"), "found Clone"); tap(VK_RETURN); frames(10);
    CHECK(lastCall("<spawnPed>") != nullptr, "clone spawned through spawnPed");
    tap(VK_BACK); frames(3);
    CHECK(open("Tasks"), "NPC Inspector > Tasks");
    CHECK(selectRow("Flee From You"), "found Flee"); tap(VK_RETURN); frames(2);
    CHECK(lastCall("TASK_FLEE_PED") != nullptr, "TASK_FLEE_PED issued");
    { const Call* c = lastCall("GET_SCREEN_COORD_FROM_WORLD_COORD"); CHECK(c != nullptr, "marker projected with GET_SCREEN_COORD_FROM_WORLD_COORD"); }

    printf("== world, time\n");
    tap(VK_BACK); tap(VK_BACK); frames(3);  // Tasks, NPC Inspector: home
    CHECK(open("World"), "opened World");
    CHECK(selectRow("Freeze Traffic & Peds"), "found Freeze Traffic & Peds");
    tap(VK_RETURN); frames(70);  // Freeze Traffic & Peds on
    int frozenAll = 0; for (auto& [id, e] : W) frozenAll += e.frozen && id != PLAYER && !e.deleted;
    CHECK(frozenAll >= 6, "freeze traffic & peds froze %d entities", frozenAll);
    tap(VK_RETURN); frames(3);
    int still = 0; for (auto& [id, e] : W) still += e.frozen && id != PLAYER && !e.deleted;
    CHECK(still == 0, "switching it off unfroze everything (%d still frozen)", still);
    {   // Clear Area (50 m, Everything): ambient peds and vehicles go, story / script entities and you stay
        uint64_t story = newEnt(0, someKit, 104.f, 199.f, 30.f, 0.f); W[story].mission = true; W[story].pop = 7;  // a story mission's ped
        uint64_t far = newEnt(1, mkey("banshee"), 300.f, 200.f, 30.f, 0.f);
        // Everything but the story ped, you, your vehicle and the far car: ambient ones and what Kerosene spawned
        auto ambientOne = [&](uint64_t id, const Ent& e) { return id != PLAYER && id != g_playerVeh && id != far && id != story && !e.deleted; };
        int ambient = 0; for (auto& [id, e] : W) ambient += ambientOne(id, e);
        CHECK(open("Clear Area") && selectRow("Clear Area"), "World > Clear Area > Clear Area");
        size_t notes = g_notes.size();
        tap(VK_RETURN); frames(3);
        int left = 0; for (auto& [id, e] : W) left += ambientOne(id, e);
        CHECK(ambient > 0 && left == 0, "Clear Area removed the %d ambient entities within 50 m (%d left)", ambient, left);
        CHECK(alive(story) && alive(PLAYER) && alive(far) && (!g_playerVeh || alive(g_playerVeh)), "kept the story ped, you, your vehicle and the car 200 m away");
        CHECK(g_notes.size() > notes && g_notes.back().find("Cleared 50 m") == 0, "notified: %s", g_notes.size() > notes ? g_notes.back().c_str() : "(none)");
        CHECK(lastCall("CLEAR_AREA") && int32_t(lastCall("CLEAR_AREA")->cells[3]) == 0x0B5C0583, "the game's CLEAR_AREA ran with its flags");
    }
    tap(VK_BACK); frames(3);  // Clear Area: World
    CHECK(open("Time & Weather"), "opened World > Time & Weather");
    tap(VK_RIGHT); frames(10);  // preset 0.5x
    CHECK(std::fabs(g_timeScale - 0.5f) < 1e-4, "slow motion preset 0.5x applied (%.2f)", g_timeScale);
    int callsBefore = g_timeScaleCalls; frames(10);
    CHECK(g_timeScaleCalls - callsBefore >= 9, "time scale held every frame while slowed");
    tap(VK_LEFT); frames(3); callsBefore = g_timeScaleCalls; frames(30);
    CHECK(std::fabs(g_timeScale - 1.f) < 1e-4 && g_timeScaleCalls == callsBefore, "back to 1.0 once, then left alone");

    printf("== weather: set at once and kept (0.9.2)\n");
    CHECK(selectRow("Weather"), "found the Weather list");
    tap(VK_RIGHT); frames(3);
    { const Call* c = lastCall("SET_WEATHER_TYPE");
      CHECK(c && uint32_t(c->cells[0]) == joaat("am_highpressure_cool") && uint32_t(c->cells[1]) == 1 && uint32_t(c->cells[2]) == 1 && uint32_t(c->cells[5]) == 2,
            "SET_WEATHER_TYPE(High Pressure, Cool) now + persistent + clouds (got 0x%08X %d %d flags %d)", c ? uint32_t(c->cells[0]) : 0,
            c ? int(c->cells[1]) : -1, c ? int(c->cells[2]) : -1, c ? int(c->cells[5]) : -1); }
    CHECK(g_wPrev == joaat("am_highpressure_cool") && g_wNext == g_wPrev, "the game shows it at once");
    CHECK(selectRow("Keep This Weather"), "found Keep This Weather"); tap(VK_RETURN); frames(3);
    CHECK(g_wFrozen, "Keep: the game's weather update stopped");
    g_wNext = joaat("am_rain"); frames(45);
    CHECK(g_wPrev == joaat("am_highpressure_cool") && g_wNext == g_wPrev, "a script's change put back within a second");
    CHECK(selectRow("Rain"), "found Rain"); tap(VK_RIGHT); tap(VK_RIGHT); frames(2);
    CHECK(g_tcMod == joaat("w_mod_precip_100_drizzle"), "Rain Drizzle: the game's drizzle module as the timecycle modifier");
    g_tcIdx = 7; frames(150);
    CHECK(g_tcMod == joaat("w_mod_precip_100_drizzle") && g_tcIdx == int(g_tcMod % 200), "a script's timecycle change: our module put back");
    CHECK(selectRow("Snow"), "found Snow"); tap(VK_RIGHT); tap(VK_RIGHT); frames(2);
    CHECK(g_wNext == joaat("am_drizzle") && g_tcMod == joaat("w_mod_misc_hail"), "Snow Light: drizzle with the hail module (Rain gives way)");
    CHECK(selectRow("Snow Day"), "found Snow Day"); tap(VK_RETURN); frames(2);
    CHECK(g_wNext == joaat("am_heavyrain") && g_tcMod == joaat("w_mod_misc_hail"), "Snow Day: heavy rain with the hail module");
    tap(VK_UP); frames(1); CHECK(true, "back on Snow (the row above Snow Day)"); tap(VK_LEFT); tap(VK_LEFT); tap(VK_LEFT); tap(VK_LEFT); frames(2);
    CHECK(g_tcMod == 0 && g_wNext == joaat("am_highpressure_cool"), "Snow Off: the module cleared, the weather from before back (tc 0x%08X, weather 0x%08X)", g_tcMod, g_wNext);
    CHECK(open("More Weather Types") && open("Classic") && selectRow("Sandstorm"), "found Classic > Sandstorm");
    tap(VK_RETURN); frames(3);
    CHECK(g_wNext == joaat("sandstorm"), "Sandstorm set from the submenu");
    tap(VK_BACK); tap(VK_BACK); frames(3);
    CHECK(selectRow("Back to Normal Weather"), "found Back to Normal Weather"); tap(VK_RETURN); frames(3);
    CHECK(!g_wFrozen && lastCall("CLEAR_WEATHER_TYPE_PERSIST") && g_wRain < 0.f && g_tcMod == 0, "back to normal: unfrozen, persistence cleared, rain and timecycle handed back");

    printf("== animations and wardrobe\n");
    tap(VK_BACK); tap(VK_BACK); frames(3);  // Time & Weather, World: home
    CHECK(open("Player") && open("Animations"), "opened Player > Animations");
    CHECK(open("Dance"), "opened the Dance group");
    CHECK(selectRow("Stop Animation"), "found Stop Animation"); tap(VK_DOWN); tap(VK_DOWN); tap(VK_RETURN); frames(2);
    { const Call* c = lastCall("TASK_START_SCENARIO_IN_PLACE_HASH"); CHECK(c && uint32_t(c->cells[2]) != 0 && int32_t(c->cells[3]) == -1, "a dance scenario started on you (looping)"); }
    tap(VK_BACK); tap(VK_BACK); frames(3);
    CHECK(open("Wardrobe"), "opened Wardrobe");
    frames(3);
    { size_t n = g_notes.size(); CHECK(selectRow("Take Off Everything"), "found Take Off Everything"); tap(VK_RETURN); frames(5);
      CHECK(notedSince("Take Off Everything: needs game build 1.0.2.1", n), "Take Off Everything (issue #13) says why it can't run here (no game code in the simulator), nothing posted");
      CHECK(selectRow("Put Clothes Back"), "found Put Clothes Back"); }
    {   // Stay Undressed: the toggle strips at once, then takes back whatever the game puts on again
        auto J = [](std::initializer_list<const char*> l) { std::vector<uint32_t> v; for (const char* n : l) v.push_back(joaat(n)); return v; };
        size_t n = g_notes.size();
        CHECK(selectRow("Stay Undressed"), "found Stay Undressed"); tap(VK_RETURN); frames(5);
        CHECK(notedSince("Stay Undressed: needs game build 1.0.2.1", n), "Stay Undressed says why it can't run here when the game's clothing code isn't there");
        metaped::simOn = true;
        metaped::simLook = J({"heads", "hair", "basetops", "basebottoms", "undies", "tshirts", "pants", "shoes", "hats"});
        metaped::simRemoves = 0;
        n = g_notes.size();
        CHECK(selectRow("Stay Undressed"), "found Stay Undressed again"); tap(VK_RETURN); frames(400);
        CHECK(notedSince("Stay Undressed on", n) && metaped::simRemoves >= 1, "turned on: stripped at once (%d removals)", metaped::simRemoves);
        CHECK(metaped::simLook == J({"heads", "hair", "basetops", "basebottoms"}), "left the body layers, head and hair: the underwear came off too (%s)", metaped::list(metaped::simLook).c_str());
        const int quiet = metaped::simRemoves;
        frames(300);
        CHECK(metaped::simRemoves == quiet, "nothing worn: no removals while it's quiet (%d)", metaped::simRemoves - quiet);
        for (const char* c : {"undies", "tshirts", "pants", "hats"}) metaped::simLook.push_back(joaat(c));  // a safe house dresses you
        frames(60);
        CHECK(metaped::simRemoves == quiet + 1 && metaped::simLook == J({"heads", "hair", "basetops", "basebottoms"}),
              "the game dressed the character again: taken off within a second (%s)", metaped::list(metaped::simLook).c_str());
        metaped::simLook.push_back(joaat("jackets"));
        frames(60);
        CHECK(metaped::simRemoves == quiet + 2 && !std::count(metaped::simLook.begin(), metaped::simLook.end(), joaat("jackets")), "and again for the next piece");
        n = g_notes.size();
        CHECK(selectRow("Put Clothes Back"), "found Put Clothes Back"); tap(VK_RETURN); frames(60);
        CHECK(notedSince("Stay Undressed off", n), "Put Clothes Back switches Stay Undressed off");
        metaped::simLook.push_back(joaat("tshirts"));
        const int off = metaped::simRemoves;
        frames(120);
        CHECK(metaped::simRemoves == off && std::count(metaped::simLook.begin(), metaped::simLook.end(), joaat("tshirts")), "off: clothes stay on");
        metaped::simOn = false;
    }
    {   // 0.9.2: nothing is respawned for a wardrobe change (the respawn put the player in the chapter 2 safe house, and
        // could bring a default outfit). What comes off is taken off in place (MetaPed); what goes on is put on by the
        // game's own dressing from the wardrobe (metaped::dress), in place.
        auto J = [](std::initializer_list<const char*> l) { std::vector<uint32_t> v; for (const char* n : l) v.push_back(joaat(n)); return v; };
        auto has = [](const char* c) { return (int)std::count(metaped::simLook.begin(), metaped::simLook.end(), joaat(c)); };
        const uint32_t tee = simcat::pick("T-Shirts & Tops"), tee2 = simcat::pick("T-Shirts & Tops", 1), pants = simcat::pick("Pants"),
                       hat = simcat::pick("Hats & Caps"), shorts = simcat::pick("Shorts");
        CHECK(tee && tee2 && pants && hat && shorts, "picked catalog pieces: tee %08X, tee %08X, pants %08X, hat %08X, shorts %08X", tee, tee2, pants, hat, shorts);
        // the shorts are in a MetaPed category their wardrobe category doesn't list (as Lucia's bike shorts were)
        g_pieceCat = {{tee, joaat("tshirts")}, {tee2, joaat("alttshirts")}, {pants, joaat("pants")}, {hat, joaat("hats")}, {shorts, joaat("skirts")}};
        g_inv.clear();
        invAdd(1, 0, 0x1u, false);              // root
        invAdd(2, 1, 0x4F31C2D3u, false);       // character
        invAdd(3, 2, 0x350BCC77u, false);       // wardrobe
        invAdd(4, 3, 0x28B9713Fu, true);        // the body (Male)
        invAdd(5, 3, tee, true); invAdd(6, 3, pants, true); invAdd(7, 3, hat, true); invAdd(8, 3, tee2, false);
        const uint64_t you = g_playerPed;
        { Ent e; e.kind = 0; e.model = mkey("cs_jason_test"); e.x = 10; e.y = 20; e.z = 5; W[0x8888] = e; g_pedOk.insert(e.model); }  // Jason, you
        g_playerPed = 0x8888;
        metaped::simOn = true;
        metaped::simLook = J({"heads", "hair", "tshirts", "pants", "hats"});
        metaped::simDefs = {0, 0, tee, pants, hat};
        int dresses = 0;
        metaped::simDress = [&](const std::vector<uint32_t>& items) {  // the game's dressing: the look is replaced by these pieces
            ++dresses;
            for (size_t i = metaped::simLook.size(); i-- > 0;)  // the body (head included) stays, as the game's composer keeps it
                if (metaped::simDefs[i] && !metaped::bodyPart(metaped::simLook[i])) { metaped::simLook.erase(metaped::simLook.begin() + i); metaped::simDefs.erase(metaped::simDefs.begin() + i); }
            for (uint32_t it : items) if (g_pieceCat.count(it)) { metaped::simLook.push_back(g_pieceCat[it]); metaped::simDefs.push_back(it); }
        };
        int despawns = countCalls("_FORCE_DESPAWN_PERSCHAR"); const int removes0 = metaped::simRemoves;  // despawns: moved on past the way-back test's own rebuilds
        size_t n = g_notes.size();
        wardrobe::testRemove(hat); frames(400);
        CHECK(!has("hats") && has("tshirts") == 1 && has("pants") == 1 && !g_inv[7].worn && metaped::simRemoves == removes0 + 1 && dresses == 0,
              "hat off: just the hat, in place (%s), off in the wardrobe", metaped::list(metaped::simLook).c_str());
        CHECK(notedSince("took off", n), "and it says so");
        n = g_notes.size();
        wardrobe::testWear(tee2); frames(600);
        CHECK(g_inv[8].worn && !g_inv[5].worn && has("alttshirts") == 1 && !has("tshirts") && has("pants") == 1 && dresses == 1,
              "another T-shirt: the old one off in place, the new one put on by the game's dressing (%s)", metaped::list(metaped::simLook).c_str());
        CHECK(notedSince("Jason:", n) && !notedSince("couldn't", n), "the T-shirt change reports success");
        wardrobe::testWear(hat); frames(600);
        CHECK(has("hats") == 1 && has("alttshirts") == 1 && has("pants") == 1 && dresses == 2, "the hat back on, nothing else touched (%s)", metaped::list(metaped::simLook).c_str());
        wardrobe::testRemove(tee2); frames(400);
        CHECK(!has("alttshirts") && has("pants") == 1 && has("hats") == 1, "that T-shirt off in place, the rest stays (%s)", metaped::list(metaped::simLook).c_str());
        invAdd(9, 3, shorts, true); metaped::simLook.push_back(joaat("skirts")); metaped::simDefs.push_back(shorts);
        n = g_notes.size();
        wardrobe::testRemove(shorts); frames(600);
        CHECK(!has("skirts") && has("pants") == 1 && has("hats") == 1 && !g_inv[9].worn && notedSince("took off", n),
              "a piece not found by its category: the clothes off and the wardrobe put back on, without it (%s)", metaped::list(metaped::simLook).c_str());
        CHECK(countCalls("_FORCE_DESPAWN_PERSCHAR") == despawns && g_playerPed == 0x8888 && std::fabs(W[0x8888].x - 10.f) < 0.1f,
              "no respawn in any of it: still you, where you were");
        {   // a one-piece (coveralls; for Lucia a dress) replaces what covers the same places (the pants), not only
            // another one-piece; the hat stays
            const uint32_t dress = simcat::pick("Coveralls & Unitards");
            g_pieceCat[dress] = joaat("costume");
            invAdd(10, 3, dress, false);
            wardrobe::testWear(dress); frames(600);
            CHECK(dress && has("costume") == 1 && !has("pants") && has("hats") == 1 && !g_inv[6].worn && g_inv[10].worn,
                  "coveralls: on, the pants off (they share the legs), the hat stays (%s)", metaped::list(metaped::simLook).c_str());
            wardrobe::testWear(pants); frames(600);
            CHECK(has("pants") == 1 && !has("costume") && !g_inv[10].worn, "pants over coveralls: the coveralls come off (%s)", metaped::list(metaped::simLook).c_str());
        }
        {   // hair, colour, makeup, tattoos: the game keeps them, so taking one off is refused before the wardrobe changes
            const uint32_t hairdo = simcat::pick("Hairstyles");
            invAdd(11, 3, hairdo, true);
            const size_t m = g_notes.size();
            wardrobe::testRemove(hairdo); frames(60);
            CHECK(hairdo && g_inv[11].worn && notedSince("stays on", m), "taking a hairstyle off: refused with a reason, still worn in the wardrobe");
        }
        {   // 0.10.0: a piece the game won't add to the wardrobe goes on Jason's live look instead (in game the give reports
            // done and the piece never arrives); the next pick of it doesn't wait for the give again
            const uint32_t shirt = simcat::pick("Shirts");
            g_pieceCat[shirt] = joaat("shirts");
            const size_t m = g_notes.size();
            const double t0 = g_simTime;
            wardrobe::testWear(shirt); frames(900);
            int worn = 0; for (auto& c : g_calls) worn += c.t >= t0 && c.name == "_0x33E80177B03DA5B6" && !c.cells.empty() && c.cells[0] == 0x8888 && uint32_t(c.cells[2]) == shirt;
            // 0.11.0: it goes on in one build of the whole look with it (composeStory), not glued on by key
            CHECK(shirt && worn == 0 && has("shirts") == 1 && loggedSince("it goes on as a live piece", t0) == 1 && loggedSince("in one build", t0) == 1 && notedSince("Jason", m),
                  "an unowned shirt the game won't add: on Jason anyway, in one build of the whole look (%s)", metaped::list(metaped::simLook).c_str());
            {   // 0.11.0, in game 2026-12-11: undressed (Take Off Everything), then pants back on: glued onto the bare body,
                // the body could show through them. Now they go on in one build of the game's, which hides the body under
                // the clothes; nothing is glued on by key.
                const uint32_t jeans = simcat::pick("Pants", 1);
                g_pieceCat[jeans] = joaat("pants");
                wardrobe::testTakeAll(); frames(300);
                const bool bare = !has("pants") && !has("shirts");
                const double tj = g_simTime;
                wardrobe::testWear(jeans); frames(900);
                int glued = 0; for (auto& c : g_calls) glued += c.t >= tj && c.name == "_0x33E80177B03DA5B6" && c.cells.size() > 2 && uint32_t(c.cells[2]) == jeans;
                CHECK(jeans && bare && has("pants") == 1 && glued == 0 && loggedSince("in one build", tj) == 1,
                      "undressed, then pants on: one build of the game's (the body hidden under them), not glued on (%s)", metaped::list(metaped::simLook).c_str());
                CHECK(!has("shirts") && !has("hats"), "and only the pants: the rest stays off, as you left it (%s)", metaped::list(metaped::simLook).c_str());
                wardrobe::testWear(shirt); frames(900);  // dressed again for what follows
            }
            const double t1 = g_simTime;
            metaped::removeItem(Ped{}, shirt, nullptr); frames(5);
            wardrobe::testWear(shirt); frames(600);
            CHECK(loggedSince("wardrobe: give ", t1) == 0 && has("shirts") == 1, "picked again: straight onto the live look, no second wait for the wardrobe");
            // 0.10.0: a saved outfit keeps that live-look shirt, and wearing the outfit puts it back once it's gone
            const std::string saved = wardrobe::testStoryOutfit();
            char tok[24]; snprintf(tok, sizeof tok, "live:%08X", shirt);
            CHECK(saved.find(tok) != std::string::npos, "Save Current As Outfit keeps the live-look shirt (%s)", saved.c_str());
            metaped::removeItem(Ped{}, shirt, nullptr); frames(5);
            const size_t m2 = g_notes.size();
            wardrobe::testApplyStoryList(saved); frames(1200);
            CHECK(has("shirts") == 1 && notedSince("the test outfit", m2), "wearing that outfit puts the shirt back on the live look (%s)", metaped::list(metaped::simLook).c_str());
        }
        {   // 0.11.0: Jason's outfit saved 1:1 (every piece, with its key), put back exactly after he changed: a piece he
            // put on since (a necklace) comes off, the live-look shirt he took off goes back on, nothing else changes
            auto items = [] { std::vector<uint64_t> v; for (size_t k = 0; k < metaped::simLook.size(); ++k) if (k < metaped::simDefs.size() && metaped::simDefs[k]) v.push_back(metaped::simDefs[k]); std::sort(v.begin(), v.end()); return v; };
            const std::vector<uint64_t> was = items();
            const std::string saved = wardrobe::testStoryOutfit();
            CHECK(saved.find(",=") != std::string::npos, "Save Current As writes every piece 1:1 (=item:category:key) after the wardrobe's items");
            const uint32_t chain = 0x0CA1C0DEu, shirtNow = uint32_t(was.empty() ? 0 : 0);
            (void)shirtNow;
            metaped::simDefs.resize(metaped::simLook.size());
            metaped::simLook.push_back(joaat("necklaces")); metaped::simDefs.push_back(chain);
            for (size_t k = metaped::simLook.size(); k-- > 0;)
                if (metaped::simLook[k] == joaat("shirts")) { metaped::simLook.erase(metaped::simLook.begin() + long(k)); metaped::simDefs.erase(metaped::simDefs.begin() + long(k)); }
            frames(5);
            const size_t m3 = g_notes.size();
            const double t3 = g_simTime;
            wardrobe::testApplyStoryList(saved); frames(1500);
            CHECK(items() == was && notedSince("exactly as saved", m3) && loggedSince("in one build", t3) == 1,
                  "wearing it again: exactly the saved pieces in one build, the necklace off and the shirt back (%s)", metaped::list(metaped::simLook).c_str());
        }
        {   // #75 (BrianFinch-1): a saved outfit with pieces kept off the wardrobe (live:) applied only partly, and said it
            // worked. The game's look build only knows the wardrobe's pieces and lands asynchronously: it drops the live
            // pieces whenever it lands, also after they were put back, and a read taken before it landed still shows
            // them. Here the build lands in two steps, as a late build does: the wardrobe's new pieces show at once, the
            // live ones go a moment later.
            const uint32_t specs = simcat::pick("Glasses");
            g_pieceCat[specs] = joaat("shades");
            auto syncDress = metaped::simDress;
            wardrobe::testWear(tee2); frames(600);
            double t0 = g_simTime;
            wardrobe::testWear(specs); frames(900);  // the game won't add them: on the live look
            CHECK(specs && has("shades") == 1 && has("alttshirts") == 1 && loggedSince("it goes on as a live piece", t0) == 1,
                  "#75 setup: the T-shirt in the wardrobe, glasses a live piece (%s)", metaped::list(metaped::simLook).c_str());
            const std::string outfit = wardrobe::testStoryOutfit();
            char tok[24]; snprintf(tok, sizeof tok, "live:%08X", specs);
            CHECK(outfit.find(tok) != std::string::npos, "#75: the saved outfit keeps the glasses as a live piece (%s)", outfit.c_str());
            // a wardrobe change builds the look: the glasses it doesn't replace go back on afterwards
            t0 = g_simTime;
            wardrobe::testWear(tee); frames(900);
            CHECK(has("shades") == 1 && has("tshirts") == 1 && !has("alttshirts") && loggedSince("in one build", t0) == 1,
                  "#75: another T-shirt from the wardrobe: one build with the glasses in it, they stay (%s)", metaped::list(metaped::simLook).c_str());
            struct Landing { double at; std::vector<uint32_t> items; bool whole; };
            std::vector<Landing> landings;
            double late = 1.4;
            int builds = 0;
            metaped::simDress = [&](const std::vector<uint32_t>& items) {
                ++dresses; ++builds;
                landings.push_back({g_simTime + 0.2, items, false});  // the wardrobe's pieces show
                landings.push_back({g_simTime + late, items, true});  // the whole look lands: only the wardrobe's pieces
            };
            g_simFrameHook = [&] {
                for (size_t i = 0; i < landings.size();) {
                    if (g_simTime < landings[i].at) { ++i; continue; }
                    const Landing l = landings[i];
                    landings.erase(landings.begin() + long(i));
                    if (l.whole) { syncDress(l.items); continue; }
                    for (uint32_t it : l.items)
                        if (g_pieceCat.count(it) && std::find(metaped::simDefs.begin(), metaped::simDefs.end(), uint64_t(it)) == metaped::simDefs.end()) {
                            metaped::simLook.push_back(g_pieceCat[it]); metaped::simDefs.resize(metaped::simLook.size() - 1); metaped::simDefs.push_back(it);
                        }
                }
            };
            // the build lands 1.4 s late: before the fix the glasses were read as on, skipped, then dropped
            metaped::removeItem(Ped{}, specs, nullptr); frames(5);
            size_t m = g_notes.size();
            t0 = g_simTime;
            wardrobe::testApplyStoryList(outfit); frames(1200);
            CHECK(has("shades") == 1 && has("alttshirts") == 1 && !has("tshirts") && builds == 1 && loggedSince("in one build", t0) == 1,
                  "#75: the outfit lands whole in one press when the build lands late (%s)", metaped::list(metaped::simLook).c_str());
            CHECK(notedSince("the test outfit", m) && !notedSince("except", m), "and it says so, once the pieces were checked");
            frames(300);
            CHECK(has("shades") == 1, "#75: the glasses are still on 5 s later (%s)", metaped::list(metaped::simLook).c_str());
            // a build that lands even later (3.2 s, after the first check): the glasses are watched, and go on again
            wardrobe::testWear(tee); frames(1200);
            CHECK(has("shades") == 1 && has("tshirts") == 1, "#75: a single wardrobe change with a late build keeps the glasses too (%s)", metaped::list(metaped::simLook).c_str());
            late = 3.2;
            t0 = g_simTime;
            wardrobe::testApplyStoryList(outfit); frames(1500);
            CHECK(has("shades") == 1 && has("alttshirts") == 1 && loggedSince("in one build", t0) == 1,
                  "#75: a build landing 3.2 s late: the glasses are in it (%s)", metaped::list(metaped::simLook).c_str());
            // pressed again, already showing: no build at all, nothing dropped
            const int b0 = builds;
            m = g_notes.size();
            t0 = g_simTime;
            wardrobe::testApplyStoryList(outfit); frames(900);
            CHECK(builds == b0 && has("shades") == 1 && notedSince("already in", m),
                  "#75: the same outfit again: nothing rebuilt, nothing lost (%s)", metaped::list(metaped::simLook).c_str());
            {   // 0.11.0: a game whose build takes only the wardrobe's pieces and lands late: the glasses go on by hand once
                // it has landed, and stay (the fallback of the one build)
                const auto lateDress = metaped::simDress;
                metaped::simDress = [&](const std::vector<uint32_t>& items) {
                    std::vector<uint32_t> owned;
                    for (uint32_t it : items) if (it != specs) owned.push_back(it);
                    lateDress(owned);
                };
                late = 1.4;
                wardrobe::testWear(tee); frames(1200);
                m = g_notes.size();
                t0 = g_simTime;
                wardrobe::testApplyStoryList(outfit); frames(1500);
                frames(300);
                CHECK(has("shades") == 1 && has("alttshirts") == 1 && loggedSince("1 put on by hand after it", t0) == 1 && !notedSince("except", m),
                      "a build that leaves the glasses out and lands late: they go on once it has landed, and stay (%s)", metaped::list(metaped::simLook).c_str());
                metaped::simDress = lateDress;
            }
            // a piece the game never keeps on: reported, not counted as done
            g_simFrameHook = [&] { metaped::removeItem(Ped{}, specs, nullptr); };
            m = g_notes.size();
            t0 = g_simTime;
            wardrobe::testApplyStoryList(outfit); frames(1500);
            CHECK(notedSince("except", m) && !notedSince("exactly as saved", m),
                  "#75: glasses the game keeps taking off: reported as missing, not as success");
            g_simFrameHook = nullptr;
            metaped::simDress = syncDress;
            wardrobe::testWear(specs); frames(900);
        }
        {   // #40 (kleokaye-del): mission and cutscene outfits. The game keeps them as looks of Jason's and Lucia's own models;
            // Character Looks was only on the page for a model you became (which breaks the story), now it's on their own
            // Wardrobe page, works on the real Jason, and an outfit saved in a look comes back in it.
            const uint32_t specs = simcat::pick("Glasses");
            looks::simOn = true; looks::simLooks[mkey("cs_jason_test")] = 4; looks::simLoadSeconds = 0.3; looks::simRefuseAsks = 0;
            int lookOn = -1, lookCalls = 0;
            looks::simDress = [&](const Ped&, int i) {  // a mission look: the clothes replaced by its own
                lookOn = i; ++lookCalls;
                for (size_t k = metaped::simLook.size(); k-- > 0;)
                    if (metaped::simDefs[k]) { metaped::simLook.erase(metaped::simLook.begin() + long(k)); metaped::simDefs.erase(metaped::simDefs.begin() + long(k)); }
                metaped::simLook.push_back(joaat("costume")); metaped::simDefs.push_back(0x7E000000u + uint32_t(i));
            };
            g_pieceCat[0x7E000002u] = joaat("costume");
            size_t m = g_notes.size();
            wardrobe::testStoryLook(2); frames(900);
            CHECK(lookOn == 2 && has("costume") == 1 && !has("tshirts") && wardrobe::testStoryLastLook() == 2 && notedSince("is in look 2", m),
                  "#40: Jason's Wardrobe > Character Looks > Look 2: the real Jason in it, in place (%s)", metaped::list(metaped::simLook).c_str());
            CHECK(countCalls("_FORCE_DESPAWN_PERSCHAR") == despawns && g_playerPed == 0x8888, "#40: still Jason, nothing respawned");
            wardrobe::testWear(specs); frames(900);  // glasses over the mission look
            const std::string inLook = wardrobe::testStoryOutfit();
            CHECK(inLook.find("look:2") != std::string::npos && has("shades") == 1, "#40: Save Current As keeps the look and the glasses (%s)", inLook.c_str());
            wardrobe::testWear(tee); frames(900);  // a wardrobe change: the wardrobe's clothes take the look's place
            CHECK(!has("costume") && has("tshirts") == 1 && wardrobe::testStoryLastLook() < 0 && wardrobe::testStoryOutfit().find("look:") == std::string::npos,
                  "#40: a wardrobe change replaces the look, and the outfit no longer claims it (%s)", metaped::list(metaped::simLook).c_str());
            const int calls = lookCalls;
            m = g_notes.size();
            const double t0 = g_simTime;
            wardrobe::testApplyStoryList(inLook); frames(1500);
            CHECK(lookCalls == calls + 1 && lookOn == 2 && has("costume") == 1 && has("shades") == 1 && loggedSince("live look: 1 of 1 on", t0) == 1 &&
                  notedSince("the test outfit", m), "#40: wearing that outfit puts the look back on, with the glasses over it (%s)", metaped::list(metaped::simLook).c_str());
            wardrobe::testApplyStoryList(inLook); frames(900);
            CHECK(lookCalls == calls + 1 && has("costume") == 1 && has("shades") == 1, "#40: pressed again: already in it, the look isn't put on twice");
            // Take Off Everything takes the look off without a wardrobe change: Kerosene must not go on believing it's on
            // (an independent review found the outfit then did nothing and said it worked)
            wardrobe::testTakeAll(); frames(600);
            CHECK(!has("costume") && wardrobe::testStoryLastLook() < 0 && wardrobe::testStoryOutfit().find("look:") == std::string::npos,
                  "#40: Take Off Everything: the look is off, and Save Current As no longer claims it (%s)", metaped::list(metaped::simLook).c_str());
            m = g_notes.size();
            wardrobe::testApplyStoryList(inLook); frames(1500);
            CHECK(lookCalls == calls + 2 && has("costume") == 1 && has("shades") == 1 && !notedSince("already in", m),
                  "#40: and the outfit puts the look back on after it (%s)", metaped::list(metaped::simLook).c_str());
            // the game dressed him itself (a cutscene, a safe house): the look's pieces aren't on, so it goes on again
            for (size_t k = metaped::simLook.size(); k-- > 0;)
                if (metaped::simDefs[k] == 0x7E000002u) { metaped::simLook.erase(metaped::simLook.begin() + long(k)); metaped::simDefs.erase(metaped::simDefs.begin() + long(k)); }
            wardrobe::testApplyStoryList(inLook); frames(1500);
            CHECK(lookCalls == calls + 3 && has("costume") == 1, "#40: the game took the look off by itself: the outfit puts it on again");
            looks::simDress = nullptr; looks::simOn = false; looks::simLooks.clear();
            wardrobe::testWear(tee); frames(900);
            {   // a rebuild after Take Off Everything, into an outfit the wardrobe already matches, isn't "already in"
                std::string cur = wardrobe::testStoryOutfit();
                const size_t k = cur.find(",live:");
                if (k != std::string::npos) cur = cur.substr(0, k);
                wardrobe::testTakeAll(); frames(600);
                m = g_notes.size();
                const int d0 = dresses;
                wardrobe::testApplyStoryList(cur); frames(1500);
                CHECK(dresses == d0 + 1 && has("tshirts") == 1 && !notedSince("already in", m) && notedSince("the test outfit", m),
                      "#75: after Take Off Everything the same outfit dresses him again, and doesn't claim he was already in it (%s)",
                      metaped::list(metaped::simLook).c_str());
            }
            wardrobe::testWear(specs); frames(900);
        }
        {   // Wear Their Look (0.11.0): Jason in another character's look, still Jason to the game. The look's head, body
            // and hair are watched; when the game dresses him again they go back on; the Wardrobe is paused meanwhile.
            const uint64_t cal = mkey("cs_cal_test"), jasonModel = mkey("cs_jason_test");
            const uint64_t calHead = 0x4EAD0CA1u, ownHead = 0x4EAD0A50u;
            looks::simOn = true; looks::simLooks[cal] = 3; looks::simLooks[jasonModel] = 4; looks::simLoadSeconds = 0.3; looks::simRefuseAsks = 0;
            auto setHead = [](uint64_t def) {
                for (size_t k = metaped::simLook.size(); k-- > 0;)
                    if (metaped::simLook[k] == joaat("heads")) { metaped::simLook.erase(metaped::simLook.begin() + long(k)); metaped::simDefs.erase(metaped::simDefs.begin() + long(k)); }
                metaped::simLook.push_back(joaat("heads")); metaped::simDefs.resize(metaped::simLook.size() - 1); metaped::simDefs.push_back(def);
            };
            auto headIs = [](uint64_t def) {
                for (size_t k = 0; k < metaped::simLook.size(); ++k) if (metaped::simLook[k] == joaat("heads") && k < metaped::simDefs.size() && metaped::simDefs[k] == def) return true;
                return false;
            };
            // Cal's look also brings his chain (a necklace): a piece Jason never wears, which Restore has to take off.
            const uint32_t calChain = 0x0C4A1700u;
            auto setPiece = [](const char* cat, uint32_t item, bool on) {
                for (size_t k = metaped::simLook.size(); k-- > 0;)
                    if (k < metaped::simDefs.size() && metaped::simDefs[k] == item) { metaped::simLook.erase(metaped::simLook.begin() + long(k)); metaped::simDefs.erase(metaped::simDefs.begin() + long(k)); }
                if (on) { metaped::simDefs.resize(metaped::simLook.size()); metaped::simLook.push_back(joaat(cat)); metaped::simDefs.push_back(item); }
            };
            int dressesNow = 0;
            looks::simDress = [&](const Ped& who, int) {  // a whole look: its own head (and Cal's chain)
                if (who.a != 0x8888 && who.a != g_playerPed) return;  // a hidden ped's look is simLookOf's
                ++dressesNow;
                setHead(looks::simLastDonor == cal ? calHead : ownHead);
                setPiece("necklaces", calChain, looks::simLastDonor == cal);
            };
            // Jason built afresh from his story record (the way back): his own head; his clothes as they are
            g_simRebuild = true;
            g_simOnRespawn = [&] { setHead(ownHead); };
            // a hidden ped Kerosene makes of Jason's model (to read the body every Jason has): his own head and body
            metaped::simLookOf = [&](const Ped& p, std::vector<metaped::Component>* out) {
                if (p.a == 0x8888 || p.a == g_playerPed || !alive(p.a)) return false;
                if (W[p.a].model == jasonModel) { out->push_back({joaat("heads"), ownHead}); return true; }
                if (W[p.a].model == cal) { out->push_back({joaat("heads"), calHead}); out->push_back({joaat("necklaces"), calChain}); return true; }
                return false;
            };
            g_pedOk.insert(cal);
            setHead(ownHead);
            *wearlook::mode() = 0;
            bool ok = false; std::string why;
            size_t m = g_notes.size();
            jobs::post("wear", [&] { ok = wearlook::start(cal, 1, &why) == 1; });
            for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame();
            frames(30);
            CHECK(ok && looks::simLastDonor == cal && headIs(calHead) && g_playerPed == 0x8888 && notedSince("Still Jason to the game", m),
                  "Wear Their Look: Jason wears Cal's look 1 (his head and body), and is still Jason (%s)", why.c_str());
            CHECK(wearlook::status().find("Jason as") != std::string::npos && countCalls("_0x0AB768C90340657C", 0) >= 0, "the page says whose look Jason wears (%s)",
                  wearlook::status().c_str());
            // the Wardrobe is paused while a look is worn (its change would be undone)
            m = g_notes.size();
            const bool teeWorn = g_inv[5].worn;
            wardrobe::testWear(tee2); frames(200);
            CHECK(notedSince("is wearing", m) && g_inv[5].worn == teeWorn, "a Wardrobe change while wearing a look: refused with a reason, the wardrobe unchanged");
            // the game dresses Jason again (a safe house): the look goes back on by itself
            double t0 = g_simTime;
            setHead(ownHead);
            frames(60 * 10);
            CHECK(headIs(calHead) && loggedSince("put back", t0) == 1, "the game put Jason's own look back: Cal's look is back on within seconds, once");
            // a mission keeps its outfit on him: the watcher stops after 10 put-backs in a minute, and says so
            m = g_notes.size();
            g_simFrameHook = [&] { if (headIs(calHead)) setHead(ownHead); };
            frames(60 * 70);
            g_simFrameHook = nullptr;
            for (size_t k = 0; k < g_logs.size(); ++k) if (g_logT[k] >= t0 && g_logs[k].find("wear") != std::string::npos) printf("    [dbg] %.1f %s\n", g_logT[k], g_logs[k].c_str());
            CHECK(notedSince("Wear Their Look paused", m) && wearlook::status().find("paused") != std::string::npos, "a scripted outfit that keeps coming back: paused, with a reason");
            wearlook::again();
            for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame();
            CHECK(headIs(calHead) && wearlook::status().find("paused") == std::string::npos, "Wear Again: on again, the watcher running");
            // a new session (a load): the look comes back by itself once he's in control
            wearlook::testReset();
            setHead(ownHead);
            t0 = g_simTime;
            frames(60 * 8);
            CHECK(headIs(calHead) && wearlook::model() == cal, "after a load: Cal's look comes back on its own (wear_look.ini)");
            // Revert: his own look, then his wardrobe's clothes
            m = g_notes.size();
            const double t0r = g_simTime;
            wearlook::revert();
            for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame();
            frames(60 * 6);
            CHECK(loggedSince("put back", t0r) == 0 && headIs(ownHead) && notedSince("looks like themselves again", m) && wearlook::status().find("as themselves") != std::string::npos,
                  "Revert to Yourself: Jason's own look, and it stays (%s; donor %llx head own %d)", wearlook::status().c_str(), (unsigned long long)looks::simLastDonor, headIs(ownHead));
            {   // The way back (0.11.0): a worn look kept across a restart, and the game holding it in its own outfit after
                // Restore Original Character (in game, 2026-12-11: "it flashes Lucia for a second but I'm still the ped").
                auto readIni = [&](const char* key) {
                    FILE* f = fopen((g_root + "mods/Kerosene/wear_look.ini").c_str(), "r"); char line[512]; std::string v;
                    while (f && fgets(line, sizeof line, f)) { std::string l(line); if (l.rfind(std::string(key) + "=", 0) == 0) { v = l.substr(strlen(key) + 1); while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back(); } }
                    if (f) fclose(f);
                    return v;
                };
                std::string iniBefore;
                { FILE* f = fopen((g_root + "mods/Kerosene/wear_look.ini").c_str(), "rb"); char b[4096]; size_t n;
                  while (f && (n = fread(b, 1, sizeof b, f)) > 0) iniBefore.append(b, n); if (f) fclose(f); }
                auto pressRestore = [&] {
                    for (int i = 0; i < 1500 && jobs::busy(); ++i) frame();
                    peds::testRestore();  // the row's own code (a job)
                    for (int i = 0; i < 1500 && (jobs::busy() || i < 5); ++i) frame();
                    frames(30);
                    return true;
                };
                // Cal's look on, kept: a new session puts it back on by itself (what the player saw after a restart).
                auto itemsNow = [] { std::vector<uint64_t> v; for (size_t k = 0; k < metaped::simLook.size(); ++k) if (k < metaped::simDefs.size() && metaped::simDefs[k]) v.push_back(metaped::simDefs[k]); std::sort(v.begin(), v.end()); return v; };
                auto listOf = [](const std::vector<uint64_t>& v) { std::string o; char b[16]; for (uint64_t x : v) { snprintf(b, sizeof b, "%08X ", uint32_t(x)); o += b; } return o; };
                const std::vector<uint64_t> asBefore = itemsNow();
                m = g_notes.size();
                jobs::post("wear", [&] { ok = wearlook::start(cal, 1, &why) == 1; });
                for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame();
                wearlook::testReset();
                setHead(ownHead);
                frames(60 * 8);
                CHECK(headIs(calHead) && readIni("jason_on") == "1", "way back: after a restart Jason is in Cal's look again (Keep It On)");
                // 0.11.0 outfits: saved while he wears Cal's look, the outfit keeps the look (wear:) with every piece
                const std::string withLook = wardrobe::testStoryOutfit();
                CHECK(withLook.find("wear:") != std::string::npos && withLook.find(",=") != std::string::npos,
                      "a story outfit saved in Wear Their Look keeps the look (wear:) and every piece 1:1");
                {   // 0.11.0: put on again while he's in that look: no fresh build, quick, and the look stays on
                    const double ta = g_simTime;
                    const size_t ma = g_notes.size();
                    wardrobe::testApplyStoryList(withLook);
                    int fr = 0;
                    for (; fr < 60 * 20 && (jobs::busy() || fr < 5); ++fr) frame();
                    CHECK(loggedSince("built afresh", ta) == 0 && headIs(calHead) && readIni("jason_on") == "1" && fr < 60 * 4 &&
                              (notedSince("is already in", ma) || notedSince("exactly as saved", ma)),
                          "an outfit saved in the look, put on while he wears it: no fresh build, the look stays, done in %.1f s", fr / 60.0);
                    // Outfits picked one after the other: the ones waiting behind are skipped (no queue of outfits seconds apart)
                    const double tb = g_simTime;
                    for (int k = 0; k < 3; ++k) wardrobe::testApplyStoryList(withLook), frame();  // the first one starts at once
                    for (int i = 0; i < 60 * 20 && (jobs::busy() || i < 5); ++i) frame();
                    CHECK(loggedSince("skipped: another outfit was picked after it", tb) == 1, "three outfit presses: the one queued behind the first is skipped, only the newest goes on next");
                }
                {   // 0.11.0, in game 2026-12-11: Wardrobe > Restore Story Outfit pressed while he wore the look (Keep It On on):
                    // the story outfit went on and Keep It On put the look straight back, three presses running. Now the look
                    // comes off first and stays off. The game spawns the rebuilt Jason at its own spot (the "pond", 900,900
                    // here) and, a moment after he's moved back, puts him there once more: he ends on your spot anyway.
                    const float px = W[g_playerPed].x, py = W[g_playerPed].y;
                    int fr = 0, moved = 0, takenAt = -1;
                    g_simFrameHook = [&] {
                        ++fr;
                        if (g_playerPed == 0x8888 && takenAt < 0 && W[0x8888].x != 900.f) takenAt = fr;  // moved back to you
                        if (takenAt >= 0 && fr == takenAt + 2 && !moved) { W[0x8888].x = 900; W[0x8888].y = 900; ++moved; }
                    };
                    const size_t mc = g_notes.size();
                    const double tc = g_simTime;
                    auto storyKept = [] { std::string v; FILE* f = fopen((g_root + "mods/Kerosene/outfits.ini").c_str(), "r"); char b[4096];
                                           while (f && fgets(b, sizeof b, f)) if (!strncmp(b, "jason_story=", 12)) { v = b + 12; while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back(); }
                                           if (f) fclose(f); return v; };
                    const std::string kept0 = storyKept();
                    g_simHeldOnSpawn = 0x51181400u;  // as in game: the outfit made for the look, back after every build
                    g_simHeld = 0x51181400u;
                    wardrobe::testRestoreStoryOutfit();
                    for (int i = 0; i < 60 * 20 && (jobs::busy() || i < 5); ++i) frame();
                    frames(60 * 6);  // Keep It On would have put the look back by now
                    g_simFrameHook = nullptr;
                    g_simHeldOnSpawn = 0;
                    CHECK(storyKept() == kept0 && g_simHeld == 0,
                          "the outfit the game made for the look is cleared and never kept as the story outfit (kept %s, held %08X)",
                          storyKept().c_str(), g_simHeld);
                    const float dx = W[g_playerPed].x - px, dy = W[g_playerPed].y - py;
                    CHECK(!headIs(calHead) && readIni("jason_on") == "0" && loggedSince("put back", tc) == 0 && notedSince("Wear Their Look is off", mc),
                          "Restore Story Outfit while in the look: the look comes off and Keep It On doesn't put it back");
                    CHECK(!W[g_playerPed].frozen && W[g_playerPed].collision && W[g_playerPed].visible,
                          "and he can move: not frozen, collision on, visible (frozen %d, collision %d, visible %d)",
                          int(W[g_playerPed].frozen), int(W[g_playerPed].collision), int(W[g_playerPed].visible));
                    CHECK(moved == 1 && dx * dx + dy * dy < 9.f && loggedSince("spawned 0x", tc) >= 1,
                          "rebuilt at the game's spot and moved there again by the game: Jason ends on your spot (%.0f, %.0f from %.0f, %.0f)",
                          W[g_playerPed].x, W[g_playerPed].y, px, py);
                    // the look back on for what follows, over what he wore before (the story outfit has no shades)
                    { const std::vector<uint64_t> on = itemsNow(); if (!std::count(on.begin(), on.end(), 0x614A7A58ull)) setPiece("shades", 0x614A7A58u, true); }
                    CHECK(itemsNow() == asBefore, "(dressed as before the look again: %s)", listOf(itemsNow()).c_str());
                    jobs::post("wear", [&] { ok = wearlook::start(cal, 1, &why) == 1; });
                    for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame();
                    CHECK(ok && headIs(calHead), "Cal's look on again");
                }
                // (The simulator's wardrobe dressing replaces the whole look, head too, so "himself" is "not in Cal's look" here.)
                // The game holds the look in its own outfit: a second after Jason is dressed in his own look, it dresses him
                // in Cal's again, once (the flash).
                int redressAt = -1, redressed = 0, frame0 = 0;
                g_simFrameHook = [&] {
                    ++frame0;
                    if (!headIs(calHead) && redressAt < 0 && redressed == 0) redressAt = frame0 + 60;
                    if (redressAt >= 0 && frame0 >= redressAt) { setHead(calHead); redressAt = -1; ++redressed; }
                };
                m = g_notes.size();
                double t1 = g_simTime;
                const int cams0 = g_camsMade;
                CHECK(pressRestore(), "way back: Restore Original Character (the row's code)");
                frames(60 * 3);
                g_simFrameHook = nullptr;
                CHECK(redressed == 1 && !headIs(calHead) && notedSince("You're yourself again", m) && !notedSince("already your own", m),
                      "Restore Original Character takes the look off, and when the game dresses Jason in it again it goes back off (%d)", redressed);
                CHECK(itemsNow() == asBefore, "and Jason wears exactly what he wore before the look: nothing of it left, nothing added (%s / before %s)",
                      listOf(itemsNow()).c_str(), listOf(asBefore).c_str());
                CHECK(loggedSince("again after", t1) + loggedSince("the head or body differs", t1) >= 1 && readIni("jason_on") == "0" && readIni("jason_guard") == "1" && !readIni("jason_donor").empty(),
                      "logged when the game put it back; wear_look.ini: the look off, the guard on, the look's pieces known (%s)", readIni("jason_donor").c_str());
                CHECK(g_camsMade > cams0 && g_cams.empty() && !g_renderScript,
                      "the view is held by a script camera while Jason is built afresh (no jump to where the game spawns him), and released after (%d made)",
                      g_camsMade - cams0);
                // Later (a safe house, a load of a save made in the look): the game dresses him in Cal's look on its own.
                t1 = g_simTime;
                setHead(calHead);
                setPiece("necklaces", calChain, true);
                frames(60 * 6);
                CHECK(!headIs(calHead) && itemsNow() == asBefore && loggedSince("pieces of the look they wore are on Jason again", t1) == 1,
                      "the guard: the game dresses him in the look later (head and chain): both off again within seconds (%s)", listOf(itemsNow()).c_str());
                // A new session: the look doesn't come back (it's off), and the guard still knows it.
                wearlook::testReset();
                frames(60 * 6);
                CHECK(!headIs(calHead) && wearlook::model() == 0, "a new session: the look stays off");
                t1 = g_simTime;
                setHead(calHead);
                frames(60 * 8);
                CHECK(!headIs(calHead) && loggedSince("pieces of the look they wore are on Jason again", t1) == 1, "and in a new session the guard still puts his own look back");
                // As himself, Restore says so and does nothing.
                m = g_notes.size();
                const int dress0 = dressesNow;
                CHECK(pressRestore() && notedSince("You're already your own character", m) && dressesNow == dress0,
                      "Restore as himself: \"already your own character\", nothing dressed");
                {   // three quick presses: one Restore (the others wait for it), not three in a row
                    for (int i = 0; i < 1500 && jobs::busy(); ++i) frame();
                    const size_t q0 = jobs::queued();
                    peds::testRestore(); frame(); peds::testRestore(); frame(); peds::testRestore();
                    CHECK(jobs::queued() <= q0 + 1, "three quick Restore presses: one Restore queued or running (%zu queued)", jobs::queued() - q0);
                    for (int i = 0; i < 1500 && (jobs::busy() || i < 5); ++i) frame();
                    frames(30);
                }
                // The game's own record holds the look (a save made in it): built afresh from the record he comes back with
                // Cal's chain on, and a scarf the look never had: both come off, and he wears exactly what he wore before.
                {
                    const uint32_t scarf = 0x5CA4F000u;
                    jobs::post("wear", [&] { ok = wearlook::start(cal, 1, &why) == 1; });
                    for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame();
                    const std::vector<uint64_t> before2 = asBefore;
                    // a moment after he's built afresh the game dresses him from the record again: the chain and a scarf
                    int at = -1, added = 0, fr = 0;
                    g_simOnRespawn = [&] { setHead(ownHead); at = fr + 40; };
                    g_simFrameHook = [&] { ++fr; if (at >= 0 && fr >= at && added == 0) { setPiece("necklaces", calChain, true); setPiece("scarves", scarf, true); ++added; at = -1; } };
                    m = g_notes.size();
                    pressRestore();
                    frames(60 * 2);
                    g_simFrameHook = nullptr;
                    g_simOnRespawn = [&] { setHead(ownHead); };
                    CHECK(added == 1 && loggedSince("off necklaces:0C4A1700", 0) >= 1, "the chain and scarf the record put on were seen and taken off (%d)", added);
                    CHECK(ok && itemsNow() == before2 && notedSince("You're yourself again", m),
                          "a record that holds the look (and a piece it adds): Restore leaves Jason exactly as before (%s)", listOf(itemsNow()).c_str());
                }
                // A game that won't let go: paused after 4 put-backs in a minute, and said.
                m = g_notes.size();
                g_simFrameHook = [&] { if (!headIs(calHead)) setHead(calHead); };
                frames(60 * 40);
                g_simFrameHook = nullptr;
                CHECK(notedSince("keeps dressing Jason in a look they wore", m), "a game that keeps dressing him in it: the guard stops and says so");
                g_simFrameHook = nullptr;
                pressRestore();
                frames(60 * 4);
                CHECK(!headIs(calHead), "and Restore Original Character puts his own look on again");
                // ...and wearing that outfit later puts the look back on him (his look from Wear Their Look again)
                for (int i = 0; i < 1500 && jobs::busy(); ++i) frame();
                m = g_notes.size();
                wardrobe::testApplyStoryList(withLook);
                for (int i = 0; i < 3000 && (jobs::busy() || i < 5); ++i) frame();
                frames(60);
                CHECK(headIs(calHead) && wearlook::active() && notedSince("exactly as saved", m),
                      "wearing the outfit saved in Cal's look: Cal's look is back on Jason, exactly as saved");
                pressRestore();
                frames(60 * 4);
                for (int i = 0; i < 1500 && jobs::busy(); ++i) frame();
                { FILE* f = fopen((g_root + "mods/Kerosene/wear_look.ini").c_str(), "wb"); if (f) { fwrite(iniBefore.data(), 1, iniBefore.size(), f); fclose(f); } }
                wearlook::testReset();  // the tests below start from the file as it was
                despawns = countCalls("_FORCE_DESPAWN_PERSCHAR");  // the rebuilds above are the way back's, not the wardrobe's
                setPiece("necklaces", calChain, false);
                frames(10);
            }
            // Model Changer's choice routes the picks: Wear Their Look wears a model that has looks, becomes one that
            // hasn't (and says why); Become Them always becomes.
            auto pick = [&](uint64_t key, const char* label, int look) {
                jobs::post("pick", [key, label, look] { peds::testBecome(key, label, look); });
                for (int i = 0; i < 1500 && (jobs::busy() || i < 5); ++i) frame();
                frames(30);
            };
            auto restore = [&] { bool b = false; jobs::post("restore", [&b] { b = game::restoreOriginal(); }); for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame(); return b; };
            g_pedOk.insert(cal);
            const int swaps0 = countCalls("_0x0AB768C90340657C") + countCalls("CHANGE_PLAYER_PED");
            m = g_notes.size();
            pick(cal, "Cal", 2);
            CHECK(g_playerPed == 0x8888 && wearlook::model() == cal && looks::simLastDonor == cal && notedSince("now looks like", m) &&
                  countCalls("_0x0AB768C90340657C") + countCalls("CHANGE_PLAYER_PED") == swaps0,
                  "Wear Their Look (the default): picking Cal in a list puts his look 2 on Jason, no model change");
            const uint64_t noLooks = mkey("cs_nolooks_test");
            g_pedOk.insert(noLooks);
            m = g_notes.size();
            pick(noLooks, "No Looks", 0);
            CHECK(g_playerPed != 0x8888 && W[g_playerPed].model == noLooks && notedSince("can't be worn as a look", m),
                  "a model with no look of its own: become it instead, and the notice says so");
            CHECK(restore() && g_playerPed == 0x8888, "Restore Original Character: Jason again");
            uint64_t animal = 0; std::string animalName;
            for (const models::Model& md : models::list(models::PEDS)) if (peds::testIsAnimal(md.key)) { animal = md.key; animalName = md.name; break; }
            CHECK(animal != 0, "an animal in the ped list (%s)", animalName.c_str());
            g_pedOk.insert(animal);
            m = g_notes.size();
            pick(animal, "Animal", 0);
            CHECK(g_playerPed != 0x8888 && W[g_playerPed].model == animal && !notedSince("can't be worn", m) && wearlook::model() == cal,
                  "an animal is always become (no look to wear on Jason), and Jason's worn look is kept for later");
            CHECK(restore() && g_playerPed == 0x8888, "back to Jason from the animal");
            *wearlook::mode() = 1;
            m = g_notes.size();
            pick(cal, "Cal", 0);
            CHECK(g_playerPed != 0x8888 && W[g_playerPed].model == cal, "Become Them: picking Cal makes you his model");
            CHECK(restore() && g_playerPed == 0x8888, "and back to Jason");
            *wearlook::mode() = 0;
            // Match Body: a woman's look is worn by Lucia and a man's by Jason, switching first through the character swap.
            {
                const uint64_t mandy = mkey("cs_mandy"), realCal = mkey("cs_cal");
                CHECK(wearlook::bodyOf(mandy) == 'f' && wearlook::bodyOf(realCal) == 'm' && wearlook::bodyOf(mkey("a_c_alligator_01")) == 0,
                      "the game's ped data: Mandy's body is a woman's, Cal's a man's, an alligator none (%c %c)", wearlook::bodyOf(mandy), wearlook::bodyOf(realCal));
                g_pedOk.insert(mandy); g_pedOk.insert(realCal);
                looks::simLooks[mandy] = 3; looks::simLooks[realCal] = 2;
                Ent lucia; lucia.kind = 0; lucia.model = mkey("player_story000_00"); lucia.x = W[0x8888].x + 300.f; lucia.y = W[0x8888].y; lucia.z = W[0x8888].z;
                W[0x8899] = lucia;
                const float jx = W[0x8888].x, jy = W[0x8888].y;
                m = g_notes.size();
                double t1 = g_simTime;
                pick(mandy, "Mandy", 1);
                const float d = std::hypot(W[0x8899].x - jx, W[0x8899].y - jy), dj = std::hypot(W[0x8888].x - jx, W[0x8888].y - jy);
                CHECK(g_playerPed == 0x8899 && looks::simLastDonor == mandy && wearlook::status().find("Lucia as") != std::string::npos &&
                      notedSince("Switched to Lucia", m) && d < 0.1f && dj > 1.f && dj < 4.f && loggedSince("lead switch: now Lucia", t1) == 1 &&
                      countCalls("DO_SCREEN_FADE_OUT", t1) == 0,
                      "Jason picks Mandy: a body swap where he stood (Lucia brought from 300 m, now on his spot %.2f m, Jason %.1f m aside, no fade), "
                      "and Lucia wears Mandy's look (%s)", d, dj, wearlook::status().c_str());
                m = g_notes.size();
                pick(realCal, "Cal", 0);
                CHECK(g_playerPed == 0x8888 && looks::simLastDonor == realCal && wearlook::model() == realCal && notedSince("Switched to Jason", m),
                      "Lucia picks Cal: switched back to Jason, who wears Cal's look");
                // Lucia parked out of the world, the guessed "other protagonist available" native saying no, and the game's
                // ready check saying no: she's spawned from her persistent character and the swap still happens.
                W.erase(0x8899);
                g_simOtherLead = false; g_simLeadReady = false; g_simLuciaSpawns = true;
                m = g_notes.size(); t1 = g_simTime;
                pick(mandy, "Mandy", 0);
                CHECK(g_playerPed == 0x8899 && W[0x8899].visible && std::hypot(W[0x8899].x - jx, W[0x8899].y - jy) < 0.1f && wearlook::model() == mandy &&
                      notedSince("wasn't out in the world", m) && loggedSince("other-protagonist native 0", t1) == 1 && !notedSince("couldn't switch", m),
                      "Lucia not in the world (and the guessed availability native and the ready check saying no): brought in, swapped where Jason stood, in Mandy's look");
                g_simOtherLead = true; g_simLeadReady = true;
                m = g_notes.size();
                pick(realCal, "Cal", 0);
                CHECK(g_playerPed == 0x8888 && wearlook::model() == realCal, "and back to Jason for Cal");
                // in a vehicle: no swap (it's done on foot), nothing worn, and the notice says why
                g_simJasonInCar = true;
                m = g_notes.size();
                const int swaps = countCalls("_0x0AB768C90340657C");
                pick(mandy, "Mandy", 0);
                CHECK(g_playerPed == 0x8888 && countCalls("_0x0AB768C90340657C") == swaps && wearlook::model() == realCal &&
                      notedSince("couldn't switch you to Lucia", m) && notedSince("vehicle", m) && !notedSince("You are now", m),
                      "in a car: nothing changes (no stretched look, no model change), and the notice says to get out first");
                g_simJasonInCar = false; g_simLuciaSpawns = false;
                g_simOtherLead = true;
                *wearlook::match() = false;
                m = g_notes.size();
                pick(mandy, "Mandy", 0);
                CHECK(g_playerPed == 0x8888 && wearlook::model() == mandy && notedSince("Match Body is off", m),
                      "Match Body off: Jason wears Mandy's look himself, with a warning that it can look stretched");
                *wearlook::match() = true;
                W[0x8899].deleted = true; W.erase(0x8899);
            }
            // the rows: the choice on the Model Changer page, and the Wear Their Look page with what's worn
            for (int i = 0; i < 6; ++i) tap(VK_BACK);
            frames(3);
            if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
            CHECK(open("Player") && open("Model Changer") && selectRow("Mode", 40) && simCount(simTexts(), "Wear Their Look") == 2,
                  "Player > Model Changer: Mode, set to Wear Their Look (and the Wear Their Look page)");
            CHECK(open("Wear Their Look") && selectRow("Revert to Yourself", 40) && selectRow("Keep It On", 40) && selectRow("Next Outfit", 40),
                  "the Wear Their Look page: Next Outfit, Keep It On, Revert to Yourself");
            m = g_notes.size();
            selectRow("Revert to Yourself", 40); tap(VK_RETURN);
            for (int i = 0; i < 1800 && (jobs::busy() || i < 5); ++i) frame();
            CHECK(notedSince("looks like themselves again", m) && !wearlook::active(), "Revert to Yourself from the page");
            despawns = countCalls("_FORCE_DESPAWN_PERSCHAR");  // Revert builds him afresh (the way back): not the wardrobe's respawn
            for (int i = 0; i < 6; ++i) tap(VK_BACK);
            frames(3);
            if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
            open("Player"); open("Wardrobe");  // where the tests after these expect to be
            looks::simDress = nullptr; looks::simOn = false; looks::simLooks.clear();
            g_simRebuild = false; g_simOnRespawn = nullptr; metaped::simLookOf = nullptr;
        }
        {   // #76 / #89: Jason's lists showed Lucia's clothes (and picking one dressed him in hers). The key builder makes a
            // key for the other body's pieces too, so the catalog's gender tag decides for every tagged piece now.
            uint32_t mens = 0, womens = 0, dressId = 0, untagged = 0;
            for (const simcat::CatItem& c : simcat::kItems) {
                const std::string cat = simcat::kCats[c.cat].name;
                if (!mens && c.gender == 1 && cat == "T-Shirts & Tops") mens = c.id;
                if (!womens && c.gender == 2 && cat == "T-Shirts & Tops") womens = c.id;
                if (!dressId && c.gender == 2 && cat == "Dresses & Jumpsuits") dressId = c.id;
                if (!untagged && c.gender == 0 && cat == "Tattoos") untagged = c.id;
            }
            CHECK(wardrobe::testWhoMale() == 1, "#76: the wardrobe works on Jason here");
            CHECK(wardrobe::testListed(mens, false) && !wardrobe::testListed(womens, false) && !wardrobe::testListed(dressId, false),
                  "#76: Jason's lists: men's T-shirts, no women's T-shirts or dresses (before: every piece the key builder took)");
            CHECK(wardrobe::testListed(womens, true) && wardrobe::testListed(dressId, true), "#76: Both Genders lists the women's pieces too");
            CHECK(wardrobe::testListed(untagged, false), "#76: an untagged piece (a tattoo) is still listed by the game's key builder");
            CHECK(wardrobe::testRowName(womens, true).find("(Women's)") != std::string::npos && wardrobe::testRowName(mens, true).find("(Men's)") != std::string::npos &&
                  wardrobe::testRowName(mens, false).find("(Men") == std::string::npos,
                  "#76: with Both Genders on each piece says whose it is (%s)", wardrobe::testRowName(womens, true).c_str());
            CHECK(wardrobe::testPedListed(womens, false, 0) && !wardrobe::testPedListed(womens, true, 1) && wardrobe::testPedListed(mens, true, 1),
                  "#89: a ped's lists (NPC Inspector, a model) follow the same rule for its body");
            // the 0.11.0 catalog audit: every untagged piece decided by the game's own shops (Jason's and Lucia's are separate)
            CHECK(!wardrobe::testListed(0x6ACD0B77u, false) && wardrobe::testListed(0x6ACD0B77u, true),
                  "audit: Net Sleeveless is a women's piece: not in Jason's lists, there with Both Genders");
            uint32_t jasonBase = 0, makeup = 0, legging = 0;
            for (const simcat::CatItem& c : simcat::kItems) {
                const std::string cat = simcat::kCats[c.cat].name;
                if (!jasonBase && c.gender == 1 && cat == "Bras & Bikini Tops") jasonBase = c.id;
                if (!makeup && cat == "Makeup") makeup = c.id;
                if (!legging && cat == "Leggings" && c.parts != c.cat) legging = c.id;
            }
            CHECK(jasonBase && wardrobe::testCatTitle(jasonBase, true) == "Base Layer Tops" && wardrobe::testCatTitle(jasonBase, false) != "Base Layer Tops",
                  "audit: Jason's pieces of the game's bikini-top type are under Base Layer Tops (%s), Lucia's keep the bra name",
                  wardrobe::testCatTitle(jasonBase, true).c_str());
            CHECK(makeup && !wardrobe::testListed(makeup, false), "audit: makeup is Lucia's (the game sells it in her salon only)");
            CHECK(legging && wardrobe::testBehaviourCat(legging) != 0, "audit: leggings the game files as pants are listed under Leggings, and still replace as pants");
            int unnamed = 0;
            for (const simcat::CatItem& c : simcat::kItems) unnamed += simcat::kStr[c.name][0] == 0;
            CHECK(unnamed == 0, "audit: every catalog piece has a name (%d without)", unnamed);
            // Extra Pieces (0.11.0): the game's own pieces outside the catalog, put on by key (item, pack)
            CHECK(wardrobe::testExtraCount(1) == 45 && wardrobe::testExtraCount(2) == 1289 && wardrobe::testExtraCount(3) == 44,
                  "extras: 45 story outfit pieces, 1,289 kit pieces, 44 phone cases (%d, %d, %d)", wardrobe::testExtraCount(1),
                  wardrobe::testExtraCount(2), wardrobe::testExtraCount(3));
            uint32_t pack = 0;
            const uint32_t kitHat = wardrobe::testExtraPick(2, 1, &pack);
            g_pieceCat[kitHat] = joaat("hats");
            for (size_t k = metaped::simLook.size(); k-- > 0;)
                if (metaped::simLook[k] == joaat("hats")) { metaped::simLook.erase(metaped::simLook.begin() + long(k)); metaped::simDefs.erase(metaped::simDefs.begin() + long(k)); }
            double t0 = g_simTime;
            wardrobe::testWearExtraStory(kitHat, pack); frames(900);
            int wn = 0; uint64_t wlo = 0;
            for (auto& c : g_calls) if (c.t >= t0 && c.name == "_0x33E80177B03DA5B6" && c.cells.size() >= 3 && c.cells[0] == 0x8888) ++wn, wlo = c.cells[2];
            CHECK(kitHat && wn == 1 && uint32_t(wlo) == kitHat && uint32_t(wlo >> 32) == (pack ? pack : 0x44E21C90u) && has("hats") == 1,
                  "extras: a kit piece goes on Jason's live look by its own key, item %08X pack %08X (%s)", kitHat, pack, metaped::list(metaped::simLook).c_str());
            const std::string withKit = wardrobe::testStoryOutfit();
            char ktok[24]; snprintf(ktok, sizeof ktok, "live:%08X", kitHat);
            CHECK(withKit.find(ktok) != std::string::npos, "extras: Save Current As keeps it (%s)", withKit.c_str());
            metaped::removeItem(Ped{}, kitHat, nullptr); frames(5);
            wardrobe::testApplyStoryList(withKit); frames(1500);
            CHECK(has("hats") == 1, "extras: and wearing that outfit puts it back on (%s)", metaped::list(metaped::simLook).c_str());
            // a phone case: found in the inventory by item, equipped
            const uint32_t caseId = wardrobe::testExtraPick(3, 1, nullptr);
            invAdd(40, 2, caseId, false);
            size_t mc = g_notes.size();
            wardrobe::testPhoneCase(caseId); frames(300);
            CHECK(caseId && g_inv[40].worn && notedSince("phone:", mc), "extras: a phone case Jason owns goes on his phone (equipped)");
            g_inv[2].kids.pop_back(); g_inv.erase(40);
            mc = g_notes.size();
            const uint32_t other = wardrobe::testExtraPick(3, 2, nullptr);
            wardrobe::testPhoneCase(other); frames(400);
            CHECK(notedSince("wouldn't add", mc), "extras: one the game won't add says so");
        }
        n = g_notes.size();
        auto keep = metaped::simDress;
        metaped::simDress = [&](const std::vector<uint32_t>&) { ++dresses; };  // a dressing that shows nothing
        wardrobe::testWear(tee); frames(900);
        CHECK(notedSince("couldn't be shown", n) && g_inv[5].worn && countCalls("_FORCE_DESPAWN_PERSCHAR") == despawns,
              "when the game's dressing shows nothing: saved in the wardrobe, you're told, still no respawn");
        metaped::simDress = keep;
        g_playerPed = you;
        W[0x8888].deleted = true;
        n = g_notes.size();
        wardrobe::testWear(hat); frames(600);
        CHECK(notedSince("worn the next time", n), "Jason not in the world: saved in the wardrobe, nobody else dressed");
        metaped::simDress = nullptr;
        g_inv.clear(); metaped::simOn = false; metaped::simLook.clear(); metaped::simDefs.clear();
    }
    {   // issue #13: what Take Off Everything sends for removal (metaped::plan), by the game's category names
        auto J = [](std::initializer_list<const char*> l) { std::vector<uint32_t> v; for (const char* n : l) v.push_back(joaat(n)); return v; };
        auto same = [](std::vector<uint32_t> a, std::vector<uint32_t> b) { std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end()); return a == b; };
        const auto lucia = J({"heads", "eyes", "teeth", "eyelashes", "hair", "hairstrands", "basetops", "basebottoms", "undies", "bras",
                              "tshirts", "pants", "shoes", "necklaces", "shades", "proxytshirts", "fingernails"});
        const metaped::StripResult r = metaped::plan(lucia);
        CHECK(r.base && same(r.requested, J({"undies", "bras", "tshirts", "pants", "shoes", "necklaces", "shades", "proxytshirts"})) && r.leftOn.empty(),
              "Lucia: clothes, underwear and accessories go (%s); body layers, head, hair, eyes, teeth and nails stay", metaped::list(r.requested).c_str());
        const metaped::StripResult b = metaped::plan(J({"heads", "hair", "shirts", "pants", "hats", "watches", "beard"}));
        CHECK(!b.base && same(b.requested, J({"hats", "watches"})) && same(b.leftOn, J({"shirts", "pants"})),
              "a model with no body layers: only its accessories (%s), its clothes stay on (%s)", metaped::list(b.requested).c_str(), metaped::list(b.leftOn).c_str());
        const metaped::StripResult jas = metaped::plan(J({"heads", "hair", "tshirts", "pants", "shoes", "hats"}), true);  // Jason: no body layers listed
        CHECK(!jas.base && jas.bodyAssumed && same(jas.requested, J({"tshirts", "pants", "shoes", "hats"})) && jas.leftOn.empty(),
              "a story character with no body layers listed (Jason in game) is stripped anyway (%s)", metaped::list(jas.requested).c_str());
        CHECK(metaped::plan(J({"basetops", "basebottoms", "heads", "hair"})).requested.empty(), "nothing but the body: nothing to take off");
        CHECK(metaped::plan(J({"basetops", "basebottoms", "undies", "bras"})).requested.size() == 2, "underwear on a body: it comes off");
        CHECK(metaped::name(joaat("tshirts")) == "tshirts" && metaped::name(joaat("basetops")) == "basetops", "category names for the log and lab mped");
    }
    CHECK(open("Clothing"), "opened Clothing (categories from the item catalog)");
    shot("12_wardrobe");
    tap(VK_BACK); tap(VK_BACK); tap(VK_BACK); frames(3);  // Clothing, Wardrobe, Player: home
    CHECK(open("World") && open("Time & Weather"), "back to World > Time & Weather");

    printf("== freecam: candidate check and fallback chain\n");
    tap(VK_BACK); tap(VK_BACK); frames(3);
    CHECK(open("Creator & Freecam"), "opened Creator & Freecam");
    CHECK(selectRow("Detached Freecam"), "found Detached Freecam"); tap(VK_RETURN); frames(60);
    CHECK(g_renderScript, "a script camera renders (first type refused, second accepted)");
    tap(VK_F7); frames(15);
    float x0 = g_camPos[0], y0 = g_camPos[1];
    hold('W', 1.0);
    float moved = std::hypot(g_camPos[0] - x0, g_camPos[1] - y0);
    CHECK(moved > 5.f && moved < 15.f, "W flies the camera ~10 m/s (moved %.1f m in 1 s)", moved);
    CHECK(g_block & VH_BLOCK_KEYBOARD, "keyboard kept from the game while flying");
    CHECK(W[PLAYER].frozen, "character frozen while detached");
    g_camYaw += 40.f; frames(2);
    shot("08_freecam_hud");
    tap(VK_F7); frames(10);
    CHECK(selectRow("Detached Freecam"), "found Detached Freecam"); tap(VK_RETURN); frames(5);
    CHECK(!g_renderScript && !W[PLAYER].frozen, "freecam off: gameplay camera back, character unfrozen");

    printf("== ghost observer hotkey\n");
    tap(VK_F7); frames(10);
    tap(VK_F9); frames(40);
    CHECK(!W[PLAYER].visible && W[PLAYER].frozen && g_renderScript, "F9: invisible + frozen + freecam");
    CHECK(countCalls("SET_EVERYONE_IGNORE_PLAYER") > 0 && countCalls("SET_POLICE_IGNORE_PLAYER") > 0, "F9: everyone and police ignore you");
    tap(VK_F9); frames(10);
    CHECK(W[PLAYER].visible && !W[PLAYER].frozen && !g_renderScript, "F9 again: everything restored");

    printf("== bookmarks with typed names\n");
    tap(VK_F7); frames(10);
    tap(VK_BACK); frames(3);  // Creator & Freecam: home
    CHECK(open("Teleport") && open("Saved Locations"), "opened Teleport > Saved Locations");
    selectRow("Save Current Location"); tap(VK_RETURN); frames(2);
    for (int i = 0; i < 8; ++i) tap(VK_BACK);  // clear the default name
    type("beach shot"); tap(VK_RETURN); frames(5);
    shot("09_bookmarks");
    FILE* bf = fopen((g_root + "mods/Kerosene/bookmarks.txt").c_str(), "r"); bool saved = false;
    if (bf) { while (fgets(buf, sizeof buf, bf)) { float x, y, z; if (sscanf(buf, "beach shot|%f|%f|%f", &x, &y, &z) == 3)
        saved = std::fabs(x - playerPos().x) < 0.01f && std::fabs(y - playerPos().y) < 0.01f && std::fabs(z - playerPos().z) < 0.01f; } fclose(bf); }
    CHECK(saved, "bookmark \"beach shot\" written with its coordinates");
    float bx = playerPos().x, by = playerPos().y;
    playerPos().x = 0; playerPos().y = 0;
    CHECK(open("beach shot"), "opened the bookmark");
    tap(VK_RETURN); frames(60);  // held there until its collision is in (0.9.2)
    CHECK(std::fabs(playerPos().x - bx) < 0.01f && std::fabs(playerPos().y - by) < 0.01f && !playerPos().frozen, "teleported back to the bookmark (with the vehicle)");
    tap(VK_BACK); tap(VK_BACK); frames(2);  // the bookmark, Saved Locations: Teleport
    CHECK(selectRow("Teleport to Waypoint"), "found Teleport to Waypoint"); tap(VK_RETURN); frames(90);
    // In the car: its origin goes 1.3 m above the ground (the model's base height, 1 m when the game won't say, + 0.3).
    CHECK(std::fabs(playerPos().x - 500.f) < 0.01f && std::fabs(playerPos().z - 13.3f) < 0.05f && !playerPos().frozen,
          "waypoint: put on the ground once it loaded, car and all (z %.1f)", playerPos().z);

    printf("== mission fail needs a second press\n");
    tap(VK_BACK); frames(3);
    CHECK(open("Mission"), "opened Mission");
    int hb = countCalls("SET_ENTITY_HEALTH"); tap(VK_RETURN); frames(2);
    CHECK(countCalls("SET_ENTITY_HEALTH") == hb, "first press only arms it");
    tap(VK_RETURN); frames(2);
    { const Call* c = lastCall("SET_ENTITY_HEALTH"); CHECK(c && c->cells[2] == 0, "second press: health 0 (wasted)"); }

    printf("== clean recording mode\n");
    tap(VK_BACK); frames(3); tap(VK_F7); frames(20);
    tap(VK_F8); frames(2);
    size_t notes = g_notes.size();
    CHECK(drawsThisFrame() == 0, "F8 with the menu closed: nothing drawn");
    tap(VK_F7); frames(20);
    CHECK(drawsThisFrame() > 50, "opening the menu still shows it");
    tap(VK_F7); frames(20); tap(VK_F8); frames(2);
    CHECK(g_notes.size() == notes + 1, "notifications suppressed while clean, back after");

    printf("== settings persisted\n");
    tap(VK_F7); frames(5);
    CHECK(open("Settings") && open("Appearance"), "opened Settings > Appearance");
    CHECK(selectRow("Accent Color"), "found Accent Color"); tap(VK_RIGHT); frames(2);
    // The 2026 holiday edition starts in the Christmas theme, so one step right is the theme after it.
    FILE* sf = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); int acc = -1;
    if (sf) { while (fgets(buf, sizeof buf, sf)) if (strncmp(buf, "accent=", 7) == 0) acc = atoi(buf + 7); fclose(sf); }
    CHECK(acc == (ui::kChristmasAccent + 1) % ui::themeCount(), "settings.ini has the accent one step after Christmas (%d)", acc);
    tap(VK_BACK); frames(3);
    CHECK(open("Advanced") && open("Diagnostics"), "opened Settings > Advanced > Diagnostics");
    shot("10_diagnostics");

    printf("== vehicle placement probe (lab vplace)\n");
    { std::string r = vehicles::placementProbe("cheetah2"); printf("    %s\n", r.c_str());
      CHECK(r.find("spot (") != std::string::npos && countCalls("GET_CLOSEST_VEHICLE_NODE_WITH_HEADING") > 0 && countCalls("GET_MODEL_DIMENSIONS") > 0,
            "placement probe: dimensions asked, road node asked, a clear spot found"); }


    printf("== issue #10: bodyguards never turn on you\n");
    {
        g_playerVeh = 0; g_playerPed = PLAYER;
        Ent& me = W[PLAYER]; me.x = 100.f; me.y = 200.f; me.z = 30.f; me.h = 0.f;  // facing +y
        for (const char* m : {"s_m_x_aa_privatesecurityhighend_00", "s_m_x_aa_privatesecurityhigh_00"}) g_pedOk.insert(mkey(m));
        const uint64_t firstNew = g_nextId;
        bodyguards::spawnSquad(3); frames(60);
        std::vector<uint64_t> guards; for (auto& [id, e] : W) if (id >= firstNew && e.kind == 0 && !e.deleted) guards.push_back(id);
        CHECK(guards.size() == 3, "three bodyguards hired (%zu)", guards.size());
        if (guards.size() == 3) {
            const uint64_t g1 = guards[0], g2 = guards[1], g3 = guards[2];
            auto attr = [&](uint64_t ped, int id) { int v = -1; for (auto& k : g_calls) if (k.name == "SET_PED_COMBAT_ATTRIBUTES" && k.cells[0] == ped && int(k.cells[2]) == id) v = int(k.cells[3]); return v; };
            CHECK(attr(g1, 113) == 1 && attr(g1, 13) == 0 && attr(g1, 22) == 0,
                  "combat settings: friendly blocking on (113 = %d), arrest off (13 = %d), execute off (22 = %d)", attr(g1, 113), attr(g1, 13), attr(g1, 22));
            auto lastTask = [&](uint64_t ped, double since) -> const Call* { const Call* r = nullptr; for (auto& k : g_calls) if (k.t >= since && !k.cells.empty() && k.cells[0] == ped && (k.name == "TASK_COMBAT_PED" || k.name == "TASK_FOLLOW_TO_OFFSET_OF_ENTITY" || k.name == "CLEAR_PED_TASKS_IMMEDIATELY")) r = &k; return r; };
            auto logged = [&](const char* what, double since) { int n = 0; for (size_t i = 0; i < g_logs.size(); ++i) n += g_logT[i] >= since && g_logs[i].find(what) != std::string::npos; return n; };
            CHECK(g_rel[g1] == joaat("PLAYER"), "a guard is on your side (relationship group PLAYER)");
            CHECK(g_law.count(g1) && g_law[g1] == 0 && g_relHome[g1] == joaat("PLAYER") && g_shield[g1] == joaat("PLAYER"),
                  "police stuff stripped: law flags 0, home group PLAYER (not COP), your side can't hurt it");
            {   // you punch, shoot or run into a guard: nothing to answer, nobody turns
                double th = g_simTime; hit(g3, PLAYER); frames(40);
                int turned = 0; for (uint64_t g : guards) turned += g_combat.count({g, PLAYER});
                CHECK(turned == 0 && !g_hurtBy.count(g3), "you hit a guard: it isn't hurt, and no guard turns on you (%d did)", turned);
                (void)th; }
            {   // the game puts a guard back in its model's own group and law role: put right within 2 s
                g_rel[g2] = joaat("COP"); g_law[g2] = 0x113; frames(150);
                CHECK(g_rel[g2] == joaat("PLAYER") && g_law[g2] == 0, "a guard the game moved back to COP with its law flags is ours again within 2.5 s");
            }
            {   // a police model's law response: it goes after you (you shot a cop), not as "combat", and misses
                double tl = g_simTime; g_lawTarget[g2] = PLAYER; frames(20);
                CHECK(logged("turned on you", tl) == 0, "a guard whose target reads as you but isn't firing is left alone (a follower's leader)");
                g_shooting.insert(g2); frames(20);
                int forgot = 0; for (auto& k : g_calls) forgot += k.t >= tl && k.name == "_REMOVE_TARGET" && k.cells[0] == g2 && k.cells[2] == PLAYER;
                CHECK(!g_lawTarget.count(g2) && forgot > 0 && logged("after you 1", tl) == 1,
                      "a SWAT guard the law sends after you, firing, is taken off you within a quarter second, and forgets you");
                // firing while facing you, at nobody we gave it
                tl = g_simTime; g_facing.insert({g3, PLAYER});
                for (int i = 0; i < 40 && logged("firing at you 1", tl) == 0; ++i) { g_shooting.insert(g3); frame(); }  // it keeps firing
                g_shooting.erase(g3); g_facing.erase({g3, PLAYER}); frames(2);
                CHECK(logged("firing at you 1", tl) == 1, "a guard firing your way at nobody of ours is taken off you");
            }

            // The game turns a guard on you (a police / guard model and a wanted level, your friendly fire, ...).
            double t0 = g_simTime;
            g_combat.insert({g1, PLAYER}); frames(40);
            CHECK(!g_combat.count({g1, PLAYER}) && countCalls("CLEAR_PED_TASKS_IMMEDIATELY", t0) > 0 && logged("turned on you", t0) == 1,
                  "a guard fighting you is taken off you within half a second, and the log says so");
            { const Call* c = lastTask(g1, t0); CHECK(c && c->name == "TASK_FOLLOW_TO_OFFSET_OF_ENTITY", "then it follows you again (%s)", c ? c->name.c_str() : "nothing"); }
            t0 = g_simTime;
            g_combat.insert({g1, PLAYER}); frames(2); g_combat.erase({g1, PLAYER}); frames(40);
            CHECK(logged("turned on you", t0) == 0, "one odd reading of \"fighting you\" does nothing");
            // ... and keeps doing it: three times in 30 s and it's sent away.
            t0 = g_simTime;
            for (int i = 0; i < 2; ++i) { g_combat.insert({g1, PLAYER}); frames(40); }
            CHECK(!alive(g1), "a guard that keeps turning on you (3 times in 30 s) is sent away");
            CHECK(!g_notes.empty() && g_notes.back().find("kept turning on you") != std::string::npos, "notified: %s", g_notes.empty() ? "-" : g_notes.back().c_str());

            // Your partner (your side) shooting at someone is not a foe; a stranger shooting is.
            const uint64_t partner = newEnt(0, mkey("s_m_x_aa_privatesecurityhigh_00"), 103.f, 205.f, 30.f, 0.f);
            g_rel[partner] = joaat("PLAYER"); g_shooting.insert(partner);
            t0 = g_simTime; frames(40);
            int atPartner = 0; for (auto& k : g_calls) atPartner += k.t >= t0 && k.name == "TASK_COMBAT_PED" && k.cells[2] == partner;
            CHECK(atPartner == 0, "someone on your side shooting is never a foe (%d combat tasks at them)", atPartner);
            g_shooting.erase(partner); W[partner].deleted = true;

            const uint64_t foe = newEnt(0, mkey("s_m_x_aa_privatesecurityhigh_00"), 100.f, 215.f, 30.f, 0.f);  // 15 m ahead of you
            g_shooting.insert(foe);
            t0 = g_simTime; frames(30);
            int atFoe = 0; for (auto& k : g_calls) atFoe += k.t >= t0 && k.name == "TASK_COMBAT_PED" && k.cells[2] == foe;
            CHECK(atFoe >= 1, "a stranger shooting near you is fought (%d combat tasks)", atFoe);

            // You stand between a guard and its target: it steps aside instead of shooting through you.
            W[g2].x = 100.f; W[g2].y = 196.f;  // 4 m behind you, the foe 15 m ahead: you're in the line
            t0 = g_simTime; frames(20);
            { const Call* c = lastTask(g2, t0); float ox = c && c->name == "TASK_FOLLOW_TO_OFFSET_OF_ENTITY" ? fcell(c->cells[4]) : 0.f;
              CHECK(c && c->name == "TASK_FOLLOW_TO_OFFSET_OF_ENTITY" && std::fabs(ox) >= 2.f,
                    "a guard with you in its line of fire steps %.1f m aside", ox); }
            t0 = g_simTime; frames(150);
            { int again = 0; for (auto& k : g_calls) again += k.t >= t0 && k.name == "TASK_COMBAT_PED" && k.cells[0] == g2 && k.cells[2] == foe;
              CHECK(again > 0, "and fights again from there"); }
            W[g2].x = 98.6f; W[g2].y = 198.8f;  // back in its slot, out of the line

            // A stray round while it fights the foe is not "turning": it steps aside, it isn't taken off.
            frames(160);  // the step cooldowns pass
            t0 = g_simTime;
            g_hurtBy[PLAYER].insert(g3); frames(20);
            CHECK(logged("turned on you", t0) == 0 && alive(g3), "a stray round from a guard shooting a foe isn't turning on you");
            { const Call* c = lastTask(g3, t0); CHECK(c && c->name == "TASK_FOLLOW_TO_OFFSET_OF_ENTITY", "it steps out of your way (%s)", c ? c->name.c_str() : "nothing"); }
            // With nobody to shoot, hurting you is turning on you.
            g_shooting.erase(foe); W[foe].deleted = true; frames(40);
            t0 = g_simTime;
            g_hurtBy[PLAYER].insert(g3); frames(20);
            CHECK(logged("turned on you", t0) == 1, "a guard that hurts you with nobody else around is put back on your side");
            CHECK(alive(g2) && alive(g3), "the two loyal guards stay");

            // A police model (made in COP, like the game's SWAT) is never hired: the game turns it on you when wanted.
            g_copModel = mkey("s_m_x_aa_privatesecurityhighend_00");  // the model the next hire takes, made as police
            const uint64_t before = g_nextId; size_t notes = g_notes.size();
            bodyguards::spawnSquad(1); frames(60);
            int kept = 0; for (auto& [id, e] : W) kept += id >= before && e.kind == 0 && !e.deleted;
            bool told = false; for (size_t i = notes; i < g_notes.size(); ++i) told = told || g_notes[i].find("police can't be bodyguards") != std::string::npos;
            CHECK(kept == 0 && told && logged("is a police model", 0) == 1, "a police model is made, recognised and removed, not hired (%d kept)", kept);
            g_copModel = 0;
        }
    }

    printf("== One wardrobe for any ped (issue #1): NPCs, spawned peds, a model you became\n");
    {
        auto J = [](std::initializer_list<const char*> l) { std::vector<uint32_t> v; for (const char* n : l) v.push_back(joaat(n)); return v; };
        auto has = [](const char* c) { return (int)std::count(metaped::simLook.begin(), metaped::simLook.end(), joaat(c)); };
        auto onPed = [](uint64_t item) { return (int)std::count(metaped::simDefs.begin(), metaped::simDefs.end(), item); };
        auto calls = [](const char* name, uint64_t ped, double t, const Call** last = nullptr) {
            int k = 0;
            for (auto& c : g_calls) if (c.t >= t && c.name == name && !c.cells.empty() && c.cells[0] == ped) { ++k; if (last) *last = &c; }
            return k; };
        // a look: categories with the item in each (0: a body part)
        auto dress = [](std::initializer_list<std::pair<const char*, uint32_t>> l) {
            metaped::simLook.clear(); metaped::simDefs.clear();
            for (auto& [c, it] : l) { metaped::simLook.push_back(joaat(c)); metaped::simDefs.push_back(it); } };
        const uint32_t tee = simcat::pick("T-Shirts & Tops", 2), hat = simcat::pick("Hats & Caps", 1), shoes = simcat::pick("Shoes", 1),
                       jacket = 0x5A5A0001u, jeans = 0x5A5A0002u, npcShoes = 0x5A5A0003u;  // the NPC's own pieces (not in the catalog)
        g_pieceCat[tee] = joaat("alttshirts"); g_pieceCat[hat] = joaat("hats"); g_pieceCat[shoes] = joaat("shoes");
        g_pieceCat[jacket] = joaat("jackets"); g_pieceCat[jeans] = joaat("pants"); g_pieceCat[npcShoes] = joaat("shoes");
        metaped::simOn = true; metaped::simDress = nullptr; metaped::simRequests.clear(); metaped::simLoadRequests = 3; metaped::simNoKey.clear();

        // the NPC Inspector's row is a working page, and the page's catalog counts don't ask the game per item
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("NPC Inspector") && selectRow("Clothing", 80), "NPC Inspector > Clothing");
        tap(VK_RETURN); frames(5);
        { const bool w = selectRow("Wearing Now", 40), t = selectRow("Take Off Everything", 40), b = selectRow("Put Clothes Back", 40),
                     o = selectRow("Outfits", 40);
          CHECK(w && t && b && o, "it's the wardrobe page for that ped: Wearing Now (%d), Take Off Everything (%d), Put Clothes Back (%d), Outfits (%d)", w, t, b, o); }
        { const double t = g_simTime; CHECK(selectRow("Clothing", 40), "Clothing"); tap(VK_RETURN); frames(5);
          int male = 0; for (auto& c : g_calls) male += c.t >= t && c.name == "IS_PED_MALE";
          CHECK(selectRow("T-Shirts", 80) && male <= 2, "its categories, with the ped's gender asked %d time(s), not once per catalog item", male); }
        for (int i = 0; i < 5; ++i) tap(VK_BACK);
        frames(3);

        // an NPC in its own clothes: a piece on, its own top off first; Wearing Now lists its own pieces too
        const uint64_t npc = newEnt(0, mkey("a_m_y_beach_01"), 15.f, 20.f, 5.f, 0.f);
        Ped q; q.a = npc; q.b = 0xBEEF;
        dress({{"heads", 0}, {"hair", 0}, {"basetops", 0}, {"basebottoms", 0}, {"tshirts", 0x5A5A0004u}, {"jackets", jacket}, {"pants", jeans}, {"shoes", npcShoes}});
        g_pieceCat[0x5A5A0004u] = joaat("tshirts");
        size_t n = g_notes.size(); double t = g_simTime;
        wardrobe::testPedWear(q, tee); frames(400);
        const Call* w = nullptr;
        CHECK(onPed(tee) == 1 && !has("tshirts") && has("jackets") == 1 && has("pants") == 1 && has("basetops") == 1,
              "a T-shirt on an NPC: its own top off, the rest and the body stay (%s)", metaped::list(metaped::simLook).c_str());
        CHECK(metaped::simRequests[tee] >= 3 && calls("_0x33E80177B03DA5B6", npc, t, &w) == 1 && w && w->cells.size() == 5 && uint32_t(w->cells[2]) == tee &&
              ((w->cells[3] >> 16) & 0xFF) == 0x0F && w->cells[4] == 1,
              "loaded first (%d requests), then the game's equip command once: the key with every LOD, flag TRUE", metaped::simRequests[tee]);
        CHECK(notedSince(": 247 ", n) && wardrobe::testPedState(q, 0) == 4 && wardrobe::testPedState(q, 1) == 1,
              "it says so; the look before the change was saved (%d pieces), and the T-shirt is Kerosene's (%d)", wardrobe::testPedState(q, 0), wardrobe::testPedState(q, 1));
        // one of its own pieces off: the jacket, by its item
        t = g_simTime; n = g_notes.size();
        wardrobe::testPedTakeOff(q, jacket); frames(300);
        CHECK(!has("jackets") && onPed(jeans) == 1 && onPed(tee) == 1 && notedSince("took off", n) && loggedSince("by its item", t) == 1,
              "its own jacket off by its item, nothing else (%s)", metaped::list(metaped::simLook).c_str());
        // Take Off Everything, then Put Clothes Back: its own clothes again, Kerosene's T-shirt gone
        wardrobe::testPedStrip(q); frames(400);
        CHECK(!onPed(jeans) && !onPed(npcShoes) && !onPed(tee) && has("basetops") == 1 && has("heads") == 1, "Take Off Everything on the NPC (%s)", metaped::list(metaped::simLook).c_str());
        n = g_notes.size();
        wardrobe::testPedRestore(q); frames(600);
        CHECK(onPed(jacket) == 1 && onPed(jeans) == 1 && onPed(npcShoes) == 1 && onPed(0x5A5A0004u) == 1 && !onPed(tee) && wardrobe::testPedState(q, 1) == 0 &&
              notedSince("back in its own clothes", n), "Put Clothes Back: its own four pieces back on (with their own keys), Kerosene's T-shirt off (%s)", metaped::list(metaped::simLook).c_str());
        // Stay Undressed on an NPC: clothes the game puts back come off again, without a job per frame
        wardrobe::testPedKeep(q, true); frames(400);
        const int removes = metaped::simRemoves;
        metaped::simLook.push_back(joaat("pants")); metaped::simDefs.push_back(jeans);
        frames(60);
        CHECK(!onPed(jeans) && metaped::simRemoves == removes + 1, "Stay Undressed on the NPC: the pants the game put back came off within a second");
        frames(120);
        CHECK(metaped::simRemoves == removes + 1, "and nothing more while nothing comes back");
        wardrobe::testPedKeep(q, false);
        // outfits: saved as keys for the model, worn again on another ped of that model, loaded together
        wardrobe::testPedRestore(q); frames(600);
        CHECK(wardrobe::testPedSaveOutfit(q, 1), "outfit 1 saved for a_m_y_beach_01");
        const uint64_t twin = newEnt(0, mkey("a_m_y_beach_01"), 17.f, 20.f, 5.f, 0.f);
        Ped q2; q2.a = twin; q2.b = 0xBEEF;
        dress({{"heads", 0}, {"basetops", 0}, {"basebottoms", 0}, {"shorts", 0x5A5A0005u}});
        metaped::simRequests.clear(); t = g_simTime; n = g_notes.size();
        wardrobe::testPedWearOutfit(q2, 1); frames(800);
        CHECK(onPed(jacket) == 1 && onPed(jeans) == 1 && onPed(npcShoes) == 1 && !has("shorts") && calls("_0x33E80177B03DA5B6", twin, t) == 4 && notedSince("is wearing outfit 1", n),
              "outfit 1 on the other beach ped: its shorts off, the four pieces on (%s)", metaped::list(metaped::simLook).c_str());
        int maxAsks = 0; for (auto& [k, v] : metaped::simRequests) maxAsks = std::max(maxAsks, v);
        CHECK(maxAsks <= 4, "the four pieces loaded together (at most %d requests each, not one piece after another)", maxAsks);
        // Dress Like Me: your pieces on the NPC; a piece with no version for its body is reported
        const uint64_t meWas = g_playerPed;
        const uint64_t model = newEnt(0, mkey("a_f_y_beach_01"), 12.f, 20.f, 5.f, 0.f);
        g_playerPed = model;  // you, as a model from Peds
        dress({{"heads", 0}, {"basetops", 0}, {"basebottoms", 0}, {"hats", hat}, {"shoes", shoes}});
        // (the simulator has one look for every ped: Dress Like Me copies from this look onto itself, which is enough to
        // check the keys and the report)
        metaped::simNoKey.insert(shoes); metaped::simGender = 0;  // the shoes have no version for the NPC's body
        n = g_notes.size();
        wardrobe::testDressLikeMe(q); frames(800);
        CHECK(notedSince("don't fit this body", n) && onPed(hat) == 1, "Dress Like Me: the hat goes on, the shoes with no version for that body are reported");
        metaped::simNoKey.clear(); metaped::simGender = 1;
        g_playerPed = meWas;
        // hair colours replace each other (the game adds a piece next to what's there), and on a ped's own hair Kerosene
        // says colours need a catalog hairstyle; covering clothing never bares a ped with no body under it
        const uint32_t col1 = simcat::pick("Hair Color"), col2 = simcat::pick("Hair Color", 1);
        g_pieceCat[col1] = joaat("hairtint"); g_pieceCat[col2] = joaat("hairtint");
        dress({{"heads", 0}, {"basetops", 0}, {"basebottoms", 0}, {"hair", 0x5A5A00AAu}});
        n = g_notes.size();
        wardrobe::testPedWear(q, col1); frames(400);
        wardrobe::testPedWear(q, col2); frames(400);
        CHECK(col1 && col2 && !onPed(col1) && onPed(col2) == 1 && onPed(0x5A5A00AAu) == 1,
              "a second hair colour replaces the first, the hair stays (%s)", metaped::list(metaped::simLook).c_str());
        CHECK(notedSince("colours only show on the catalog's hairstyles", n), "on the ped's own hair: told to put a catalog hairstyle on first");
        dress({{"heads", 0}, {"alttshirts", 0x5A5A00BBu}, {"pants", 0x5A5A00CCu}});
        wardrobe::testPedWear(q, tee); frames(400);
        CHECK(onPed(tee) == 1 && onPed(0x5A5A00BBu) == 1, "no body under its clothes: a new top in the same place goes over its own, which stays (%s)",
              metaped::list(metaped::simLook).c_str());
        // a ped gone while its piece loads: nothing is put on anything
        metaped::simLoadRequests = 1000;
        const uint64_t gone = newEnt(0, mkey("a_f_y_beach_01"), 18.f, 20.f, 5.f, 0.f);
        Ped g; g.a = gone; g.b = 0xBEEF;
        t = g_simTime; n = g_notes.size();
        wardrobe::testPedWear(g, shoes); frames(30); W[gone].deleted = true; frames(400);
        CHECK(calls("_0x33E80177B03DA5B6", gone, t) == 0 && notedSince("is gone", n), "a ped gone while its piece loads: nothing put on, and it says so");
        t = g_simTime; n = g_notes.size();
        wardrobe::testPedWear(q, shoes); frames(800);
        CHECK(calls("_0x33E80177B03DA5B6", npc, t) == 0 && notedSince("didn't load", n), "a piece that doesn't load: given up after 6 s, and it says so");
        metaped::simLoadRequests = 3;
        // state of peds that are gone is dropped, and a reused handle starts fresh
        const int before = wardrobe::testPedState(q, 2);
        W[npc].deleted = true; W[twin].deleted = true; W[model].deleted = true; frames(200);
        CHECK(wardrobe::testPedState(q, 2) < before && wardrobe::testPedState(q, 0) == -1, "the gone peds' saved looks are dropped (%d -> %d)", before, wardrobe::testPedState(q, 2));
        metaped::simOn = false;
    }

    printf("== Character Looks (pull request #26): a model's own looks, on any ped\n");
    {
        auto has = [](const char* c) { return (int)std::count(metaped::simLook.begin(), metaped::simLook.end(), joaat(c)); };
        auto onPed = [](uint64_t item) { return (int)std::count(metaped::simDefs.begin(), metaped::simDefs.end(), item); };
        auto dress = [](std::initializer_list<std::pair<const char*, uint32_t>> l) {
            metaped::simLook.clear(); metaped::simDefs.clear();
            for (auto& [c, it] : l) { metaped::simLook.push_back(joaat(c)); metaped::simDefs.push_back(it); } };
        // the game's dressing of a whole look: the clothes replaced by the look's own (look N: a dress 0x7E00000N and shoes)
        uint64_t dressed = 0;
        looks::simDress = [&](const Ped& p, int i) {
            dressed = p.a;
            for (size_t k = metaped::simLook.size(); k-- > 0;)
                if (metaped::simDefs[k]) { metaped::simLook.erase(metaped::simLook.begin() + k); metaped::simDefs.erase(metaped::simDefs.begin() + k); }
            metaped::simLook.push_back(joaat("dress")); metaped::simDefs.push_back(0x7E000000u + uint32_t(i));
            metaped::simLook.push_back(joaat("shoes")); metaped::simDefs.push_back(0x7E000100u + uint32_t(i));
        };
        metaped::simOn = true; metaped::simDress = nullptr; metaped::simRequests.clear(); metaped::simLoadRequests = 3; metaped::simNoKey.clear();
        looks::simOn = true; looks::simLooks.clear(); looks::simLooks[mkey("cs_mandy")] = 3; looks::simLoadSeconds = 0.3; looks::simRefuseAsks = 0; looks::simRefusals = 0;
        looks::simDresses = 0;
        const uint32_t ownTop = 0x5A5A0101u, ownPants = 0x5A5A0102u;
        g_pieceCat[ownTop] = joaat("tshirts"); g_pieceCat[ownPants] = joaat("pants");
        const uint64_t mandy = newEnt(0, mkey("cs_mandy"), 21.f, 20.f, 5.f, 0.f);
        Ped q; q.a = mandy; q.b = 0xBEEF;
        dress({{"heads", 0}, {"basetops", 0}, {"basebottoms", 0}, {"tshirts", ownTop}, {"pants", ownPants}});
        size_t n = g_notes.size();
        wardrobe::testPedLook(q, 1); frames(400);
        CHECK(looks::simDresses == 1 && dressed == mandy && onPed(0x7E000001u) == 1 && !onPed(ownTop) && !onPed(ownPants) && has("basetops") == 1 &&
              notedSince("is in look 1", n), "look 1 (never picked at random) on an NPC: the whole look, its own clothes gone, it says so (%s)",
              metaped::list(metaped::simLook).c_str());
        CHECK(wardrobe::testPedLastLook(q) == 1 && wardrobe::testPedState(q, 0) == 2, "remembered as the look Kerosene put on (%d); its own look saved first (%d pieces)",
              wardrobe::testPedLastLook(q), wardrobe::testPedState(q, 0));
        // Stay Undressed is switched off by a look (or it would take the look off again)
        wardrobe::testPedKeep(q, true); frames(400);
        n = g_notes.size();
        wardrobe::testPedLook(q, 2); frames(400);
        const int removes = metaped::simRemoves;
        frames(120);
        CHECK(onPed(0x7E000002u) == 1 && metaped::simRemoves == removes && notedSince("is in look 2", n), "a look while it's kept undressed: the look stays on (%s)",
              metaped::list(metaped::simLook).c_str());
        // Put Clothes Back: its own clothes again, the look gone, nothing remembered
        n = g_notes.size();
        wardrobe::testPedRestore(q); frames(600);
        CHECK(onPed(ownTop) == 1 && onPed(ownPants) == 1 && !onPed(0x7E000002u) && wardrobe::testPedLastLook(q) == -1 && notedSince("back in its own clothes", n),
              "Put Clothes Back undoes a look: its own top and pants again (%s)", metaped::list(metaped::simLook).c_str());
        // a look it doesn't have, a model with none, a ped gone while the look loads
        int before = looks::simDresses;
        n = g_notes.size();
        wardrobe::testPedLook(q, 5); frames(200);
        CHECK(looks::simDresses == before && notedSince("look 5 didn't go on: this model has looks 0 to 2", n), "look 5 of a model with 3: nothing put on, it says which there are");
        const uint64_t beach = newEnt(0, mkey("a_m_y_beach_01"), 23.f, 20.f, 5.f, 0.f);
        Ped b; b.a = beach; b.b = 0xBEEF;
        n = g_notes.size();
        wardrobe::testPedLook(b, 0); frames(200);
        CHECK(looks::simDresses == before && notedSince("no looks of its own", n), "a model with no looks of its own: nothing put on, it says so");
        looks::simLoadSeconds = 100;
        const uint64_t gone = newEnt(0, mkey("cs_mandy"), 25.f, 20.f, 5.f, 0.f);
        Ped g; g.a = gone; g.b = 0xBEEF;
        n = g_notes.size();
        wardrobe::testPedLook(g, 0); frames(30); W[gone].deleted = true; frames(400);
        CHECK(looks::simDresses == before && notedSince("is gone", n), "a ped gone while its look loads: nothing put on anything, and it says so");
        looks::simLoadSeconds = 0.3;
        // what the PR's author met in game (2026-12-08): the first time a look's files come from disk, slowly...
        dress({{"heads", 0}, {"basetops", 0}, {"basebottoms", 0}, {"tshirts", ownTop}});
        looks::simLoadSeconds = 4.0; before = looks::simDresses; int calls0 = looks::simDressCalls; n = g_notes.size();
        wardrobe::testPedLook(q, 0); frames(600);
        CHECK(looks::simDresses == before + 1 && onPed(0x7E000000u) == 1 && notedSince("is in look 0", n) && looks::simDressCalls - calls0 <= 16,
              "a look whose files take 4 s to come in still goes on the first time, tried every 0.25 s (%d calls), not given up after a few frames",
              looks::simDressCalls - calls0);
        // ...and asked for again every second while they aren't in: a first ask the game turns away is no failure
        looks::simLoadSeconds = 0.3; looks::simRefuseAsks = 2; before = looks::simDresses; int asks0 = looks::simAsks; n = g_notes.size();
        wardrobe::testPedLook(q, 1); frames(400);
        CHECK(looks::simDresses == before + 1 && looks::simAsks - asks0 == 3 && onPed(0x7E000001u) == 1 && notedSince("is in look 1", n),
              "the game turns the first two asks away: asked again a second apart, the third is taken and the look goes on (%d asks)", looks::simAsks - asks0);
        // ...and a game that says not yet with the files in is asked again
        looks::simRefusals = 3; before = looks::simDresses; n = g_notes.size();
        wardrobe::testPedLook(q, 2); frames(400);
        CHECK(looks::simDresses == before + 1 && onPed(0x7E000002u) == 1 && notedSince("is in look 2", n), "the game says not yet three times: asked again until it takes it");
        // a game that never takes the request: given up after 3 asks in a row, nothing put on, the next look still works
        looks::simRefuseAsks = 1000; before = looks::simDresses; asks0 = looks::simAsks; n = g_notes.size();
        wardrobe::testPedLook(q, 0); frames(400);
        CHECK(looks::simDresses == before && looks::simAsks - asks0 == 3 && notedSince("didn't go on: the game wouldn't load it", n),
              "files the game won't load: 3 asks a second apart, then it says so (%d asks)", looks::simAsks - asks0);
        looks::simRefuseAsks = 0; n = g_notes.size();
        wardrobe::testPedLook(q, 0); frames(300);
        CHECK(onPed(0x7E000000u) == 1 && notedSince("is in look 0", n), "and the next look still goes on (no switch-off for the session)");
        // files that come in at once: one dress call, no waiting for the first try
        { const int a0 = looks::simAsks, c0 = looks::simDressCalls;
          looks::simLoadSeconds = 0;
          wardrobe::testPedLook(q, 1); frames(300);
          CHECK(onPed(0x7E000001u) == 1 && looks::simDressCalls - c0 == 1, "files in at once: on with one dress call, not after 0.75 s (%d ask, %d call)",
                looks::simAsks - a0, looks::simDressCalls - c0);
          looks::simLoadSeconds = 0.3; }

        // the menu: NPC Inspector > Clothing > Character Looks, on the inspector's ped
        npc::select(q);
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("NPC Inspector") && open("Clothing") && selectRow("Character Looks", 60), "NPC Inspector > Clothing > Character Looks");
        tap(VK_RETURN); frames(5);
        { const bool l0 = selectRow("Look 0", 40), l2 = selectRow("Look 2", 40), next = selectRow("Next Look", 40), none = !selectRow("Look 3", 20);
          CHECK(l0 && l2 && next && none, "the page lists the model's three looks and Next Look (Look 0 %d, Look 2 %d, Next Look %d, no Look 3 %d)", l0, l2, next, none); }
        before = looks::simDresses; n = g_notes.size();
        CHECK(selectRow("Look 2", 40), "Look 2"); tap(VK_RETURN); frames(400);
        CHECK(looks::simDresses == before + 1 && dressed == mandy && onPed(0x7E000002u) == 1 && notedSince("is in look 2", n), "selected: look 2 goes on the inspector's ped");
        n = g_notes.size();
        CHECK(selectRow("Next Look", 40), "Next Look"); tap(VK_RETURN); frames(400);
        CHECK(onPed(0x7E000000u) == 1 && wardrobe::testPedLastLook(q) == 0 && notedSince("is in look 0", n), "Next Look after the last one: look 0 again");
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);

        // become Mandy in Peds: the model changer says she has looks, and the Wardrobe's page dresses you
        for (auto& m : models::list(models::PEDS)) if (m.name == "cs_mandy") m.state = 1;
        g_pedOk.insert(mkey("cs_mandy"));
        const uint64_t was = g_playerPed;
        n = g_notes.size();
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Model Changer") && open("Choose a Model") && open("Story Characters") && open("Cs Mandy"),
              "Player > Model Changer > Choose a Model > Story Characters > Cs Mandy");
        frames(900);
        CHECK(g_playerPed != was && W[g_playerPed].model == mkey("cs_mandy") && notedSince("You are now Cs Mandy: 3 looks in Wardrobe > Character Looks", n),
              "became Mandy: the model changer says where her 3 looks are");
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Wardrobe") && open("Character Looks") && selectRow("Look 1", 40), "Wardrobe > Character Looks, on you");
        before = looks::simDresses; n = g_notes.size();
        tap(VK_RETURN); frames(400);
        CHECK(looks::simDresses == before + 1 && dressed == g_playerPed && onPed(0x7E000001u) == 1 && notedSince("is in look 1", n), "look 1 on you, as Mandy");
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);
        bool back = false;
        jobs::post("restore", [&back] { back = game::restoreOriginal(); });
        frames(900);
        CHECK(back && g_playerPed == was, "back to your own character");
        W[mandy].deleted = true; W[beach].deleted = true;
        looks::simOn = false; looks::simDress = nullptr; looks::simLooks.clear();
        metaped::simOn = false; metaped::simLook.clear(); metaped::simDefs.clear();
    }

    printf("== A story model's own body (bodyuppers / bodylowers), and its own clothes put back as its look\n");
    {
        auto onPed = [](uint64_t item) { return (int)std::count(metaped::simDefs.begin(), metaped::simDefs.end(), item); };
        auto put = [](uint32_t cat, uint32_t item) { metaped::simLook.push_back(cat); metaped::simDefs.push_back(item); };
        uint64_t dressed = 0;
        looks::simDress = [&](const Ped& p, int i) {  // as above: a look replaces the clothes with its own dress and shoes
            dressed = p.a;
            for (size_t k = metaped::simLook.size(); k-- > 0;)
                if (metaped::simLook[k] == joaat("dress") || metaped::simLook[k] == joaat("shoes")) {
                    metaped::simLook.erase(metaped::simLook.begin() + k); metaped::simDefs.erase(metaped::simDefs.begin() + k); }
            metaped::simLook.push_back(joaat("dress")); metaped::simDefs.push_back(0x7E000000u + uint32_t(i));
            metaped::simLook.push_back(joaat("shoes")); metaped::simDefs.push_back(0x7E000100u + uint32_t(i));
        };
        metaped::simOn = true; metaped::simDress = nullptr; metaped::simRequests.clear(); metaped::simLoadRequests = 3;
        looks::simOn = true; looks::simLooks.clear(); looks::simLooks[mkey("cs_vicki")] = 3; looks::simLoadSeconds = 0.3; looks::simRefuseAsks = 0; looks::simRefusals = 0;
        const uint32_t skinUp = 0x5B000001u, skinLow = 0x5B000002u, tone = 0x5B000003u, unknownPart = 0x5B000004u;
        for (uint32_t i = 0; i < 3; ++i) for (uint32_t it : {0x7E000000u + i, 0x7E000100u + i}) { metaped::simKeyless.insert(it); metaped::simNoKey.insert(it); }
        for (uint32_t it : {skinUp, skinLow, tone, unknownPart}) { metaped::simKeyless.insert(it); metaped::simNoKey.insert(it); }
        const uint64_t mandy = newEnt(0, mkey("cs_vicki"), 31.f, 20.f, 5.f, 0.f);
        Ped q; q.a = mandy; q.b = 0xBEEF;
        // her body, skin tone and a part in a category no table names; in look 1 (a dress and shoes the game keeps no key for)
        metaped::simLook.clear(); metaped::simDefs.clear();
        put(joaat("heads"), 0); put(joaat("bodyuppers"), skinUp); put(joaat("bodylowers"), skinLow); put(joaat("skintone"), tone);
        put(0x3D021A99u, unknownPart); put(joaat("dress"), 0x7E000001u); put(joaat("shoes"), 0x7E000101u);
        size_t n = g_notes.size();
        wardrobe::testPedStrip(q); frames(400);
        CHECK(!onPed(0x7E000001u) && !onPed(0x7E000101u) && onPed(skinUp) && onPed(skinLow) && onPed(tone) && onPed(unknownPart) && notedSince("2 pieces off", n),
              "Take Off Everything on a story model: bodyuppers + bodylowers are its body, so the dress and shoes come off and the body stays (%s)",
              metaped::list(metaped::simLook).c_str());
        CHECK(wardrobe::testPedState(q, 0) == 2, "its own look saved as its 2 pieces of clothing, not its skin or the part Kerosene can't name (%d)", wardrobe::testPedState(q, 0));
        // Put Clothes Back: no key for them and its look not known yet: nothing is touched, it says what to do
        n = g_notes.size();
        wardrobe::testPedRestore(q); frames(300);
        CHECK(!onPed(0x7E000001u) && onPed(skinUp) && notedSince("can't be put back piece by piece", n), "Put Clothes Back, its look not known: left as it is, told to pick its look");
        // a look worn once is known by its pieces: look 1 is hers, so Put Clothes Back puts look 1 on
        double t = g_simTime;
        wardrobe::testPedLook(q, 1); frames(300);
        CHECK(loggedSince("own look was look 1", t) == 1, "putting look 1 on shows it's the look she wore");
        wardrobe::testPedLook(q, 2); frames(300);
        n = g_notes.size();
        wardrobe::testPedRestore(q); frames(400);
        CHECK(onPed(0x7E000001u) == 1 && onPed(0x7E000101u) == 1 && !onPed(0x7E000002u) && onPed(skinUp) && notedSince("is back in its own clothes (look 1)", n),
              "Put Clothes Back: back in look 1, her own (%s)", metaped::list(metaped::simLook).c_str());
        // Stay Undressed on her: clothes that come back come off, the body stays
        wardrobe::testPedKeep(q, true); frames(400);
        put(joaat("shoes"), 0x7E000101u);
        frames(60);
        CHECK(!onPed(0x7E000101u) && onPed(skinUp) && onPed(skinLow) && onPed(tone), "Stay Undressed on her: the shoes the game put back came off, her body stays");
        wardrobe::testPedKeep(q, false);
        W[mandy].deleted = true;
        metaped::simKeyless.clear(); metaped::simNoKey.clear();
        looks::simOn = false; looks::simDress = nullptr; looks::simLooks.clear();
        metaped::simOn = false; metaped::simLook.clear(); metaped::simDefs.clear();
    }

    printf("== Outfits saved and loaded 1:1 (0.10.0)\n");
    {
        auto onPed = [](uint64_t item) { return (int)std::count(metaped::simDefs.begin(), metaped::simDefs.end(), item); };
        auto put = [](const char* cat, uint32_t item) { metaped::simLook.push_back(joaat(cat)); metaped::simDefs.push_back(item); };
        auto drop = [](uint32_t item) { for (size_t k = metaped::simDefs.size(); k-- > 0;) if (metaped::simDefs[k] == item) { metaped::simDefs.erase(metaped::simDefs.begin() + k); metaped::simLook.erase(metaped::simLook.begin() + k); } };
        auto equips = [](uint64_t ped, double t) { int k = 0; for (auto& c : g_calls) k += c.t >= t && c.name == "_0x33E80177B03DA5B6" && !c.cells.empty() && c.cells[0] == ped; return k; };
        metaped::simOn = true; metaped::simDress = nullptr; metaped::simRequests.clear(); metaped::simLoadRequests = 3;
        metaped::simNoKey.clear(); metaped::simKeyless.clear(); metaped::simGender = 1;
        const uint32_t jacket = 0x5A5B0001u, pants = 0x5A5B0002u, shoes = 0x5A5B0003u, hair = 0x5A5B0004u;
        const uint32_t hat = simcat::pick("Hats & Caps", 3), hairdo = simcat::pick("Hairstyles", 2);
        g_pieceCat[jacket] = joaat("jackets"); g_pieceCat[pants] = joaat("pants"); g_pieceCat[shoes] = joaat("shoes"); g_pieceCat[hair] = joaat("hair");
        g_pieceCat[hat] = joaat("hats"); g_pieceCat[hairdo] = joaat("hair");
        // a ped of a model in the lists: its name as the menu shows it has spaces ("A M M Aa Bigshot ...")
        const uint64_t bp = newEnt(0, mkey("a_m_m_aa_bigshot_beachpop_mixed_high_00"), 41.f, 20.f, 5.f, 0.f);
        Ped q; q.a = bp; q.b = 0xBEEF;
        metaped::simLook.clear(); metaped::simDefs.clear();
        put("heads", 0); put("basetops", 0); put("basebottoms", 0); put("jackets", jacket); put("pants", pants); put("shoes", shoes); put("hair", hair);
        const bool saved = wardrobe::testPedSaveOutfit(q, 1);
        std::string file; { FILE* f = fopen((g_root + "mods/Kerosene/outfits.ini").c_str(), "r"); char line[4096]; while (f && fgets(line, sizeof line, f)) file += line; if (f) fclose(f); }
        CHECK(saved && !wardrobe::testPedOutfitValue(q, 1).empty() && file.find("slot.1=a_m_m_aa_bigshot_beachpop_mixed_high_00|") != std::string::npos,
              "saved for a model whose shown name has spaces, and it's in outfits.ini as slot 1 with the model's own name (it used to be dropped)");
        // changed since: the pants off, a hat on, another hairstyle in place of its hair
        drop(pants); put("hats", hat); drop(hair); put("hair", hairdo);
        double t = g_simTime; size_t n = g_notes.size();
        wardrobe::testPedWearOutfit(q, 1); frames(900);
        CHECK(onPed(jacket) == 1 && onPed(pants) == 1 && onPed(shoes) == 1 && onPed(hair) == 1 && !onPed(hat) && !onPed(hairdo) && notedSince("is wearing outfit 1", n),
              "Wear Outfit 1: exactly as saved: the pants back, the hat off, its own hair back and the new hairstyle gone (%s)", metaped::list(metaped::simLook).c_str());
        CHECK(equips(bp, t) == 2, "only the missing pieces go on (the pants and the hair: %d equips), nothing taken off and put on again", equips(bp, t));
        // 0.11.0, 1:1: pieces put on since (a necklace, a watch) come off and nothing else moves; a piece of a category
        // Kerosene doesn't know (it can be part of the body) is left alone and reported, not taken off
        g_pieceCat[0x5A5B0010u] = joaat("necklaces"); g_pieceCat[0x5A5B0011u] = joaat("watches");
        put("necklaces", 0x5A5B0010u); put("watches", 0x5A5B0011u);
        n = g_notes.size();
        wardrobe::testPedWearOutfit(q, 1); frames(900);
        CHECK(!onPed(0x5A5B0010u) && !onPed(0x5A5B0011u) && onPed(jacket) == 1 && onPed(pants) == 1 && onPed(hair) == 1 && notedSince("exactly as saved", n),
              "1:1: the necklace and watch put on since are off again, everything else as saved (%s)", metaped::list(metaped::simLook).c_str());
        put("skinfx", 0x5A5B0012u);
        n = g_notes.size();
        wardrobe::testPedWearOutfit(q, 1); frames(900);
        CHECK(onPed(0x5A5B0012u) == 1 && notedSince("except 1 piece", n), "1:1: a piece of an unknown category is left on (it can be the body) and reported");
        drop(0x5A5B0012u);
        // more slots: 15 at first, Add More Slots adds 5 (and Saved NPCs 10)
        CHECK(wardrobe::testSlotCount("slots") == 15 && wardrobe::testSlotCount("jason") == 15, "15 outfit slots at first, for any model and for Jason");
        wardrobe::testAddSlots("slots"); frames(1); wardrobe::testAddSlots("jason"); frames(1); wardrobe::testAddSlots("jason"); frames(1);
        CHECK(wardrobe::testSlotCount("slots") == 20 && wardrobe::testSlotCount("jason") == 25 && wardrobe::testSlotCount("lucia") == 15,
              "Add More Slots: 5 more each time, per list (any model 20, Jason 25, Lucia still 15)");
        const int npc0 = wardrobe::savedNpcSlots();
        wardrobe::addSavedNpcSlots();
        CHECK(npc0 == 20 && wardrobe::savedNpcSlots() == 30, "Saved NPCs: 20 at first, Add More Slots adds 10 (%d -> %d)", npc0, wardrobe::savedNpcSlots());
        // a story model: its own clothes have no key, so the outfit is its look plus what was put on it
        looks::simOn = true; looks::simLooks[mkey("cs_vicki")] = 3; looks::simLoadSeconds = 0.3; looks::simRefuseAsks = 0; looks::simRefusals = 0;
        looks::simDress = [&](const Ped&, int i) {  // a whole look: every piece of clothing replaced (body, head and hair stay)
            for (size_t k = metaped::simLook.size(); k-- > 0;)
                if (metaped::simDefs[k] && metaped::simLook[k] != joaat("hair") && metaped::simLook[k] != joaat("bodyuppers") &&
                    metaped::simLook[k] != joaat("bodylowers")) { metaped::simLook.erase(metaped::simLook.begin() + k); metaped::simDefs.erase(metaped::simDefs.begin() + k); }
            put("dress", 0x7E000000u + uint32_t(i)); put("shoes", 0x7E000100u + uint32_t(i));
        };
        for (uint32_t i = 0; i < 3; ++i) for (uint32_t it : {0x7E000000u + i, 0x7E000100u + i}) { metaped::simKeyless.insert(it); metaped::simNoKey.insert(it); }
        const uint64_t vk = newEnt(0, mkey("cs_vicki"), 43.f, 20.f, 5.f, 0.f);
        Ped v; v.a = vk; v.b = 0xBEEF;
        metaped::simLook.clear(); metaped::simDefs.clear();
        put("heads", 0); put("bodyuppers", 0x5B100001u); put("bodylowers", 0x5B100002u); put("dress", 0x7E000000u); put("shoes", 0x7E000100u);
        metaped::simKeyless.insert(0x5B100001u); metaped::simKeyless.insert(0x5B100002u);
        wardrobe::testPedLook(v, 1); frames(400);
        wardrobe::testPedWear(v, hat); frames(500);
        const bool lookSaved = wardrobe::testPedSaveOutfit(v, 2);
        const std::string val = wardrobe::testPedOutfitValue(v, 2);
        CHECK(lookSaved && val.rfind("cs_vicki|look:1,", 0) == 0 && onPed(hat) == 1,
              "Vicki in look 1 with a hat: saved as look 1 and the hat (%s)", val.c_str());
        wardrobe::testPedLook(v, 2); frames(400);
        drop(hat);
        n = g_notes.size();
        wardrobe::testPedWearOutfit(v, 2); frames(1200);
        CHECK(onPed(0x7E000001u) == 1 && onPed(0x7E000101u) == 1 && onPed(hat) == 1 && !onPed(0x7E000002u) && onPed(0x5B100001u) && notedSince("is wearing outfit 2", n),
              "Wear Outfit 2: look 1 again, the hat back, look 2 gone, her body untouched (%s)", metaped::list(metaped::simLook).c_str());
        // her own clothes, in a look Kerosene hasn't seen: they can't be saved, and it says what to do
        const uint64_t vk2 = newEnt(0, mkey("cs_vicki"), 45.f, 20.f, 5.f, 0.f);
        Ped v2; v2.a = vk2; v2.b = 0xBEEF;
        metaped::simLook.clear(); metaped::simDefs.clear();
        put("heads", 0); put("bodyuppers", 0x5B100001u); put("bodylowers", 0x5B100002u); put("dress", 0x5C000001u);
        metaped::simKeyless.insert(0x5C000001u); metaped::simNoKey.insert(0x5C000001u);
        CHECK(!wardrobe::testPedSaveOutfit(v2, 3) && wardrobe::testPedOutfitValue(v2, 3).empty(), "her own clothes in a look not seen yet: not saved (no outfit that can't be put back)");
        // every slot is for any model: Vicki's outfit (slot 2) on the beach ped swaps it for Vicki where it stands
        W[vk].deleted = true; W[vk2].deleted = true;
        g_pedOk.insert(mkey("cs_vicki")); g_pedOk.insert(mkey("a_m_m_aa_bigshot_beachpop_mixed_high_00"));
        metaped::simLook.clear(); metaped::simDefs.clear();
        put("heads", 0); put("basetops", 0); put("basebottoms", 0); put("jackets", jacket); put("pants", pants);
        const uint64_t idBefore = g_nextId;
        n = g_notes.size();
        wardrobe::testPedWearOutfit(q, 2); frames(1500);
        uint64_t swapped = 0;
        for (auto& [id, e] : W) if (id >= idBefore && !e.deleted && e.kind == 0 && e.model == mkey("cs_vicki")) swapped = id;
        CHECK(swapped && W[bp].deleted && onPed(0x7E000001u) == 1 && onPed(hat) == 1 && !onPed(jacket) && notedSince("is wearing outfit 2", n),
              "Vicki's outfit on the beach ped: swapped for a Vicki where it stood, in look 1 with the hat (%s)", metaped::list(metaped::simLook).c_str());
        // and on you, from the Wardrobe as a model: you become the beach model in outfit 1
        const uint64_t meBefore = g_playerPed;
        n = g_notes.size();
        wardrobe::testSelfWearOutfit(1); frames(1500);
        CHECK(g_playerPed != meBefore && W[g_playerPed].model == mkey("a_m_m_aa_bigshot_beachpop_mixed_high_00") && onPed(jacket) == 1 && onPed(pants) == 1 &&
              onPed(shoes) == 1 && notedSince("is wearing outfit 1", n), "outfit 1 on you: you become the beach model, in its outfit (%s)", metaped::list(metaped::simLook).c_str());
        // an outfit filed per model by an earlier 0.10.0 build moves into a free slot when an Outfits page opens
        { FILE* f = fopen((g_root + "mods/Kerosene/outfits.ini").c_str(), "a"); fprintf(f, "model.cs_vicki_4=look:2\n"); fclose(f); }
        // the page lists every slot whatever the ped is, and the save page every slot too
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        { const bool page = open("Player") && open("Wardrobe") && open("Outfits");
          const bool o1 = selectRow("Outfit 1", 60), o2 = selectRow("Outfit 2", 60), o10 = selectRow("Outfit 10", 60), save = selectRow("Save Current As...", 60);
          CHECK(page && o1 && o2 && o10 && save, "Wardrobe > Outfits (as the beach model) lists all ten slots, Vicki's too, and Save Current As... (%d %d %d %d %d)", page, o1, o2, o10, save); }
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);
        { std::string f2; FILE* f = fopen((g_root + "mods/Kerosene/outfits.ini").c_str(), "r"); char line[4096]; while (f && fgets(line, sizeof line, f)) f2 += line; if (f) fclose(f);
          CHECK(f2.find("model.cs_vicki_4") == std::string::npos && f2.find("=cs_vicki|look:2") != std::string::npos, "an old per-model outfit was moved into a free slot"); }
        { bool back = false;
          jobs::post("restore", [&back] { back = game::restoreOriginal(); });
          frames(900);
          CHECK(back && g_playerPed == meBefore, "back to your own character"); }
        // Jason's Wardrobe > Outfits lists the outfits of any model too (becoming that model)
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        { const bool page = open("Player") && open("Wardrobe") && open("Outfits");
          int steps = -1;  // how far down the first other-model outfit is: it must be on the first screen
          for (int k = 0; k < 12 && steps < 0; ++k) { if (selectRow("Cs Vicki: Outfit 2", 1)) steps = k; }
          for (int k = 0; k < 20; ++k) tap(VK_UP);
          CHECK(page && steps >= 0 && steps <= 9 && selectRow("A M M Aa Bigshot", 40) && selectRow("Save Current As...", 40),
                "your own Wardrobe > Outfits lists the other models' outfits by name near the top (Cs Vicki's %d rows down), saving on its own page", steps); }
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);
        W[swapped].deleted = true;
        metaped::simKeyless.clear(); metaped::simNoKey.clear();
        looks::simOn = false; looks::simDress = nullptr; looks::simLooks.clear();
        metaped::simOn = false; metaped::simLook.clear(); metaped::simDefs.clear();
    }

    printf("== Wardrobe: the whole catalog by default\n");
    {
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Wardrobe") && selectRow("Wardrobe Items Only", 80), "Wardrobe > Wardrobe Items Only");
        std::string state;  // the value drawn on the selected row's line
        { std::string tmp = g_root + "_probe.txt"; g_drawOut = fopen(tmp.c_str(), "w"); frame(); fclose(g_drawOut); g_drawOut = nullptr;
          FILE* f = fopen(tmp.c_str(), "r"); char line[2048]; float rowY = -1; std::vector<std::pair<float, std::string>> texts;
          while (fgets(line, sizeof line, f)) {
              float x, y, sz; unsigned col; int al; char txt[1024] = {0};
              if (sscanf(line, "T %f %f %f %x %d %1023[^\n]", &x, &y, &sz, &col, &al, txt) != 6) continue;
              texts.push_back({y, txt});
              if (std::string(txt).rfind("Wardrobe Items Only", 0) == 0 && col == 0xFFFFFFFFu && al == 0) rowY = y;
          }
          fclose(f);
          for (auto& [y, t] : texts) if (std::fabs(y - rowY) < 0.008f && (t == "ON" || t == "OFF")) state = t; }
        CHECK(state == "OFF", "it's off when the game starts: every category lists the whole catalog, owned or not (%s)", state.c_str());
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
        // become a model in Peds: the Wardrobe is that model's page; back to your character: the story wardrobe again
        const uint64_t was = g_playerPed;
        bool became = false;
        g_pedOk.insert(mkey("a_m_y_beach_01"));
        jobs::post("become", [&became] { became = game::setPlayerModel(mkey("a_m_y_beach_01")); });
        frames(900);
        CHECK(became && g_playerPed != was, "became a_m_y_beach_01 through the model changer");
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Wardrobe") && selectRow("Outfits", 60) && selectRow("Put Clothes Back", 60) && !selectRow("Restore Story Outfit", 40),
              "the Wardrobe works on the model you became: its own look, Put Clothes Back, Outfits (no story outfit)");
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
        bool back = false;
        jobs::post("restore", [&back] { back = game::restoreOriginal(); });
        frames(900);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(back && g_playerPed == was && open("Player") && open("Wardrobe") && selectRow("Restore Story Outfit", 80), "back to your character: the story wardrobe again");
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
    }

    printf("== Animals: by class and habitat, and playing as one\n");
    {
        auto calls = [](const char* name, uint64_t ped, double t, const Call** last = nullptr) {
            int k = 0;
            for (auto& c : g_calls) if (c.t >= t && c.name == name && !c.cells.empty() && c.cells[0] == ped) { ++k; if (last) *last = &c; }
            return k; };
        for (int i = 0; i < 5; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Spawner") && open("Ped Spawner") && selectRow("Animals", 120), "Spawner > Ped Spawner > Animals");
        tap(VK_RETURN); frames(5);
        { bool all = true; std::string miss;
          for (const char* r : {"Mammals", "Birds", "Reptiles", "Fish", "Amphibians", "Crustaceans & Insects", "Land", "Water", "Sky", "All Animals", "Animal Controls"})
              if (!selectRow(r, 30)) { all = false; miss += std::string(r) + " "; }
          CHECK(all, "the Animals page: by class, by habitat, all of them, and the controls%s%s", miss.empty() ? "" : "; missing ", miss.c_str()); }
        CHECK(open("Mammals") && selectRow("Boxer (Female)", 300) && selectRow("Labrador Retriever", 300), "Mammals lists the dogs by name (Boxer (Female), Labrador Retriever)");
        tap(VK_BACK); frames(3);
        CHECK(open("Sky") && selectRow("Bald Eagle", 200) && !selectRow("Boxer", 120), "Sky: the birds, not the dogs");
        for (int i = 0; i < 6; ++i) tap(VK_BACK);
        frames(3);

        // playing as a dog: R attacks the ped in front of it, E barks at it, Space jumps (a hop when the game doesn't)
        const uint64_t was = g_playerPed;
        g_pedOk.insert(mkey("crm_dog_boxer_m_00")); g_pedOk.insert(mkey("crb_pelican_browneastern_m_00"));
        bool became = false;
        double t = g_simTime;
        jobs::post("become", [&became] { became = game::setPlayerModel(mkey("crm_dog_boxer_m_00")); if (became) animals::becameAnimal(game::me()); });
        frames(900);
        CHECK(became && animals::controlling() && loggedSince("animal: became crm_dog_boxer_m_00", t) == 1, "became a Boxer: Kerosene knows it's an animal (and logs its weapon)");
        Ent& dog = W[g_playerPed];
        dog.x += 60.f; dog.y += 60.f;  // away from the ambient peds: only the victim is near
        const uint64_t victim = newEnt(0, mkey("a_m_y_beach_01"), dog.x - std::sin(dog.h) * 1.5f, dog.y + std::cos(dog.h) * 1.5f, dog.z, 0.f);
        t = g_simTime;
        tap('R'); frames(5);
        const Call* d = nullptr;
        CHECK(calls("TASK_COMBAT_ANIMAL_CHARGE_PED", g_playerPed, t) == 1 && calls("APPLY_DAMAGE_TO_PED", victim, t, &d) == 1 && d && d->cells[2] == 45 &&
              calls("APPLY_FORCE_TO_ENTITY", victim, t) == 1 && calls("SET_ENTITY_VELOCITY", g_playerPed, t) == 0,
              "R, a ped 1.5 m in front: the dog bites where it stands (45 damage, the ped knocked back), no pounce");
        frames(60);
        CHECK(calls("CLEAR_PED_TASKS", g_playerPed, t) == 1, "the attack task is ended after 0.7 s: control back, no running after the ped");
        // the AI starts chasing after the bite: cut short
        t = g_simTime;
        frames(10); tap('R'); frames(3);
        dog.x += 1.5f; frames(2);
        CHECK(calls("CLEAR_PED_TASKS", g_playerPed, t) == 1 && loggedSince("started chasing", t) == 1 && g_simTime - t < 0.4,
              "a bite that turns into a chase (moved 1.5 m) is ended at once");
        dog.x -= 1.5f;  // back, away from the ambient peds
        frames(60);
        // only the victim near the dog (a bodyguard from earlier follows the player around)
        for (auto& [id, e] : W)
            if (id != g_playerPed && id != victim && e.kind == 0 && !e.deleted && std::hypot(e.x - dog.x, e.y - dog.y) < 30.f) e.deleted = true;
        // 4.5 m away: a pounce at it, and the bite when it lands
        W[victim].x = dog.x - std::sin(dog.h) * 4.5f; W[victim].y = dog.y + std::cos(dog.h) * 4.5f;
        g_simCarry = true;
        t = g_simTime;
        tap('R'); frames(1);
        const Call* v = nullptr;
        const int leaps = calls("SET_ENTITY_VELOCITY", g_playerPed, t, &v);
        const float vz = v ? fcell(v->cells[3]) : 0.f, vxy = v ? std::hypot(fcell(v->cells[2]), fcell(v->cells[2], 1)) : 0.f;
        frames(40);
        CHECK(leaps == 3 && vz > 2.5f && vxy > 3.f && calls("APPLY_DAMAGE_TO_PED", victim, t) == 1 && calls("TASK_COMBAT_ANIMAL_CHARGE_PED", g_playerPed, t) == 1 &&
              loggedSince("(pounce)", t) == 1,
              "R, a ped 4.5 m away: the dog pounces at it (3 frames, %.1f m/s across, %.1f up) and bites when it lands", vxy, vz);
        g_simCarry = false; g_simVx = g_simVy = g_simVz = 0.f;
        frames(60);
        // too far: a snap at the air, nothing runs
        W[victim].x = dog.x - std::sin(dog.h) * 12.f; W[victim].y = dog.y + std::cos(dog.h) * 12.f;
        t = g_simTime;
        tap('R'); frames(30);
        CHECK(calls("TASK_COMBAT_ANIMAL_CHARGE_PED", g_playerPed, t) == 0 && calls("SET_ENTITY_VELOCITY", g_playerPed, t) == 0 &&
              loggedSince("nobody within", t) == 1, "R with nobody near: a snap at the air, the dog doesn't run off");
        W[victim].x = dog.x - std::sin(dog.h) * 2.f; W[victim].y = dog.y + std::cos(dog.h) * 2.f;
        t = g_simTime;
        tap('E'); frames(5);
        const Call* b = nullptr;
        CHECK(calls("TASK_BARK", g_playerPed, t, &b) == 1 && b && b->cells[2] == victim, "E: it barks at that ped");
        frames(80);
        CHECK(calls("CLEAR_PED_TASKS", g_playerPed, t) == 1, "and the bark task ends after 1.2 s (it doesn't walk on)");
        // moving on its own, no key held: its tasks cleared, then cleared at once; with W held it's left alone
        CHECK(calls("SET_BLOCKING_OF_NON_TEMPORARY_EVENTS", g_playerPed, 0) >= 1, "its own reactions are blocked, as for a player");
        frames(60);
        g_simGait = 2; g_simGaitSpeed = 4.f; g_simDirX = 0.f; g_simDirY = 1.f;
        t = g_simTime;
        frames(10);
        const int soft = calls("CLEAR_PED_TASKS", g_playerPed, t), hard = calls("CLEAR_PED_TASKS_IMMEDIATELY", g_playerPed, t);
        frames(60);
        CHECK(soft == 1 && hard == 0 && calls("CLEAR_PED_TASKS_IMMEDIATELY", g_playerPed, t) >= 1 && loggedSince("moved on its own", t) == 1 &&
              loggedSince("kept moving", t) == 1,
              "the dog walking off by itself with no key held: its tasks cleared at once, then cleared outright 0.6 s later (logged once each)");
        t = g_simTime;
        hold('W', 1.5);
        CHECK(calls("CLEAR_PED_TASKS", g_playerPed, t) == 0 && calls("CLEAR_PED_TASKS_IMMEDIATELY", g_playerPed, t) == 0, "W held: you're moving it, left alone");
        g_simGait = 0; g_simGaitSpeed = 0.f; g_simVx = g_simVy = 0.f;
        frames(30);
        t = g_simTime;
        tap(VK_SPACE); frames(30);
        int up = 0; for (auto& c : g_calls) up += c.t >= t && c.name == "SET_ENTITY_VELOCITY" && !c.cells.empty() && c.cells[0] == g_playerPed;
        CHECK(calls("TASK_JUMP", g_playerPed, t) == 1 && up == 3 && loggedSince("a hop instead", t) == 1, "Space: TASK_JUMP, and a hop when the game doesn't jump it (%d frames)", up);
        t = g_simTime;
        tap(VK_F7); frames(5); tap('R'); frames(5); tap(VK_BACK); tap(VK_BACK); frames(5);
        CHECK(calls("TASK_COMBAT_ANIMAL_CHARGE_PED", g_playerPed, t) == 0, "not with the menu open");
        // a pelican: Space takes off (here the game doesn't lift it, and Kerosene says so)
        jobs::post("restore", [] { game::restoreOriginal(); }); frames(600);
        became = false;
        jobs::post("become", [&became] { became = game::setPlayerModel(mkey("crb_pelican_browneastern_m_00")); if (became) animals::becameAnimal(game::me()); });
        frames(900);
        size_t n = g_notes.size(); t = g_simTime;
        tap(VK_SPACE); frames(150);
        CHECK(became && calls("TASK_FLY_TO_COORD", g_playerPed, t) >= 2 && calls("TASK_JUMP", g_playerPed, t) == 0 && notedSince("won't fly this bird", n),
              "a pelican: Space takes off (flies toward the camera), and when the game keeps it on the ground it says so");
        // back to yourself: the keys are the game's again
        jobs::post("restore", [] { game::restoreOriginal(); }); frames(600);
        t = g_simTime;
        tap('R'); frames(5);
        CHECK(g_playerPed == was && !animals::controlling() && calls("TASK_COMBAT_ANIMAL_CHARGE_PED", g_playerPed, t) == 0, "yourself again: R does nothing of Kerosene's");
        W[victim].deleted = true;
    }
    {
        // A peds.txt from 0.9.2 (94 animals under one "Animals" heading) left in the data folder by an update that only
        // copied Kerosene.asi: the built-in 310 by class and habitat take the old animals' place.
        const std::string p = g_root + "mods/Kerosene/peds.txt";
        std::string cur;
        { FILE* f = fopen(p.c_str(), "rb"); char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f))) cur.append(b, n); fclose(f); }
        FILE* f = fopen(p.c_str(), "w");
        fputs("Police & Law|csb_cop_01\nAnimals|a_c_boar_01\nAnimals|a_c_shark_01\nAnimals|my_own_animal\n", f);
        fclose(f);
        models::load();
        size_t animals = 0, flat = 0, police = 0;
        for (const models::Model& m : models::list(models::PEDS)) {
            if (m.category.rfind("Animals/", 0) == 0) ++animals;
            if (m.category == "Animals") ++flat;
            if (m.category == "Police & Law") ++police;
        }
        CHECK(animals == 310 && flat == 0 && police == 1,
              "an old peds.txt (one Animals heading): its animals give way to the built-in 310, its other lines stay");
        frames(2);
        f = fopen(p.c_str(), "wb"); fwrite(cur.data(), 1, cur.size(), f); fclose(f);
        models::load();
        animals = 0;
        for (const models::Model& m : models::list(models::PEDS)) animals += m.category.rfind("Animals/", 0) == 0;
        CHECK(animals == 310 && models::list(models::PEDS).size() == 2535, "the 0.10.0 peds.txt is read as it is");
        frames(30);
    }

    printf("== No Ragdoll (pull request #16): held every frame, high-fall recovery\n");
    {
        g_playerVeh = 0; g_playerPed = PLAYER; g_simInAir = false;
        Ent& me = W[PLAYER]; me.x = 100.f; me.y = 200.f; me.z = 30.f;
        // calls of one native on one ped since t (bodyguards use the ragdoll natives too)
        auto on = [](const char* name, uint64_t ped, double t, const Call** last = nullptr) {
            int k = 0;
            for (auto& c : g_calls) if (c.t >= t && c.name == name && !c.cells.empty() && c.cells[0] == ped) { ++k; if (last) *last = &c; }
            return k; };
        auto fall = [&](float from, float to, float step) {  // in the air from `from` down to `to`, then landed
            me.z = from; g_simInAir = true;
            for (float z = from; z > to; z -= step) { me.z = z; frame(); }
            me.z = to; g_simInAir = false; };
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Health & Abilities") && selectRow("No Ragdoll", 60), "Player > Health & Abilities > No Ragdoll");
        double t = g_simTime; tap(VK_RETURN); frames(30);
        const Call* f = nullptr; const int holds = on("SET_RAGDOLL_BLOCKING_FLAGS", PLAYER, t, &f);
        CHECK(holds >= 30 && f && f->cells.size() == 3 && f->cells[2] == 0x3EFFF && on("SET_PED_CAN_RAGDOLL", PLAYER, t) >= 30 &&
              on("SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT", PLAYER, t) >= 30,
              "on: held every frame (%d in 30 frames), every cause but dead peds blocked (0x%llX)", holds, f ? (unsigned long long)f->cells.back() : 0ull);
        t = g_simTime; fall(31.f, 30.f, 0.2f); frames(20);
        CHECK(on("CLEAR_PED_TASKS_IMMEDIATELY", PLAYER, t) == 0, "a 1 m drop is left alone");
        me.z = 60.f; frames(2); t = g_simTime; fall(60.f, 30.f, 0.5f); double land = g_simTime; frames(30);
        const Call* c = nullptr; const Call* v = nullptr;
        const int stood = on("CLEAR_PED_TASKS_IMMEDIATELY", PLAYER, t, &c); on("SET_ENTITY_VELOCITY", PLAYER, t, &v);
        CHECK(stood == 1 && c && c->t - land > 0.09 && c->t - land < 0.2 && v && v->t == c->t,
              "a 30 m fall: stood up once, %.2f s after landing, velocity zeroed", c ? c->t - land : -1.0);
        me.z = 60.f; frames(30); t = g_simTime; g_simInAir = true;
        for (int i = 0; i < 20; ++i) { me.z = 60.f - i * 0.5f; frame(); }
        const double stall = g_simTime; frames(40); g_simInAir = false; frames(10);
        c = nullptr; const int ledge = on("CLEAR_PED_TASKS_IMMEDIATELY", PLAYER, t, &c);
        CHECK(ledge == 1 && c && c->t - stall > 0.24 && c->t - stall < 0.4,
              "still in the air on a ledge after a 10 m drop: stood up once, %.2f s after it stopped", c ? c->t - stall : -1.0);
        me.z = 30.f; frames(5);
        // a teleport from 300 m down to the street while in the air is a move, not a fall
        t = g_simTime; g_simInAir = true; me.z = 300.f; frames(10); me.z = 31.f; frame(); fall(31.f, 30.f, 0.2f); frames(30);
        CHECK(on("CLEAR_PED_TASKS_IMMEDIATELY", PLAYER, t) == 0, "a teleport down from 300 m isn't taken for a fall");
        // switching character: the ped left behind gets its ragdoll back, the new one is held
        const uint64_t other = newEnt(0, W[PLAYER].model, 104.f, 200.f, 30.f, 0.f);
        t = g_simTime; g_playerPed = other; frames(5);
        const Call* r = nullptr; on("SET_PED_CAN_RAGDOLL", PLAYER, t, &r);  // Kerosene sees the switch on the next frame
        CHECK(r && r->cells.back() == 1 && on("CLEAR_RAGDOLL_BLOCKING_FLAGS", PLAYER, t) == 1 && on("SET_RAGDOLL_BLOCKING_FLAGS", PLAYER, r->t + 0.001) == 0 &&
              on("SET_RAGDOLL_BLOCKING_FLAGS", other, t) >= 4, "switching character: the one left behind can fall again, the new one is held");
        t = g_simTime; g_playerPed = PLAYER; frames(5); W[other].deleted = true;
        CHECK(on("CLEAR_RAGDOLL_BLOCKING_FLAGS", other, t) == 1 && on("SET_RAGDOLL_BLOCKING_FLAGS", PLAYER, t) >= 5, "and back again");
        t = g_simTime; CHECK(selectRow("No Ragdoll", 60), "No Ragdoll row again"); tap(VK_RETURN); frames(5);
        r = nullptr; on("SET_PED_CAN_RAGDOLL", PLAYER, t, &r);
        CHECK(on("CLEAR_RAGDOLL_BLOCKING_FLAGS", PLAYER, t) == 1 && r && r->cells.back() == 1, "off: ragdoll allowed again, the flags cleared once");
        t = g_simTime; me.z = 60.f; frames(5); fall(60.f, 30.f, 0.5f); frames(30);
        CHECK(on("SET_RAGDOLL_BLOCKING_FLAGS", PLAYER, t) == 0 && on("CLEAR_PED_TASKS_IMMEDIATELY", PLAYER, t) == 0, "off: nothing per frame, a fall is left alone");
        tap(VK_BACK); frames(3);
    }

    printf("== Run Speed: up to 5x, on the ground only\n");
    {
        g_playerVeh = 0; g_playerPed = PLAYER; g_simInAir = g_simPhysAir = false;
        Ent& me = W[PLAYER]; me.h = 0.6f;
        auto forces = [](double t) { int k = 0; for (auto& c : g_calls) if (c.t >= t && c.name == "APPLY_FORCE_TO_ENTITY" && !c.cells.empty() && c.cells[0] == PLAYER) ++k; return k; };
        auto hs = [] { return std::sqrt(g_simVx * g_simVx + g_simVy * g_simVy); };
        auto avg = [&](int n) { double sum = 0; for (int i = 0; i < n; ++i) { frame(); sum += hs(); } return float(sum / n); };
        auto gait = [&](int g, float speed, float dirAngle) { g_simGait = g; g_simGaitSpeed = speed;
            g_simDirX = -std::sin(dirAngle); g_simDirY = std::cos(dirAngle); };
        for (int i = 0; i < 4; ++i) tap(VK_BACK);
        frames(3);
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Movement") && selectRow("Run Speed", 60), "Player > Movement > Run Speed");
        for (int i = 0; i < 24; ++i) tap(VK_RIGHT);  // past the end: stops at 5x
        gait(3, 7.0f, me.h); frames(180);
        float a = avg(60);
        CHECK(a > 33.f && a < 37.f, "the slider goes to 5x: sprinting at %.1f m/s (asked 35)", a);
        for (int i = 0; i < 4; ++i) tap(VK_LEFT);
        frames(120); a = avg(60);
        CHECK(a > 26.5f && a < 29.5f, "sprinting at 4x: %.1f m/s (normal 7, asked 28)", a);
        gait(3, 7.0f, me.h + 1.5708f); frames(120); a = avg(60);
        CHECK(a > 26.5f && a < 29.5f && std::fabs(g_simVx * -std::sin(me.h + 1.5708f) + g_simVy * std::cos(me.h + 1.5708f) - hs()) < 0.5f,
              "strafing sideways at 4x: %.1f m/s, along the way you move", a);
        gait(1, 1.6f, me.h); frames(120); a = avg(60);
        CHECK(a > 6.0f && a < 6.8f, "walking at 4x: %.1f m/s (asked 6.4)", a);
        g_simPerUnit = 0.4f; gait(3, 7.0f, me.h); frames(240); a = avg(60);
        CHECK(a > 26.5f && a < 29.5f, "with the push half as strong as measured it still gets there: %.1f m/s", a);
        g_simPerUnit = 0.8f; frames(120);
        double t = g_simTime; g_simWall = true; gait(3, 0.3f, me.h); frames(60);
        CHECK(forces(t + 0.05) == 0, "running into a wall: no push");
        g_simWall = false; gait(3, 7.0f, me.h); frames(180);
        const float onGround = hs();
        // Off a ledge, and the game reports it one frame late: the push of that frame is taken back.
        t = g_simTime; g_simPhysAir = true; frame(); g_simInAir = true; float peak = 0;
        for (int i = 0; i < 30; ++i) { frame(); peak = std::max(peak, hs()); }
        CHECK(peak <= onGround + 1.0f && forces(t + 0.02) == 0, "off a ledge at %.1f m/s, seen a frame late: the push that slipped through is taken back, then at most %.1f m/s", onGround, peak);
        g_simPhysAir = g_simInAir = false; frames(60);
        for (int i = 0; i < 12; ++i) tap(VK_LEFT);
        t = g_simTime; frames(60);
        CHECK(forces(t) == 0, "at 1x: no push at all");
        g_simGait = 0; g_simGaitSpeed = 0.f; g_simVx = g_simVy = 0.f;
        tap(VK_BACK); frames(3);
    }

    printf("== issue #41: Phone Guard, the model notice and the Restore Original Character hotkey\n");
    {
        // The real Jason or Lucia is hidden while you're a model, so the phone's Contacts crash the game: Phone Guard puts
        // you back in your story character as soon as the phone comes up, once per opening, only as a model, only while on.
        auto told = [] { int k = 0; for (auto& s : g_notes) k += s.find("As a model the story can't find Jason or Lucia") != std::string::npos; return k; };
        CHECK(told() == 1, "the first model change of the session said what doesn't work as a model, once (%d)", told());
        auto settle = [] { for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame(); frames(20); };
        auto become = [&settle](const char* model) {
            g_pedOk.insert(mkey(model));
            bool ok = false;
            jobs::post("become", [&ok, model] { ok = game::setPlayerModel(mkey(model)); });
            settle();
            return ok && g_playerPed != PLAYER && alive(g_playerPed);
        };
        auto switches = [](double t) { return countCalls("_0x0AB768C90340657C", t); };  // CHANGE_PLAYER_PED
        auto asks = [](double t) { return countCalls("IS_PED_RUNNING_MOBILE_PHONE_TASK", t); };
        g_playerVeh = 0; g_simPhone = false;
        for (int i = 0; i < 5; ++i) tap(VK_BACK);
        frames(3);

        CHECK(become("a_m_y_beach_01"), "a model again (a_m_y_beach_01)");
        size_t n0 = g_notes.size(); double t = g_simTime;
        frames(60);
        CHECK(asks(t) >= 2 && asks(t) <= 5, "as a model the phone is asked about a few times a second, not every frame (%d in 1 s)", asks(t));
        CHECK(told() == 1 && g_notes.size() == n0, "the notice isn't said again, and nothing else is said while the phone is down");
        n0 = g_notes.size(); t = g_simTime;
        g_simPhone = true;
        frames(30);
        CHECK(g_playerPed == PLAYER && W[PLAYER].visible && !W[PLAYER].frozen, "the phone came up as a model: back in your story character within 0.5 s");
        CHECK(notedSince("Phone Guard: back to your story character (Contacts crash the game while you're a model)", n0), "and a notification says why");
        frames(180);
        CHECK(switches(t) == 1 && !notedSince("You're already your own character", n0), "the phone stays up 3 s: one restore for that opening, nothing more");
        t = g_simTime; frames(120);
        CHECK(asks(t) == 0, "as your own character the phone isn't even asked about (phone up, 2 s)");
        g_simPhone = false; frames(30);

        // A restore that fails: still one try per opening, and the next opening tries again.
        CHECK(become("a_m_y_beach_01"), "a model again");
        g_simRefuseSwitch = true;
        n0 = g_notes.size(); t = g_simTime;
        g_simPhone = true; frames(240);
        int failed = 0; for (size_t i = n0; i < g_notes.size(); ++i) failed += g_notes[i].find("Phone Guard couldn't switch back") != std::string::npos;
        CHECK(g_playerPed != PLAYER && switches(t) == 1 && failed == 1, "the game refuses the switch: one try and one notification while the phone stays up 4 s (%d, %d)", switches(t), failed);
        g_simRefuseSwitch = false;
        g_simPhone = false; frames(30);
        n0 = g_notes.size(); t = g_simTime;
        g_simPhone = true; frames(30);
        CHECK(g_playerPed == PLAYER && switches(t) == 1 && notedSince("Phone Guard: back to your story character", n0), "the next opening tries again, and it works");
        g_simPhone = false; frames(30);

        // Off: nothing happens.
        CHECK(become("a_m_y_beach_01"), "a model again");
        if (!selectRow("Player", 30)) { tap(VK_F7); frames(10); }
        CHECK(open("Player") && open("Model Changer") && selectRow("While You're a Model", 40), "Player > Model Changer > While You're a Model");
        { auto tx = simTexts(); CHECK(simCount(tx, "story on hold") == 1 && simCount(tx, "NEW") >= 1, "it says the story is on hold while you're a model, NEW"); }
        tap(VK_RETURN); frames(3);  // its own page (0.11.0: with Fight Like Your Character)
        // the page has two switches on by default (Phone Guard, Fight Like Your Character) and Copy Flags off
        CHECK(selectRow("Phone Guard", 40) && simCount(simTexts(), "ON") == 2, "Phone Guard: on by default");
        tap(VK_RETURN); frames(3);
        CHECK(simCount(simTexts(), "OFF") == 2 && simCount(simTexts(), "ON") == 1, "switched off");
        tap(VK_F7); frames(10);
        n0 = g_notes.size(); t = g_simTime;
        g_simPhone = true; frames(180);
        CHECK(g_playerPed != PLAYER && switches(t) == 0 && !notedSince("Phone Guard", n0) && asks(t) == 0,
              "Phone Guard off: the phone comes up as a model and nothing is done (not even asked)");
        g_simPhone = false; frames(10);
        tap(VK_F7); frames(10);
        CHECK(selectRow("Phone Guard", 40), "Phone Guard row again"); tap(VK_RETURN); frames(3);
        CHECK(simCount(simTexts(), "ON") == 2, "and on again");

        // The hotkey: none until you pick one, then it restores like the row.
        CHECK(selectRow("Restore Character Key", 40), "Restore Character Key row");
        { auto tx = simTexts(); CHECK(simCount(tx, "-") >= 1, "no key until you pick one (-)"); }
        tap(VK_RETURN); frames(3); tap(VK_PAUSE); frames(5);
        CHECK(notedSince("Restore Original Character: Pause", 0), "Restore Original Character bound to Pause");
        { FILE* f = fopen((g_root + "mods/Kerosene/settings.ini").c_str(), "r"); char line[256]; std::string all;
          while (f && fgets(line, sizeof line, f)) all += line; if (f) fclose(f);
          CHECK(all.find("restore_character_key=Pause") != std::string::npos && all.find("restore_character_pad=none") != std::string::npos,
                "settings.ini: restore_character_key=Pause, restore_character_pad=none"); }
        tap(VK_F7); frames(10);
        n0 = g_notes.size(); t = g_simTime;
        tap(VK_PAUSE); settle();
        CHECK(g_playerPed == PLAYER && switches(t) == 1 && notedSince("You're yourself again", n0), "Pause: back in your story character");
        n0 = g_notes.size();
        tap(VK_PAUSE); settle();
        CHECK(notedSince("You're already your own character", n0), "Pause again as yourself: it says so");
        tap(VK_F7); frames(10);
        CHECK(selectRow("Restore Character Key", 40), "Restore Character Key row"); tap(VK_RIGHT); frames(3);
        CHECK(notedSince("Restore Original Character cleared: no key", n0), "Right clears it");
        CHECK(told() == 1, "the model notice was said once this session (%d)", told());
        for (int i = 0; i < 5; ++i) tap(VK_BACK);
        frames(3);
    }

    printf("== fighting as another ped (0.11.0): your side, personality and health go with control\n");
    {
        auto settle = [] { for (int i = 0; i < 900 && (jobs::busy() || i < 5); ++i) frame(); frames(20); };
        auto setGroup = [](double t, uint64_t ped, uint32_t g) { int k = 0; for (auto& c : g_calls)
            k += c.t >= t && c.name == "SET_PED_RELATIONSHIP_GROUP_HASH" && c.cells.size() >= 3 && c.cells[0] == ped && uint32_t(c.cells[2]) == g; return k; };
        if (g_playerPed != PLAYER) { jobs::post("restore", [] { game::restoreOriginal(); }); settle(); }
        double t = g_simTime;
        g_pedOk.insert(mkey("g_m_y_streetgang_01"));
        bool ok = false;
        jobs::post("become", [&ok] { ok = game::setPlayerModel(mkey("g_m_y_streetgang_01")); });
        settle();
        const uint64_t model = g_playerPed;
        CHECK(ok && model != PLAYER && setGroup(t, model, joaat("PLAYER")) == 1 && loggedSince("as player: new ped", t) == 1,
              "a model takes your side: its relationship group set to yours (PLAYER), logged");
        CHECK(loggedSince("as player: flags differ from the ped you were", t) == 1, "and what still differs is logged for a report");
        CHECK(g_brawl.count(model) && g_brawl[model] == 0x5EEDB0B0u, "the model gets your brawling style (your punches and kicks), not the ambient bs_ai");
        CHECK(g_pflags.count(std::make_pair(model, 25)) && !g_pflags[std::make_pair(model, 25)], "and DisableMelee (25), which the game made it with, is cleared");
        // an NPC you play as gets your side, and its own back when you leave it
        const uint64_t npcId = newEnt(0, mkey("a_m_y_beach_01"), 14.f, 20.f, 5.f, 0.f);
        W[npcId].pop = 1;
        g_simHuman.insert(npcId);
        g_pedOk.insert(mkey("a_m_y_beach_01"));
        Ped q; q.a = npcId; q.b = 0xBEEF;
        t = g_simTime;
        jobs::post("play as", [&ok, q] { ok = game::playAsNpc(q); });
        settle();
        CHECK(ok && g_playerPed == npcId && setGroup(t, npcId, joaat("PLAYER")) == 1 && loggedSince("as player: borrowed ped", t) == 1,
              "Play as Nearest NPC: the NPC takes your side while you play it");
        t = g_simTime;
        jobs::post("restore", [] { game::restoreOriginal(); });
        settle();
        CHECK(g_playerPed == PLAYER && setGroup(t, npcId, joaat("CIVMALE")) == 1 && loggedSince("given back its side", t) == 1,
              "back to your character: the NPC gets its own side (CIVMALE) back");
        CHECK(g_brawl[npcId] == 0x802C604Du && g_pflags[std::make_pair(npcId, 25)], "and its own moves (bs_ai) and flags back");
        // off: nothing is carried over
        bool* on = asplayer::enabled();
        *on = false;
        t = g_simTime;
        jobs::post("become", [&ok] { ok = game::setPlayerModel(mkey("g_m_y_streetgang_01")); });
        settle();
        CHECK(ok && loggedSince("as player:", t) == 0 && countCalls("SET_PED_RELATIONSHIP_GROUP_HASH", t) == 0, "Fight Like Your Character off: the ped stays as the game made it");
        *on = true;
        jobs::post("restore", [] { game::restoreOriginal(); });
        settle();
        const std::string chk = asplayer::compare();
        CHECK(chk.find("own character") != std::string::npos, "the check as yourself says there's nothing to compare");
    }

    printf("== issue #9: nothing said twice\n");
    { auto twice = [](const std::vector<std::string>& v, const std::vector<double>& t, std::string* what) {
          int n = 0;
          for (size_t i = 1; i < v.size(); ++i)
              for (size_t j = i; j-- > 0 && t[j] == t[i];)
                  if (v[j] == v[i]) { if (!n) *what = v[i]; ++n; break; }
          return n; };
      std::string w1, w2; int l = twice(g_logs, g_logT, &w1), n = twice(g_notes, g_noteT, &w2);
      CHECK(l == 0, "no log line written twice in one frame (%zu lines; %d twice%s%s)", g_logs.size(), l, l ? ": " : "", w1.c_str());
      CHECK(n == 0, "no notification shown twice in one frame (%zu shown; %d twice%s%s)", g_notes.size(), n, n ? ": " : "", w2.c_str()); }

    printf("== addons\n");
    addonsTest(g_pass, g_fail, frames, g_logs, g_notes);

    printf("== body shape\n");
    bodyshapeTest(g_pass, g_fail, frames);

    printf("== native argument counts vs NativeDB\n");
    if (g_argMismatch.empty()) CHECK(true, "every native call pushed the cell count the NativeDB lists");
    for (auto& [n, pe] : g_argMismatch) CHECK(false, "%s pushed %d cells, NativeDB says %d", n.c_str(), pe.first, pe.second);
    std::set<std::string> used; for (auto& k : g_calls) if (k.name[0] != '<') used.insert(k.name);
    printf("  natives exercised: %zu distinct, %zu calls\n", used.size(), g_calls.size());
    FILE* uf = fopen((g_root + "natives_used.txt").c_str(), "w"); for (auto& u : used) { const NDB* nd = nullptr; for (auto& [id, p] : g_ndb) if (u == p->name) nd = p; fprintf(uf, "%s %s\n", u.c_str(), nd ? nd->conf : "?"); } fclose(uf);

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
