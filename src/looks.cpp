// Kerosene - character looks: dress a ped in one of its own model's looks (outfit:<model>#look=N), 0.10.0.
//
// Pull request #26 by dschmidt10 (github.com/dschmidt10), reworked on merge. A model such as cs_mandy has a list of
// looks in the game's outfit data (packs.rpf); a ped of that model normally gets one at random, and some (Mandy's look
// 1) are never picked at random. The game's own routines put a ped into a chosen one. Which routines, and in which
// order, come from the Protagonist Swap Mod (github.com/Sweet-Victory/protagonist-swap-mod, alpha 2.0, wears.rs,
// GPL-3.0-or-later); this file is Kerosene's own code that calls them. Each routine was read again in the 1.0.2.1
// executable (game_scarlett_master.exe, PE timestamp 1794606036):
//   0x000BF810  ModelInfo(u64 key, u32* number out, u8 skipCheck): the model's record through the key -> number map, the
//               lookup the PR and the mod re-implemented by hand. Pure: reads the map and the record table, nothing else.
//   0x05B56080  DefaultLook(u8 key[12] out, u32 number, u32 index): look `index` of the model as a 12-byte MetaPed key:
//               bytes 0-3 the look's id (the model's look table, 0x01D6FCE0, bound-checked: past the last look it
//               writes the invalid key, id 0), 4-7 the hash the model's looks are filed under (its record's +0x21C),
//               8 (gender << 4) | 4, 9-11 00 03 FF, then 0x007A0E70 (byte 9 |= 4).
//   0x007A0E80  RequestMetaPedAsset(key* out, const key*, 0, pos[4], Delegate*, Delegate*): asks for the look's files,
//               through metaped::requestPiece, the request the wardrobe already uses for one piece. A look's key is a
//               MetaPed asset key like a piece's (0x007A0F00 only turns away type 2; a look is type 4), and the
//               resident check and the outfit record below find it through the same asset table (0x00B47170).
//   Not used: 0x05BAFA20, the PR's LoadLook. It takes the model-streaming lock (0x074FC280 via 0x000FD6E0), which keeps
//               its per-thread state in TLS slot 0 (+0x1438, +0x1440). On a plugin's script thread slot 0 isn't the
//               game's block (the game's was slot 14 under larp, 33 under VIctory: spawn.cpp), so it faulted on every
//               look whose files weren't already in (in game under larp, 2026-12-08: only the two looks the ped and a
//               spawned Mandy already wore went on), and where it didn't fault it wrote into another module's TLS.
//   0x02778940  OutfitRecord(const key*): the look's record once its files are in (0 before); +0x3D8 a stamp that
//               DirectEquipItem checks against its 4th argument.
//   0x019E4E60  DirectEquipItem(CPed*, const key*, u8 mode, u64 stamp, Delegate* done, Delegate* failed): mode 2 puts
//               the whole look on (mode 1 is one piece, metaped.cpp). It returns 0, changing nothing, while the look
//               isn't ready (no record, not loaded, the game's equip queue full), so it's simply asked again.
//   0x019E4DD0  IsMetaPedAssetResident(const key*): the same check metaped.cpp polls for one piece.
//   0x0526E340  the CPed of an entity reference (metaped.cpp's resolver), so this works on any ped, not only on you.
// Every routine's first bytes are checked and every call is under SEH; a fault switches the feature off for the
// session (a fault reading a look's key is asked again, 0.2 s apart, a few times).
//
// Timing, as the PR's author found in game (2026-12-08): the first time a look is used its files come from disk, which
// takes far longer than a fixed number of frames at a high frame rate. So the waits are in seconds: the files are asked
// for (again every second while they aren't in, as the wardrobe does for pieces), and the ped is dressed as soon as
// they're in, or tried 0.75 s after the first ask, then every 0.25 s while the game has no outfit record yet or says
// not yet, for up to 10 s.
//
// Changes from the PR: any ped (NPC Inspector, spawned peds, a model you became), not only the local player through
// the global player pointer; the game's own model lookup instead of a copy of it; the files asked for with the
// wardrobe's request instead of LoadLook (above); the wait on the worker fiber, polling the resident flag; the looks of
// a model read once and kept; signature checks. The waiting and retrying is shared code: the simulator runs the same
// loop against a stand-in for the game.
//
// The look goes on once. When the game dresses the ped again on its own (a cutscene, a respawn, a model change), it
// picks a look itself: choose the look again then.
#include "kerosene.h"

#include <cstring>
#include <map>

namespace looks {

const char* text(Result r) {
    switch (r) {
    case Result::Done: return "done";
    case Result::Unsupported: return "unavailable";
    case Result::NoPed: return "no ped";
    case Result::NoLooks: return "no looks of its own";
    case Result::NoSuchLook: return "no such look";
    case Result::NotLoaded: return "didn't load";
    case Result::Refused: return "the game didn't take it";
    case Result::Faulted: return "faulted";
    }
    return "?";
}

namespace {
constexpr int kMostLooks = 128;           // the look table's index is 16 bits; no model comes near this
constexpr double kFirstTry = 0.75;        // seconds after asking for the files: the first try, if they don't report in
constexpr double kRetryEvery = 0.25;      // seconds between tries while the game says not yet
constexpr double kGiveUpAfter = 10.0;     // seconds after asking for the files
constexpr double kAskEvery = 1.0;         // seconds between asks for the files while they aren't in
constexpr int kMostRefusals = 3;          // asks in a row the game turns away before giving up
constexpr double kKeyAgainEvery = 0.2;    // a faulted key read: asked again this often...
constexpr int kKeyReads = 3;              // ...this many times

// The look being put on: its key (DirectEquipItem copies it), and for the simulator who and which look.
struct Held {
    alignas(16) uint8_t key[16];
    Ped ped;
    int index;
    double readyAt;   // simulator: when its files are in
    uint64_t donor;   // simulator: another model's look (Wear Their Look), 0 the ped's own
};

// The ped's object, its model (number and record, checked against each other) and the hash its looks are filed under.
// self: the record of the ped's own model (the same as record, except for another model's look: Wear Their Look, 0.11.0).
struct Target { uint64_t ped = 0, record = 0, self = 0; uint32_t number = 0, filed = 0; };

// The looks of a model, read once (the look table doesn't change while the game runs).
struct Known { uint32_t number = 0, filed = 0; std::vector<uint32_t> ids; };
std::map<uint64_t, Known> g_known;  // by model record

bool g_faulted = false;  // a fault in a call that isn't asked again switches it off for the session
std::string g_why;
}  // namespace

// ---- the game: its calls, one function each (the simulator has its own versions further down) -----------------------
#if defined(_WIN32) && defined(_MSC_VER)
namespace {
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint64_t kResolveRva = 0x0526E340, kModelRva = 0x000BF810, kLookRva = 0x05B56080, kRecordRva = 0x02778940,
                   kDressRva = 0x019E4E60, kResidentRva = 0x019E4DD0;
constexpr uint32_t kModelInfoOff = 0x20;  // CPed -> its model's record
constexpr uint32_t kFiledOff = 0x21C;     // record -> the hash its looks are filed under (0: no looks)
constexpr uint32_t kStampOff = 0x3D8;     // outfit record -> the stamp DirectEquipItem checks
constexpr uint32_t kNoModel = 0x3FFFFF;
constexpr uint8_t kWholeLook = 2;         // DirectEquipItem mode: the whole look

const uint8_t kResolveSig[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
const uint8_t kModelSig[] = {0x56, 0x57, 0x55, 0x53, 0x48, 0x85, 0xC9, 0x74, 0x4B, 0x44, 0x8B, 0x15};
const uint8_t kLookSig[] = {0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0xC7, 0x41, 0x08, 0x00, 0x00, 0x03, 0xFF};
const uint8_t kRecordSig[] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x74, 0x24, 0x28, 0x48, 0x89, 0xCA};
const uint8_t kDressSig[] = {0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xB4, 0x24, 0xD8, 0x00, 0x00, 0x00};
const uint8_t kResidentSig[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x8D, 0x7C, 0x24, 0x20};

struct Delegate { const void* ctx; uint64_t invoke, copy, destroy; };
static_assert(sizeof(Delegate) == 32, "DirectEquipItem copies a delegate as 32 bytes");
using ResolveFn = uint64_t(__fastcall*)(const void*);
using ModelFn = uint64_t(__fastcall*)(uint64_t, uint32_t*, uint8_t);
using LookFn = uint8_t*(__fastcall*)(uint8_t*, uint32_t, uint32_t);
using RecordFn = uint64_t(__fastcall*)(const uint8_t*);
using DressFn = uint8_t(__fastcall*)(uint64_t, const uint8_t*, uint8_t, uint64_t, const Delegate*, const Delegate*);
using ResidentFn = uint8_t(__fastcall*)(const uint8_t*);

uint64_t g_base = 0;
int g_state = 0;  // 0 unchecked, 1 ready, -1 not this build

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}
bool same(uint64_t rva, const uint8_t* sig, size_t n) { return readable(g_base + rva, n) && memcmp(reinterpret_cast<const void*>(g_base + rva), sig, n) == 0; }

bool check() {
    if (g_faulted) { g_why = "switched off after a fault this session (ViceHook.log)"; return false; }
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uint64_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !readable(g_base, 0x400)) { g_why = "game image not found"; return false; }
    memcpy(&pe, reinterpret_cast<const void*>(g_base + 0x3C), 4);
    if (pe < 0x40 || pe > 0x1000 || !readable(g_base + pe, 0x60)) { g_why = "game image unreadable"; return false; }
    memcpy(&stamp, reinterpret_cast<const void*>(g_base + pe + 8), 4);
    memcpy(&size, reinterpret_cast<const void*>(g_base + pe + 0x18 + 0x38), 4);
    if (stamp != KEROSENE_GAME_BUILD || size != kImageSize) { g_why = "needs game build 1.0.2.1"; return false; }
    if (!same(kResolveRva, kResolveSig, sizeof kResolveSig) || !same(kModelRva, kModelSig, sizeof kModelSig) ||
        !same(kLookRva, kLookSig, sizeof kLookSig) || !same(kRecordRva, kRecordSig, sizeof kRecordSig) ||
        !same(kDressRva, kDressSig, sizeof kDressSig) || !same(kResidentRva, kResidentSig, sizeof kResidentSig)) {
        g_why = "the game's look routines aren't where 1.0.2.1 has them";
        util::log("looks: signature check failed, switched off");
        return false;
    }
    g_state = 1;
    return true;
}

// ---- calls into the game. No C++ objects with destructors live in these functions (SEH rules). ----------------------
uint64_t guardedResolve(uint64_t a, uint64_t b) {
    alignas(16) uint64_t ref[2] = {a, b};
    __try {
        return reinterpret_cast<ResolveFn>(g_base + kResolveRva)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return 0;
    }
}
// 1 found, 0 not in the game's model list, -1 a fault.
int guardedModel(uint64_t key, uint32_t* number, uint64_t* record) {
    __try {
        uint32_t n = kNoModel;
        const uint64_t r = reinterpret_cast<ModelFn>(g_base + kModelRva)(key, &n, 1);
        *number = n & kNoModel;
        *record = r;
        return r && *number != kNoModel ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
// Reading a look's key: a fault here is asked again a few times, so it doesn't switch the feature off.
int guardedLook(uint32_t number, uint32_t index, uint8_t* key16) {
    __try {
        memset(key16, 0, 16);
        reinterpret_cast<LookFn>(g_base + kLookRva)(key16, number, index);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
// 1 loaded, 0 not yet, -1 a fault.
int guardedResident(const uint8_t* key16) {
    __try {
        return reinterpret_cast<ResidentFn>(g_base + kResidentRva)(key16) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
// 1 taken, 0 not taken (yet), 2 no outfit record yet (its files aren't in), -1 a fault.
int guardedDress(uint64_t ped, const uint8_t* key16) {
    alignas(16) Delegate none[2] = {};
    __try {
        const uint64_t record = reinterpret_cast<RecordFn>(g_base + kRecordRva)(key16);
        if (!readable(record + kStampOff, 8)) return 2;
        const uint64_t stamp = *reinterpret_cast<const uint64_t*>(record + kStampOff);
        return reinterpret_cast<DressFn>(g_base + kDressRva)(ped, key16, kWholeLook, stamp, &none[0], &none[1]) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}

// The model record of a CPed, 0 if it can't be read.
uint64_t modelInfo(uint64_t ped) {
    uint64_t info = 0;
    if (ped && readable(ped + kModelInfoOff, 8)) memcpy(&info, reinterpret_cast<const void*>(ped + kModelInfoOff), 8);
    return info;
}

bool gameCheck(std::string* why) {
    const bool ok = check();
    if (!ok && why) *why = g_why;
    if (ok && !metaped::canWear(why)) return false;  // the files are asked for with the wardrobe's request
    return ok;
}
Result gameTarget(const Ped& p, Target* t, std::string* why) {
    t->ped = guardedResolve(p.a, p.b);
    if (!t->ped) { if (why) *why = g_faulted ? "fault reading the ped (switched off)" : "the game has no ped there"; return g_faulted ? Result::Faulted : Result::NoPed; }
    const uint64_t info = modelInfo(t->ped);
    const int r = guardedModel(game::modelOf(p), &t->number, &t->record);
    if (r < 0) { if (why) *why = "the game's model lookup faulted (switched off for this session)"; util::log("looks: model lookup faulted; switched off"); return Result::Faulted; }
    if (!r || !info || t->record != info) { if (why) *why = "its model isn't one the game can read the looks of"; return Result::NoLooks; }
    if (readable(t->record + kFiledOff, 4)) memcpy(&t->filed, reinterpret_cast<const void*>(t->record + kFiledOff), 4);
    t->self = info;
    return Result::Done;
}
// Wear Their Look (0.11.0): the ped p, and the looks of another model (`donor`). The look is built for the donor's model
// and put on p by the same whole-look dressing, the way the Protagonist Swap Mod dresses a lead in another character's look.
Result gameTargetFor(const Ped& p, uint64_t donor, Target* t, std::string* why) {
    t->ped = guardedResolve(p.a, p.b);
    if (!t->ped) { if (why) *why = g_faulted ? "fault reading the ped (switched off)" : "the game has no ped there"; return g_faulted ? Result::Faulted : Result::NoPed; }
    t->self = modelInfo(t->ped);
    if (!t->self) { if (why) *why = "the ped's model can't be read"; return Result::NoPed; }
    const int r = guardedModel(donor, &t->number, &t->record);
    if (r < 0) { if (why) *why = "the game's model lookup faulted (switched off for this session)"; util::log("looks: model lookup faulted; switched off"); return Result::Faulted; }
    if (!r) { if (why) *why = "that model isn't loaded in the game's model list"; return Result::NoLooks; }
    if (readable(t->record + kFiledOff, 4)) memcpy(&t->filed, reinterpret_cast<const void*>(t->record + kFiledOff), 4);
    return Result::Done;
}
int gameKey(const Target& t, int index, uint8_t* key16) { return guardedLook(t.number, uint32_t(index), key16); }
// 1 the game took the request, 0 it turned it away (why), -1 it faulted (metaped.cpp switches itself off).
int gameRequest(Held& h, std::string* why) {
    metaped::PieceKey k;
    memcpy(&k.lo, h.key, 8);
    memcpy(&k.hi, h.key + 8, 4);
    if (metaped::requestPiece(k, why)) return 1;
    return metaped::canWear(nullptr) ? 0 : -1;
}
int gameResident(const Held& h) { return guardedResident(h.key); }
// 1 the same ped with the same model (its object in *ped), 0 gone or another model, -1 a fault.
int gamePed(const Ped& p, const Target& t, uint64_t* ped) {
    *ped = guardedResolve(p.a, p.b);
    if (g_faulted) return -1;
    return *ped && modelInfo(*ped) == t.self ? 1 : 0;
}
int gameDress(uint64_t ped, const Held& h) { return guardedDress(ped, h.key); }
}  // namespace

#else  // the simulator, and builds that aren't MSVC: a stand-in for the game (tests only: tests/sim/sim.cpp sets these)
bool simOn = false;
std::map<uint64_t, int> simLooks;               // model key -> how many looks it has
double simLoadSeconds = 0.3;                    // how long a look's files take to come in
int simRefuseAsks = 0;                          // the next asks for the files the game turns away
int simRefusals = 0;                            // the next dress calls the game says not yet to, with the files in
int simDresses = 0, simAsks = 0, simDressCalls = 0;
uint64_t simLastDonor = 0;  // the model whose look the last dressing put on (0: the ped's own)
std::function<void(const Ped&, int)> simDress;  // what putting look N on does to the ped's look
namespace {
bool gameCheck(std::string* why) {
    if (simOn) return true;
    if (why) *why = "needs game build 1.0.2.1";
    return false;
}
Result gameTarget(const Ped& p, Target* t, std::string*) {
    t->ped = p.a;
    t->record = game::modelOf(p);
    t->number = 1;
    const auto it = simLooks.find(t->record);
    t->filed = it != simLooks.end() && it->second > 0 ? 0xF11ED000u : 0;
    t->self = t->record;
    return Result::Done;
}
Result gameTargetFor(const Ped& p, uint64_t donor, Target* t, std::string*) {
    t->ped = p.a;
    t->self = game::modelOf(p);
    t->record = donor;
    t->number = 2;
    const auto it = simLooks.find(donor);
    t->filed = it != simLooks.end() && it->second > 0 ? 0xF11ED000u ^ uint32_t(donor) : 0;
    return Result::Done;
}
int gameKey(const Target& t, int index, uint8_t* key16) {
    memset(key16, 0, 16);
    const auto it = simLooks.find(t.record);
    if (it == simLooks.end() || index >= it->second) return 1;  // the invalid key
    const uint32_t id = 0x10C00000u + uint32_t(index);
    memcpy(key16, &id, 4);
    memcpy(key16 + 4, &t.filed, 4);
    return 1;
}
int gameRequest(Held& h, std::string* why) {
    ++simAsks;
    if (simRefuseAsks > 0) { --simRefuseAsks; if (why) *why = "the game wouldn't load it"; return 0; }
    if (h.readyAt <= 0) h.readyAt = util::now() + simLoadSeconds;  // the first ask the game takes starts the load
    return 1;
}
int gameResident(const Held& h) { return h.readyAt > 0 && util::now() >= h.readyAt ? 1 : 0; }
int gamePed(const Ped& p, const Target& t, uint64_t* ped) {
    *ped = p.a;
    return game::exists(p) && game::modelOf(p) == t.self ? 1 : 0;
}
int gameDress(uint64_t, const Held& h) {
    ++simDressCalls;
    if (h.readyAt <= 0 || util::now() < h.readyAt) return 2;
    if (simRefusals > 0) { --simRefusals; return 0; }
    ++simDresses;
    simLastDonor = h.donor;
    if (simDress) simDress(h.ped, h.index);
    return 1;
}
}  // namespace
#endif

// ---- what the menu uses: the same on the game and in the simulator ---------------------------------------------------
namespace {
Result target(const Ped& p, Target* t, std::string* why) {
    *t = Target{};
    if (!gameCheck(why)) return g_faulted ? Result::Faulted : Result::Unsupported;
    if (!game::exists(p)) { if (why) *why = "no ped"; return Result::NoPed; }
    return gameTarget(p, t, why);
}

// The model's looks in the game's order: look N while it's filed under the model's own hash (past the last one the game
// gives its invalid key). False when the game's look routine faulted (asked again next time).
bool ids(const Target& t, std::vector<uint32_t>* out, std::string* why) {
    auto it = g_known.find(t.record);
    if (it != g_known.end() && it->second.number == t.number && it->second.filed == t.filed) {
        *out = it->second.ids;
        return true;
    }
    out->clear();
    alignas(16) uint8_t key[16];
    for (int i = 0; t.filed && i < kMostLooks; ++i) {
        if (gameKey(t, i, key) < 0) {
            util::log("looks: reading look %d of model %u faulted", i, t.number);
            if (why) *why = "the game's looks couldn't be read just now: try again";
            out->clear();
            return false;
        }
        uint32_t id = 0, under = 0;
        memcpy(&id, key, 4);
        memcpy(&under, key + 4, 4);
        if (!id || under != t.filed || (i > 0 && id == out->front())) break;
        out->push_back(id);
    }
    Known& k = g_known[t.record];
    k.number = t.number;
    k.filed = t.filed;
    k.ids = *out;
    util::log("looks: model %u (record %llX, filed under %08X): %zu looks", t.number, (unsigned long long)t.record, t.filed, out->size());
    return true;
}
}  // namespace

bool supported(std::string* why) { return gameCheck(why); }

bool list(const Ped& p, std::vector<uint32_t>* out, std::string* why) {
    out->clear();
    Target t;
    const Result r = target(p, &t, why);
    if (r == Result::NoLooks) return true;  // a model the game can't give looks to: none
    if (r != Result::Done) return false;
    return ids(t, out, why);
}

// The looks whose files are in now. A ped of this model near you wears one of them, so the look an NPC wears is among
// them (Saved NPCs, 0.10.1): checking is a key build and the game's resident flag per look, nothing is loaded.
bool loaded(const Ped& p, std::vector<int>* out, std::string* why) {
    out->clear();
    Target t;
    const Result r = target(p, &t, why);
    if (r == Result::NoLooks) return true;
    if (r != Result::Done) return false;
    std::vector<uint32_t> known;
    if (!ids(t, &known, why)) return false;
    for (int i = 0; i < int(known.size()); ++i) {
        Held h{};
        h.ped = p;
        h.index = i;
        if (gameKey(t, i, h.key) <= 0) continue;
        uint32_t got = 0;
        memcpy(&got, h.key, 4);
        if (got != known[size_t(i)]) continue;
        const int in = gameResident(h);
        if (in < 0) { if (why) *why = "the game's loader faulted (switched off for this session)"; return false; }
        if (in == 1) out->push_back(i);
    }
    return true;
}

int count(const Ped& p, std::string* why) {
    std::vector<uint32_t> v;
    return list(p, &v, why) ? int(v.size()) : -1;
}

namespace {
Result wearTarget(const Ped& p, const Target& t, uint64_t donor, int index, std::string* why);
}
Result wear(const Ped& p, int index, std::string* why) {
    Target t;
    const Result r = target(p, &t, why);
    if (r != Result::Done) return r;
    return wearTarget(p, t, 0, index, why);
}
// Wear Their Look (0.11.0): look `index` of another model on p (Jason or Lucia), who stays who they are.
Result wearFrom(const Ped& p, uint64_t donor, int index, std::string* why) {
    if (!gameCheck(why)) return g_faulted ? Result::Faulted : Result::Unsupported;
    if (!game::exists(p)) { if (why) *why = "no ped"; return Result::NoPed; }
    Target t;
    const Result r = gameTargetFor(p, donor, &t, why);
    if (r != Result::Done) return r;
    return wearTarget(p, t, donor, index, why);
}
int countOf(const Ped& p, uint64_t donor, std::string* why) {
    if (!gameCheck(why) || !game::exists(p)) return -1;
    Target t;
    const Result r = gameTargetFor(p, donor, &t, why);
    if (r == Result::NoLooks) return 0;
    if (r != Result::Done) return -1;
    std::vector<uint32_t> v;
    return ids(t, &v, why) ? int(v.size()) : -1;
}
namespace {
Result wearTarget(const Ped& p, const Target& t, uint64_t donor, int index, std::string* why) {
    std::vector<uint32_t> known;
    if (!ids(t, &known, why)) return Result::NotLoaded;
    if (known.empty()) { if (why) *why = "this model has no looks of its own"; return Result::NoLooks; }
    if (index < 0 || index >= int(known.size())) {
        if (why) *why = util::fmt("this model has looks 0 to %d", int(known.size()) - 1);
        return Result::NoSuchLook;
    }
    Held h{};
    h.ped = p;
    h.index = index;
    h.donor = donor;
    const uint32_t id = known[size_t(index)];

    // The look's key. Reading it can fault the first time after a model change and work a moment later (the PR's
    // author, in game): read again 0.2 s apart a few times.
    uint64_t ped = 0;
    for (int reads = 1;; ++reads) {
        if (gameKey(t, index, h.key) > 0) break;
        util::log("looks: reading the key of look %d (%08X) of model %u faulted (try %d of %d)", index, id, t.number, reads, kKeyReads);
        if (reads >= kKeyReads) {
            if (why) *why = "the game's looks couldn't be read just now: try again";
            return Result::NotLoaded;
        }
        WAIT(int(kKeyAgainEvery * 1000));
        const int same = gamePed(p, t, &ped);
        if (same < 0) { if (why) *why = "fault reading the ped (switched off)"; return Result::Faulted; }
        if (!same) { if (why) *why = game::exists(p) ? "it changed model" : "the ped is gone"; return Result::NoPed; }
    }
    uint32_t got = 0, under = 0;
    memcpy(&got, h.key, 4);
    memcpy(&under, h.key + 4, 4);
    if (got != id || under != t.filed) {
        g_known.erase(t.record);
        if (why) *why = "the game's looks for this model changed: open the page again";
        return Result::NoSuchLook;
    }

    // Its files asked for (again every second while they aren't in), then the ped dressed: as soon as the files are in,
    // or tried after 0.75 s and every 0.25 s while the game says not yet. The ped is looked up again each time: it can be
    // rebuilt, change model or go. Waits on the worker fiber.
    const double t0 = util::now();
    double nextTry = t0 + kFirstTry, nextAsk = t0;
    int calls = 0, asks = 0, refusals = 0, last = 2, resident = 0;
    std::string askWhy;
    for (;;) {
        const double now = util::now();
        resident = gameResident(h);
        if (resident < 0) { if (why) *why = "the game's loader faulted (switched off for this session)"; return Result::Faulted; }
        if (resident == 0 && now >= nextAsk) {
            askWhy.clear();
            const int r = gameRequest(h, &askWhy);
            ++asks;
            nextAsk = now + kAskEvery;
            if (r < 0) {
                if (why) *why = "the game's loader faulted (switched off for this session)";
                util::log("looks: asking for the files of look %d (%08X) faulted: %s", index, id, askWhy.c_str());
                return Result::Faulted;
            }
            refusals = r ? 0 : refusals + 1;
            if (refusals >= kMostRefusals) {
                util::log("looks: the game turned away the files of look %d (%08X) of model %u %d times: %s", index, id, t.number, refusals, askWhy.c_str());
                if (why) *why = "the game wouldn't load it";
                return Result::NotLoaded;
            }
        }
        if (resident == 1 && !calls && nextTry > now) nextTry = now;  // in already: no need to wait for the first try
        if (now >= nextTry) {
            const int same = gamePed(p, t, &ped);
            if (same < 0) { if (why) *why = "fault reading the ped (switched off)"; return Result::Faulted; }
            if (!same) {
                if (why) *why = game::exists(p) ? "it changed model" : "the ped is gone";
                return Result::NoPed;
            }
            last = gameDress(ped, h);
            ++calls;
            if (last < 0) {
                if (why) *why = "the game's dressing faulted (switched off for this session)";
                util::log("looks: dressing faulted on look %d (%08X); switched off", index, id);
                return Result::Faulted;
            }
            if (last == 1) {
                util::log("looks: ped %llX (model %u) in look %d (%08X) after %.2f s, %d call%s, %d ask%s, files %s", (unsigned long long)ped, t.number,
                          index, id, util::now() - t0, calls, calls == 1 ? "" : "s", asks, asks == 1 ? "" : "s", resident == 1 ? "in" : "not reported in");
                return Result::Done;
            }
            nextTry = now + kRetryEvery;
        }
        if (now - t0 >= kGiveUpAfter) break;
        WAIT(100);
    }
    util::log("looks: look %d (%08X) of model %u not put on after %.1f s: %d call%s, %d ask%s, last %s, files %s", index, id, t.number, util::now() - t0,
              calls, calls == 1 ? "" : "s", asks, asks == 1 ? "" : "s", last == 2 ? "no outfit record" : "not taken", resident == 1 ? "in" : "not in");
    if (last == 2) {
        if (why) *why = "its files didn't load";
        return Result::NotLoaded;
    }
    if (why) *why = "the game didn't take it (the ped may be too far away to change)";
    return Result::Refused;
}

}  // namespace

}  // namespace looks
