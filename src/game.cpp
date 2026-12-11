// Kerosene - the game layer. Everything that touches natives in a non-obvious way lives here.
//
// Facts this file relies on (sources in README "Research notes"):
//  * Entities are 16-byte script references (two cells); "all zero" means none.
//  * Model keys are 64-bit. natives.h types model parameters as 32-bit Hash, which drops the high half,
//    so every model native below is called through vh::invoke with the full key.
//  * Headings are radians. Camera rotation units are not documented for VI, so they are learned in game
//    by comparing the gameplay camera's rotation with the direction from the camera to the player.
//  * Every native call is guarded by ViceHook (a fault is caught and returns zeros), so probing a native
//    whose layout is unknown cannot crash the game, but results are always validated before use.
#include "kerosene.h"

#include <memory>

namespace game {

namespace id {
constexpr uint64_t GET_ENTITY_MODEL             = 0x6DEF2C9A2589560Cull;
constexpr uint64_t IS_MODEL_A_PED               = 0x292E82253C0F6216ull;
constexpr uint64_t IS_MODEL_A_VEHICLE           = 0xD21824F5CAB09D98ull;
constexpr uint64_t IS_MODEL_VALID               = 0xF848F103C6D37271ull;
constexpr uint64_t IS_THIS_MODEL_A_BOAT         = 0xA48BC4EA86630383ull;
constexpr uint64_t REQUEST_MODEL                = 0x9DB903CF05D701C5ull;
constexpr uint64_t HAS_MODEL_LOADED             = 0x622A2E49ED7C4747ull;
constexpr uint64_t SET_MODEL_AS_NO_LONGER_NEEDED = 0xD742B065B5269106ull;
constexpr uint64_t GET_PED_NEARBY_PEDS          = 0x8173B594DC070A03ull;
constexpr uint64_t GET_PED_NEARBY_VEHICLES      = 0x05DEF27D30079634ull;
constexpr uint64_t GET_SCREEN_COORD_FROM_WORLD  = 0x3374F13934AF2850ull;
}  // namespace id

// ---- natives available? -----------------------------------------------------------------------
bool nativeOk(uint64_t nid) {
    static std::vector<std::pair<uint64_t, bool>> cache;
    for (const auto& c : cache)
        if (c.first == nid) return c.second;
    bool ok = nativeExists(nid) != FALSE;
    cache.emplace_back(nid, ok);
    return ok;
}

static bool bool8(uint64_t cell) { return (cell & 0xFF) != 0; }

// Peds made for the player's own body (a model change, a wardrobe stand-in) are not "spawned" for addons: the model
// change has its own event. While one of these is alive, createPed tells addons nothing.
static int g_quietSpawns = 0;
struct QuietSpawn {
    QuietSpawn() { ++g_quietSpawns; }
    ~QuietSpawn() { --g_quietSpawns; }
};

// ---- player & entities ----------------------------------------------------------------------------
Ped me() { return PLAYER::PLAYER_PED_ID(); }
int player() { return PLAYER::GET_PLAYER_INDEX(); }
Vehicle vehicle() { return PED::GET_VEHICLE_PED_IS_USING(me(), FALSE); }
bool driverSeat() {
    const Ped p = me();
    if (!PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) return false;
    const Vehicle v = vehicle();
    return exists(v) && VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, -1) == p;
}
Entity mover() {
    Vehicle v = vehicle();
    return v.valid() ? v : me();
}
bool exists(const Entity& e) { return e.valid() && ENTITY::DOES_ENTITY_EXIST(e); }
bool isPed(const Entity& e) { return exists(e) && ENTITY::IS_ENTITY_A_PED(e); }
Vector3 coords(const Entity& e) { return ENTITY::GET_ENTITY_COORDS(e, FALSE); }
float heading(const Entity& e) { return ENTITY::GET_ENTITY_HEADING(e); }
Vector3 vec(float x, float y, float z) { return Vector3{x, y, z, 0.f}; }
Vector3 offset(const Entity& e, float x, float y, float z) {
    return ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, vec(x, y, z));
}
void teleport(const Entity& e, Vector3 p) { ENTITY::SET_ENTITY_COORDS(e, p, FALSE, FALSE, FALSE, FALSE, -1.0f); }
float dist(Vector3 a, Vector3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- 64-bit model natives ----------------------------------------------------------------------
uint64_t modelOf(const Entity& e) { return e.valid() ? vh::invoke<uint64_t>(id::GET_ENTITY_MODEL, e) : 0; }
bool modelIsPed(uint64_t k) { return k && bool8(vh::invoke<uint64_t>(id::IS_MODEL_A_PED, k)); }
bool modelIsVehicle(uint64_t k) { return k && bool8(vh::invoke<uint64_t>(id::IS_MODEL_A_VEHICLE, k)); }
bool modelIsBoat(uint64_t k) { return k && bool8(vh::invoke<uint64_t>(id::IS_THIS_MODEL_A_BOAT, k)); }
bool modelValid(uint64_t k) { return k && bool8(vh::invoke<uint64_t>(id::IS_MODEL_VALID, k)); }

bool loadModel(uint64_t k, int timeoutMs) {
    if (!k) return false;
    // No IS_MODEL_VALID gate: request it anyway and let HAS_MODEL_LOADED answer.
    vh::invoke<void>(id::REQUEST_MODEL, k, FALSE);
    for (int waited = 0; waited < timeoutMs; waited += 50) {
        if (bool8(vh::invoke<uint64_t>(id::HAS_MODEL_LOADED, k))) return true;
        WAIT(50);
        vh::invoke<void>(id::REQUEST_MODEL, k, FALSE);
    }
    return bool8(vh::invoke<uint64_t>(id::HAS_MODEL_LOADED, k));
}

void releaseModel(uint64_t k) {
    if (k) vh::invoke<void>(id::SET_MODEL_AS_NO_LONGER_NEEDED, k);
}

// ---- becoming another ped -------------------------------------------------------------------------
// How the model changer works (worked out in game 2026-12-02, see CHANGELOG 0.3.1):
//  * SET_PLAYER_MODEL only queues a request (16-entry ring at game+0x6D31698) that nothing in free roam
//    applies, so the player's own ped can't change model in place.
//  * CHANGE_PLAYER_PED is the unnamed native 0x0AB768C90340657C (int player, entity ped, bool, bool, bool)
//    -> bool. It moves the player's control and the gameplay camera to another ped (checked with Lucia and
//    with created peds: PLAYER_PED_ID and the camera follow).
//  * Peds made by the game's async create come out INVISIBLE (IS_ENTITY_VISIBLE false until a script shows
//    them). That was the "Jason vanishes and nothing spawns" bug: control moved into an invisible ped.
// So a model change = create the ped where you stand, show it, move control into it, put it where you were
// (and back in your seat), and hide your story character. Your story character is never deleted: it's kept
// invisible, frozen and without collision, and follows you around so the story system never parks it away
// and "Restore" is instant. Its reference is saved in state.ini so a hot reload doesn't lose it.
// Play as an NPC (0.10.1, from woxa99's pull request #20) moves control into a ped that is already in the world
// instead of a new one: that ped is borrowed, so it's never deleted, and goes back to the world as it was when control
// moves on (releaseBorrowed). state.ini also names the game process it was written in (util::gameSessionId), so a
// reference from an earlier run of the game, which could name a different ped now, is never taken for yours.
// Getting back, whatever happened in between (0.11.0): Kerosene used to forget where you came from as soon as the game
// process ended, so a save made as a model, a restart, a reloaded save or a hot reload after the game dropped Jason or
// Lucia left you in the model with "You're already your own character" or "Couldn't switch back". Now:
//  * state.ini keeps the story character you left (`away`, `original_char`) across game runs; only the ped reference
//    itself is tied to the run that wrote it. Files from earlier builds count as away while they name a ped.
//  * The model each lead really has is learned while you play them (`story_model.<character>`), and from the moment you
//    leave them, so a lead the game now builds in a model's body is told apart from the real one.
//  * Restore tries, in order: the hidden story ped of this run; then the story character from the game's persistent
//    record (revived if down, spawned if parked, despawned and spawned again if it won't come); a story character the
//    game has put in the model's body is rebuilt from its record; then the other lead. Each step is logged.
constexpr uint64_t kChangePlayerPed = 0x0AB768C90340657Cull;
constexpr uint32_t kJason = 0x072B3FF4u, kLucia = 0xD058819Fu;  // joaat("player_jason"), joaat("player_lucia")
static Ped g_original;
static uint32_t g_originalChar = 0;  // its persistent-character hash, to get it back if the game drops it
static bool g_borrowedNpc = false;   // you control an NPC that was already in the world (Play as Nearest NPC)
static bool g_away = false;          // Kerosene moved you off your story character and you aren't back yet (any game run)
static std::vector<std::pair<uint32_t, uint64_t>> g_storyModels;  // models seen on Jason and Lucia while you were them
static std::vector<uint64_t> g_becameModels;  // models Kerosene put you in (latest last): never learned as a lead's body

static std::string storyModelKey(uint32_t hash) { return util::fmt("story_model.%08X", hash); }
static void saveOriginal() {
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    ini.set("original_ped", g_original.valid() ? util::fmt("%016llX:%016llX", (unsigned long long)g_original.a, (unsigned long long)g_original.b) : "");
    ini.set("original_char", g_away && g_originalChar ? util::fmt("%08X", g_originalChar) : "");
    ini.seti("original_borrowed", g_away && g_borrowedNpc ? 1 : 0);
    ini.set("original_session", g_original.valid() ? util::gameSessionId() : "");
    ini.seti("away", g_away ? 1 : 0);
    for (uint32_t hash : {kJason, kLucia}) {
        std::string list;
        for (const auto& m : g_storyModels)
            if (m.first == hash) list += (list.empty() ? "" : ",") + util::fmt("%016llX", (unsigned long long)m.second);
        ini.set(storyModelKey(hash), list);
    }
    std::string became;
    for (uint64_t m : g_becameModels) became += (became.empty() ? "" : ",") + util::fmt("%016llX", (unsigned long long)m);
    ini.set("became_models", became);
    ini.save(util::dataDir() + L"state.ini", "# Kerosene runtime state (used to get you back to your story character after a hot reload or a restart)\n");
}
// The persistent-character hash of a ped (0: none, not a story character).
static uint32_t charOf(const Ped& p) {
    if (!exists(p)) return 0;
    const Entity pc = PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX(p);
    return pc.valid() ? uint32_t(PERSCHAR::VI_GET_PERSCHAR_CHARACTER_HASH(pc)) : 0;
}
static Entity persRecord(uint32_t hash) {
    Entity pc = PERSCHAR::VI_GET_PERSISTENT_CHARACTER(hash);
    if (!pc.valid()) pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(hash);
    return pc;
}
// The ped the game has for a story character now (none when it's parked).
static Ped storyPedNow(uint32_t hash) {
    const Entity pc = persRecord(hash);
    return pc.valid() ? Ped(PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc)) : Ped{};
}
static bool leadsKnown() { return persRecord(kJason).valid() || persRecord(kLucia).valid(); }
// 1 Jason, 0 Lucia, -1 neither, by the ped the game has for each and by the ped's own record.
static int leadOf(const Ped& p) {
    if (!exists(p)) return -1;
    if (storyPedNow(kJason) == p) return 1;
    if (storyPedNow(kLucia) == p) return 0;
    const uint32_t c = charOf(p);
    return c == kJason ? 1 : c == kLucia ? 0 : -1;
}
static bool becameModel(uint64_t model) {
    return std::find(g_becameModels.begin(), g_becameModels.end(), model) != g_becameModels.end();
}
static void noteBecame(uint64_t model) {  // saved with the next saveOriginal()
    if (!model) return;
    g_becameModels.erase(std::remove(g_becameModels.begin(), g_becameModels.end(), model), g_becameModels.end());
    g_becameModels.push_back(model);
    if (g_becameModels.size() > 24) g_becameModels.erase(g_becameModels.begin());
}
static void noteStoryModel(uint32_t hash, uint64_t model) {
    if ((hash != kJason && hash != kLucia) || !model) return;
    for (const auto& m : g_storyModels)
        if (m.first == hash && m.second == model) return;
    int n = 0;
    for (const auto& m : g_storyModels) n += m.first == hash;
    if (n >= 6) return;  // a lead has very few bodies; more is something else
    if (becameModel(model)) {  // a body Kerosene gave you, kept by the game for the lead (a save made as a model)
        util::log("story model: 0x%016llX on 0x%08X is a model you became, not theirs: not learned", (unsigned long long)model, hash);
        return;
    }
    g_storyModels.emplace_back(hash, model);
    util::log("story model: 0x%08X is 0x%016llX", hash, (unsigned long long)model);
    saveOriginal();
}
// Is `model` the body of story character `hash`? 1 yes, 0 no, -1 not known (nothing learned for it yet).
static int storyModelMatch(uint32_t hash, uint64_t model) {
    if (!model) return -1;
    bool any = false;
    for (const auto& m : g_storyModels) {
        if (m.first != hash) continue;
        any = true;
        if (m.second == model) return 1;
    }
    // The game's own record of the model (_GET_PERSCHAR_MODEL_NAME, 64-bit through invoke). Its meaning isn't checked in
    // game, so it can only confirm a match, never declare a mismatch on its own.
    const uint64_t rec = vh::invoke<uint64_t>(0x39FE8C2E5FF208F9ull, hash);
    if (rec && (rec == model || (rec >> 32 == 0 && uint32_t(rec) == uint32_t(model)))) return 1;
    if (any || becameModel(model)) return 0;  // a body Kerosene gave you is never the lead's own
    return -1;
}
static void loadOriginal() {
    static bool done = false;
    if (done) return;
    const Ped current = me();
    if (!current.valid()) return;  // the world isn't up yet: try again next time
    done = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"state.ini");
    for (uint32_t hash : {kJason, kLucia})
        for (const std::string& k : util::split(ini.get(storyModelKey(hash)), ','))
            if (const uint64_t m = strtoull(util::trim(k).c_str(), nullptr, 16)) g_storyModels.emplace_back(hash, m);
    for (const std::string& k : util::split(ini.get("became_models"), ','))
        if (const uint64_t m = strtoull(util::trim(k).c_str(), nullptr, 16)) g_becameModels.push_back(m);
    const std::string v = ini.get("original_ped");
    const std::string session = ini.get("original_session");
    const int away = ini.geti("away", -1);
    // Before this build there was no `away`: a file that names a ped was written while you were someone else.
    g_away = away == 1 || (away < 0 && !v.empty());
    if (!g_away) return;
    g_originalChar = uint32_t(strtoul(ini.get("original_char").c_str(), nullptr, 16));
    g_borrowedNpc = ini.geti("original_borrowed", 0) != 0;
    const bool sameRun = !session.empty() && session == util::gameSessionId();
    util::log("restore state: away from story character 0x%08X (%s run of the game)%s", g_originalChar,
              sameRun ? "this" : "an earlier", g_borrowedNpc ? ", an NPC you took over" : "");
    if (!sameRun || v.size() != 33 || v[16] != ':') return;  // a reference from an earlier run could name anyone now
    Ped p;
    p.a = strtoull(v.substr(0, 16).c_str(), nullptr, 16);
    p.b = strtoull(v.substr(17).c_str(), nullptr, 16);
    if (p.valid() && p == current) { g_away = false; return; }  // you're it already (tick clears the file)
    // Only while it's still your story character: a reference the game has since reused for another ped is dropped,
    // and restore finds the character from its record instead.
    const uint32_t c = charOf(p);
    if (p.valid() && exists(p) && (!g_originalChar || !c || c == g_originalChar)) g_original = p;
}
static void clearOriginal() {
    g_original = Ped{};
    g_originalChar = 0;
    g_borrowedNpc = false;
    g_away = false;
    saveOriginal();
}

// Where you are against your story character, for state from this run or an earlier one: 0 back in it (or never left),
// 1 away from it (a model, an NPC, or a lead the game now builds in another body), 2 can't tell (you're a lead, Kerosene
// moved you once, and no body is known for that lead yet: only Restore, when asked, rebuilds it), 3 not now (a loading
// screen, a switch, the story records not up yet: never taken for "back", so a restart can't forget you're away).
// Cached for 0.5 s.
static int awayCheck() {
    static double at = -1;
    static int last = 0;
    static Ped lastMe;
    const Ped m = me();
    if (!g_away || !exists(m)) return 0;
    if (g_original.valid() && exists(g_original)) return m != g_original ? 1 : 0;
    const double now = util::now();
    if (now - at < 0.5 && m == lastMe) return last;
    at = now;
    lastMe = m;
    last = 0;
    if (CAM::IS_SCREEN_FADED_OUT() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() || !leadsKnown()) return last = 3;  // not settled
    const int l = leadOf(m);
    if (l < 0) return last = 1;
    const int match = storyModelMatch(l ? kJason : kLucia, modelOf(m));
    return last = match == 1 ? 0 : match == 0 ? 1 : 2;
}
// Remember `p` (the ped you control now, your story character) as the one to come back to, unless one is remembered
// already. True when it was remembered now, so a failed change can forget it again. Never takes a ped you were left in
// by an earlier run (a model the story now has you in) for your story character.
static bool rememberOriginal(const Ped& p) {
    if (g_original.valid() && (exists(g_original) || g_originalChar)) return false;
    if (g_away && awayCheck() != 0) return false;  // still away from an earlier change: keep the character you left
    g_original = p;
    g_borrowedNpc = false;
    g_originalChar = charOf(p);
    if (!g_originalChar) {  // no persistent record from the ped: ask Jason's and Lucia's records instead
        for (uint32_t hash : {kJason, kLucia}) {
            const Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(hash);
            if (pc.valid() && PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc) == p) { g_originalChar = hash; break; }
        }
    }
    if (!g_originalChar) {  // the game names who the player is even when the ped's record doesn't answer
        const uint32_t c = uint32_t(PLAYER::VI_GET_PLAYER_CHARACTER_HASH(0));
        if (c == kJason || c == kLucia) g_originalChar = c;
    }
    noteStoryModel(g_originalChar, modelOf(p));  // the body to come back to, for a later run to check against
    g_away = true;
    saveOriginal();
    return true;
}
static void hide(const Ped& p, bool h) {
    ENTITY::SET_ENTITY_VISIBLE(p, h ? FALSE : TRUE);
    ENTITY::SET_ENTITY_COLLISION(p, h ? FALSE : TRUE, h ? FALSE : TRUE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(p, h ? TRUE : FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(p, h ? TRUE : FALSE);
}
static void show(const Entity& e) {
    if (e.valid()) ENTITY::SET_ENTITY_VISIBLE(e, TRUE);
}
// `fresh`: the first flag of CHANGE_PLAYER_PED. TRUE for a ped Kerosene made (or your story character after one); FALSE
// moving into or out of an NPC that was already in the world, so it keeps its own outfit and equipment (woxa99, #20).
static bool takeControl(const Ped& p, BOOL fresh = TRUE) {
    vh::invoke<uint64_t>(kChangePlayerPed, player(), p, fresh, FALSE, FALSE);
    for (int i = 0; i < 30; ++i) {
        if (me() == p) return true;
        WAIT(50);
    }
    return me() == p;
}
// The seat a ped sits in (-1 driver, 0.. passengers), or -2 when it isn't in that vehicle.
static int seatOf(const Ped& p, const Vehicle& v) {
    if (!exists(v)) return -2;
    for (int s = -1; s < 16; ++s)
        if (VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, s) == p) return s;
    return -2;
}
// Put `np` exactly where `from` is (or in its seat). Call after control has moved.
static void placeLike(const Ped& np, Vector3 pos, float h, const Vehicle& veh, int seat) {
    if (seat >= -1 && exists(veh)) {
        PED::SET_PED_INTO_VEHICLE(np, veh, seat);
    } else {
        teleport(np, pos);
        ENTITY::SET_ENTITY_HEADING(np, h);
    }
}
// Control has moved off a borrowed NPC: it goes back to the world as it was. What the Player page keeps applying to the
// ped you control (God Mode, Invisible, Freeze) is taken off it again (No Ragdoll lets go by itself on a switch), and
// an NPC of the world's may stream out again. Without this, a ped you played as with God Mode on stayed invincible.
static void releaseBorrowed(const Ped& p) {
    if (!exists(p) || p == me()) return;
    asplayer::release(p);  // its own side, personality and health back (0.11.0)
    const player::State& st = player::state();
    if (st.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
    if (st.invisible) ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    if (st.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
    if (!spawnedByKerosene(p)) {  // a ped you spawned stays a mission entity, so it doesn't vanish
        Entity ref = p;
        ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&ref));
    }
}
// The ped control just left, when it isn't the hidden story ped: an NPC you took over goes back to the world, a story
// character is never deleted (a lead the game built in a model's body becomes the story ped to come back to, kept
// hidden; any other story character stays as it is), and a model copy is deleted.
static void leaveBody(Ped p, bool borrowed) {
    if (!exists(p) || p == me()) return;
    if (p == g_original) { hide(p, true); return; }
    if (borrowed) { releaseBorrowed(p); return; }
    if (const uint32_t c = charOf(p)) {
        if (!g_original.valid() && (!g_originalChar || c == g_originalChar)) {
            g_original = p;
            g_originalChar = c;
            hide(p, true);
            util::log("left story character 0x%08X's ped (%llX:%llX): kept hidden, not deleted", c, (unsigned long long)p.a,
                      (unsigned long long)p.b);
        }
        return;
    }
    deleteEntity(p);
}
static double g_showUntil = 0;
static Ped g_standIn;  // the hidden stand-in holding control during a rebuild (or left holding it when one failed)
// A rebuilt story character the game moved off your spot again after the check: put back for a few more seconds (tick).
struct PlaceAgain { Ped p; Vector3 pos; float h; double until; };
static PlaceAgain g_placeAgain{};
static int g_changing = 0;  // a change or restore is running on the worker fiber (it waits); nested ones count
struct Changing { Changing() { ++g_changing; } ~Changing() { --g_changing; } };  // keep the new ped visible for a moment (the game may re-hide it once)

// Story character of a persistent-character hash (spawning it if the game parked it).
static Ped storyPed(uint32_t hash) {
    if (!hash) return Ped{};
    Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(hash);
    if (!pc.valid() || !PERSCHAR::_IS_PERSISTENT_CHARACTER_VALID(pc)) return Ped{};
    Ped ped = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
    if (exists(ped)) return ped;
    PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
    for (int i = 0; i < 60; ++i) {
        ped = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
        if (exists(ped)) return ped;
        WAIT(50);
    }
    return Ped{};
}

// The view held still (0.11.0): while the story character you play is built afresh, control goes to a hidden stand-in and
// then to the new ped, which the game spawns wherever it keeps that character (a pond, a safe house) before it's moved
// back to you; the gameplay camera followed it there and back ("it teleports me into a small pond"). A script camera
// where the gameplay camera is, rendered meanwhile, keeps the picture where you are. The camera type is the one Freecam
// found renders (freecam_cam_hash in settings.ini), else DEFAULT_SCRIPTED_CAMERA (the type that renders in 1.0.2.1).
// Nothing when Freecam is on.
struct ViewHold {
    int cam = -1;
    Vector3 at{};
    ViewHold() {
        if (freecam::active()) { util::log("view hold: Freecam is on: its camera stays"); return; }
        if (!nativeOk(0x15B993B9A8320786ull)) { util::log("view hold: no CREATE_CAMERA in this build: the view follows the rebuild"); return; }
        util::Ini ini;
        ini.load(util::dataDir() + L"settings.ini");
        uint32_t h = uint32_t(strtoul(ini.get("freecam_cam_hash", "0").c_str(), nullptr, 0));
        if (!h) h = util::joaat("DEFAULT_SCRIPTED_CAMERA");
        at = CAM::GET_GAMEPLAY_CAM_COORD();
        const Vector3 rot = CAM::GET_GAMEPLAY_CAM_ROT(2);
        const float fov = CAM::GET_GAMEPLAY_CAM_FOV();
        cam = CAM::CREATE_CAMERA(h, FALSE);
        if (cam < 0) { util::log("view hold: camera type 0x%08X wasn't made", h); return; }
        CAM::SET_CAM_COORD(cam, at, FALSE);
        CAM::SET_CAM_ROT(cam, rot, 2, FALSE);
        if (fov > 1.f) CAM::SET_CAM_FOV(cam, fov);
        CAM::SET_CAM_ACTIVE(cam, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        util::log("view hold: camera 0x%08X (handle %d) holds the view at %.1f %.1f %.1f", h, cam, at.x, at.y, at.z);
    }
    // After a change of the ped you control: the game can hand the picture back to its gameplay camera; taken again.
    void keep(const char* when) {
        if (cam < 0) return;
        const bool was = CAM::IS_CAM_RENDERING(cam);
        CAM::SET_CAM_ACTIVE(cam, TRUE);
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        if (!was) util::log("view hold: the game's camera came back %s: the held view taken again", when);
    }
    ~ViewHold() {
        if (cam < 0) return;
        CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
        CAM::SET_CAM_ACTIVE(cam, FALSE);
        CAM::DESTROY_CAM(cam, FALSE);
    }
};

// The wardrobe equip native updates worn flags and stops there: this build has no component native,
// and a story outfit (the prison jumpsuit, for example) keeps the old mesh. Spawning the persistent
// character again is what makes the game build the ped from the wardrobe.
bool rebuildStoryCharacter(uint32_t hash) {
    if (!hash) return false;
    Changing busy;
    loadOriginal();
    Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(hash);
    if (!pc.valid() || !PERSCHAR::_IS_PERSISTENT_CHARACTER_VALID(pc)) return false;
    Ped old = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
    const bool existed = exists(old);
    const bool playing = existed && me() == old;
    const bool hidden = transformed() && existed && old == g_original;
    Ped cur = me();
    const Vector3 pos = coords(playing ? cur : (existed ? old : cur));
    const float h = heading(playing ? cur : (existed ? old : cur));
    const Vehicle veh = playing ? PED::GET_VEHICLE_PED_IS_USING(cur, FALSE) : Vehicle{};
    const int seat = playing ? seatOf(cur, veh) : -2;
    if (playing && ENTITY::IS_ENTITY_DEAD(cur)) {  // the game's death flow owns the character now: never despawned under it
        util::log("wardrobe rebuild: 0x%08X is dead: not built afresh now", hash);
        return false;
    }
    const int hp = playing ? ENTITY::GET_ENTITY_HEALTH(cur) : 0;
    const uint64_t model = playing ? modelOf(cur) : 0;

    Ped temp;
    std::unique_ptr<ViewHold> view;  // the picture stays where you are until you're back on your spot
    if (playing) view.reset(new ViewHold());
    if (playing) {
        // Hold the model until the stand-in exists. Releasing it first lets the game unload it.
        if (model && !loadModel(model, 8000)) util::log("wardrobe rebuild: model didn't report loaded");
        QuietSpawn quiet;
        const bool made = model && createPed(model, vec(pos.x, pos.y, pos.z + 0.5f), h, &temp);
        if (model) releaseModel(model);
        if (!made) return false;
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(temp, TRUE, TRUE);
        hide(temp, true);  // the stand-in holds control (and the camera) where you are; it isn't you, so nobody sees it
        if (!takeControl(temp)) {
            WAIT(500);  // a switch that lands late: never delete the ped that's about to be you
            if (me() != temp) {
                util::log("wardrobe rebuild: control didn't go to the stand-in: nothing changed");
                deleteEntity(temp);
                return false;
            }
        }
        g_standIn = temp;
    }
    // A failure below leaves you in the stand-in (a copy of the lead's body, not the lead): shown and on your spot, and
    // marked as away from your story character, so Restore Original Character brings the lead back (now or after a restart).
    auto strandedInStandIn = [&](const char* why) {
        hide(temp, false);
        placeLike(temp, pos, h, veh, seat);
        g_originalChar = hash;
        g_away = true;
        saveOriginal();
        util::log("wardrobe rebuild: %s: you're in a stand-in of 0x%08X; Restore Original Character brings them back", why, hash);
        util::notify(i18n::tr("The game didn't hand the character back: press Model Changer > Restore Original Character").c_str());
    };

    vh::invoke<void>(0x093C2D7884DFB077ull, pc);  // _FORCE_DESPAWN_PERSCHAR
    bool cleared = false;
    for (int i = 0; i < 40; ++i) {
        Ped still = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
        if (!exists(still)) { cleared = true; break; }
        WAIT(50);
    }
    if (!cleared) {
        util::log("wardrobe rebuild: despawn didn't drop 0x%08X", hash);
        if (playing) {
            if (exists(old) && takeControl(old)) {
                deleteEntity(temp);
                g_standIn = Ped{};
            } else {
                strandedInStandIn("the old character couldn't be taken back");
            }
        }
        return false;
    }
    PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
    Ped np;
    for (int i = 0; i < 120; ++i) {  // up to 6 s, asked again every 2 s
        np = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
        if (exists(np)) break;
        if (i % 40 == 39) PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
        WAIT(50);
    }
    if (!exists(np)) {
        util::log("wardrobe rebuild: story character 0x%08X did not respawn", hash);
        if (playing && temp.valid()) strandedInStandIn("the character didn't come back");
        return false;
    }
    if (playing) {
        // Control first, then the move: a story character the game spawned stays where the game keeps it (from chapter
        // 2 on, the safe house) when it's moved before the player takes it over (in game, 2026-12-07).
        // Where the game put them (a pond, the safe house): moved to your spot while still hidden, so the takeover doesn't
        // show it; and moved again after the takeover (from chapter 2 on the game puts them back where it keeps them
        // when they're moved before), then checked until they stay.
        const float away = dist(coords(np), pos);
        const bool hidNew = away > 3.f;  // hide() also freezes it and takes its collision: undone below, never just shown
        if (hidNew) {
            hide(np, true);
            teleport(np, pos);
            ENTITY::SET_ENTITY_HEADING(np, h);
        }
        if (view) view->keep("before the takeover");
        if (!takeControl(np)) {
            if (hidNew) hide(np, false);
            show(np);
            util::log("wardrobe rebuild: control didn't return to 0x%08X", hash);
            strandedInStandIn("control didn't go to the new character");
            return false;
        }
        if (view) view->keep("at the takeover");
        placeLike(np, pos, h, veh, seat);
        bool stayed = false;
        int good = 0;
        for (int i = 0; i < 30 && !stayed; ++i) {  // up to 1.5 s: on your spot (or in your seat) three checks running
            WAIT(50);
            if (view) view->keep("while they were moved back");
            const bool there = seat >= -1 && exists(veh) ? PED::GET_VEHICLE_PED_IS_USING(np, FALSE) == veh : dist(coords(np), pos) < 3.f;
            if (!there) placeLike(np, pos, h, veh, seat);
            good = there ? good + 1 : 0;
            stayed = good >= 3;
        }
        if (hidNew) hide(np, false);  // visible, collision back, not frozen
        show(np);
        util::log("wardrobe rebuild: the game spawned 0x%08X %.0f m from you; %s", hash, away,
                  stayed ? "back on your spot" : "NOT back on your spot (moved again later by the check)");
        if (!stayed) g_placeAgain = {np, pos, h, util::now() + 3.0};
        if (hp > 0) ENTITY::SET_ENTITY_HEALTH(np, std::min(hp, ENTITY::GET_ENTITY_MAX_HEALTH(np, FALSE)), Entity{}, FALSE, FALSE);
        deleteEntity(temp);
        g_standIn = Ped{};
        g_showUntil = util::now() + 2.0;
    } else if (hidden) {
        g_original = np;
        saveOriginal();
        hide(np, true);
    } else if (existed) {
        show(np);
        teleport(np, pos);
        ENTITY::SET_ENTITY_HEADING(np, h);
    } else {
        show(np);
    }
    for (int i = 0; i < 40; ++i) {  // IS_PED_READY_TO_RENDER: the mesh has finished building
        if (vh::invoke<BOOL>(0x273014C35F437051ull, np)) break;
        WAIT(50);
    }
    return true;
}

uint32_t originalCharacter() {
    loadOriginal();
    return g_originalChar;
}

Ped basePed() {
    loadOriginal();
    if (g_original.valid() && exists(g_original) && me() != g_original) return g_original;
    return me();
}

bool playingAsNpc() {
    return transformed() && g_borrowedNpc;
}

// Why control can't move between your character and an NPC now (nullptr: it can). Only natives whose meaning is known
// for this build: woxa99's version also asked three unnamed ones (a mission and a cutscene check, by guess); a wrong
// guess would refuse the switch in free roam, so they're left out, as for the Model Changer, which has no such check.
const char* npcSwitchBlocked() {
    if (!exists(me()) || ENTITY::IS_ENTITY_DEAD(me())) return "No player character to switch from";
    if (STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) return "Wait for the character switch to finish";
    if (CAM::IS_SCREEN_FADED_OUT()) return "Wait for the loading screen to finish";
    if (PED::IS_PED_IN_ANY_VEHICLE(me(), FALSE, FALSE, FALSE)) return "Get out of the vehicle first";
    return nullptr;
}

// The character swap (0.11.0, Wear Their Look's Match Body): control moves from Jason to Lucia or back through the same
// switch core the game's own swap ends in (CPlayerSwitchMgr::ChangePlayerToPed; VISE's notes on 1.0.2.1 list three ways
// into it: this native, _CHANGE_PLAYER_PERSCHAR_ASYNC and the game's async persistent-character change), with the
// arguments VISE's protagonist switcher uses (0, ped, false, false, false). Kerosene's model changer moved control into
// Lucia this way in game (2026-12-02). Only between the two leads, never into a model: the story keeps both, and the one
// you leave becomes your partner again. No switch scene plays: it's a body swap where you stand.
// What it doesn't ask: the unnamed native scripthook-vi calls _IS_OTHER_PROTAGONIST_AVAILABLE. Its name is a guess, and
// in game it said no with Jason unlocked and in free roam (2026-12-11), so it's only logged. VISE's switcher doesn't ask
// it either. A lead the game hasn't put in the world is brought in the way Story Characters > Spawn does (their
// persistent character, spawned), as VISE's async path would. Refused (why) only in a vehicle, a loading screen or a
// switch, or when the game won't give the lead. Worker fiber.
namespace {
constexpr uint64_t kReadyForSwitch = 0x317FC19343F91A7Bull;  // PLAYER::_IS_PROTAGONIST_PED_READY_FOR_SWITCH (Ped) -> BOOL
constexpr uint64_t kOtherAvailable = 0x11826210DD9800F0ull;  // scripthook-vi: _IS_OTHER_PROTAGONIST_AVAILABLE () -> BOOL (logged only)
constexpr uint32_t kLeadJason = 0x072B3FF4u, kLeadLucia = 0xD058819Fu;  // joaat("player_jason"), joaat("player_lucia")
Ped leadPed(uint32_t pers) { return PERSCHAR::_GET_PERSCHAR_PED_INDEX(PERSCHAR::VI_GET_PERSISTENT_CHARACTER(pers)); }
}  // namespace

int lead() {
    const Ped m = me();
    if (!exists(m)) return -1;
    if (leadPed(kLeadJason) == m) return 1;
    if (leadPed(kLeadLucia) == m) return 0;
    return -1;
}

bool switchLead(bool toJason, std::string* why) {
    const std::string name = toJason ? "Jason" : "Lucia";
    const uint32_t pers = toJason ? kLeadJason : kLeadLucia;
    auto fail = [&](const std::string& w) {
        util::log("lead switch to %s: %s", name.c_str(), w.c_str());
        if (why) *why = w;
        return false;
    };
    const int now = lead();
    if (now == (toJason ? 1 : 0)) return true;
    if (now < 0) return fail(i18n::tr("you aren't Jason or Lucia right now"));
    if (const char* b = npcSwitchBlocked()) return fail(i18n::tr(b));  // a vehicle, a loading screen, a switch

    Ped target = leadPed(pers);
    bool brought = false;
    if (!exists(target) || ENTITY::IS_ENTITY_DEAD(target)) {
        target = storyPed(pers);  // the game parked them: spawned from their persistent character
        brought = exists(target);
        for (int i = 0; i < 40 && brought && !PED::IS_PED_READY_TO_RENDER(target); ++i) WAIT(50);
    }
    if (!exists(target)) return fail(util::fmt(i18n::tr("the game wouldn't bring %s into the world right now").c_str(), name.c_str()));
    if (ENTITY::IS_ENTITY_DEAD(target)) return fail(util::fmt(i18n::tr("%s is down right now").c_str(), name.c_str()));
    util::log("lead switch to %s: in the world %s, visible %d, in a vehicle %d, other-protagonist native %d", name.c_str(),
              brought ? "(brought in)" : "already", ENTITY::IS_ENTITY_VISIBLE(target) ? 1 : 0,
              PED::IS_PED_IN_ANY_VEHICLE(target, FALSE, FALSE, FALSE) ? 1 : 0, vh::invoke<BOOL>(kOtherAvailable) ? 1 : 0);

    // A body swap, not the game's switch scene: no character-wheel camera, no sky cam, no fade. The other lead is put
    // beside you (from wherever they are: a safe house, a car somewhere), control moves into them, and then you're put on
    // the exact spot and heading you had, with the one you left stepping aside: you change body where you stand.
    const Ped from = me();
    const Vector3 spot = ENTITY::GET_ENTITY_COORDS(from, TRUE);
    const float heading = ENTITY::GET_ENTITY_HEADING(from);
    ENTITY::FREEZE_ENTITY_POSITION(target, FALSE);
    ENTITY::SET_ENTITY_COLLISION(target, TRUE, TRUE, FALSE);
    if (!ENTITY::IS_ENTITY_VISIBLE(target)) ENTITY::SET_ENTITY_VISIBLE(target, TRUE);
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(target, FALSE, FALSE);  // out of whatever the game had them doing (a car too)
    teleport(target, offset(from, 1.5f, 0.f, 0.f));
    ENTITY::SET_ENTITY_HEADING(target, heading);
    WAIT(300);  // never the same frame as the switch (VISE: moving a ped then crashed the game a frame later)
    bool ready = false;
    for (int i = 0; i < 40 && !(ready = vh::invoke<BOOL>(kReadyForSwitch, target) != FALSE); ++i) WAIT(50);
    if (!ready) util::log("lead switch to %s: the game's ready check still says no after 2 s; switching anyway (VISE does)", name.c_str());

    vh::invoke<uint64_t>(kChangePlayerPed, player(), target, FALSE, FALSE, FALSE);
    bool moved = false;
    for (int i = 0; i < 40 && !(moved = me() == target); ++i) WAIT(50);
    if (!moved) return fail(util::fmt(i18n::tr("the game didn't switch to %s").c_str(), name.c_str()));
    WAIT(150);  // a few frames after the switch, then trade places
    if (exists(from)) teleport(from, offset(from, -3.0f, 0.f, 0.f));  // the one you left: a step to your other side
    teleport(target, spot);
    ENTITY::SET_ENTITY_HEADING(target, heading);
    if (exists(from)) ENTITY::SET_ENTITY_HEADING(from, heading);
    for (int i = 0; i < 60 && (STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS() || CAM::IS_SCREEN_FADED_OUT()); ++i) WAIT(50);
    WAIT(300);  // the game settles the new player (camera, inventory, partner) before a look goes on
    util::log("lead switch: now %s (character 0x%08X)%s", name.c_str(), uint32_t(PLAYER::VI_GET_PLAYER_CHARACTER_HASH(0)),
              brought ? ", brought into the world for it" : "");
    if (brought)
        util::notify(i18n::tr("%s wasn't out in the world, so Kerosene brought them in for the swap. If this part of the story "
                              "is the other one's, swap back before starting a mission or saving").c_str(), name.c_str());
    return true;
}

// Why `p` can't be played as (nullptr: it can). Your own character, the game's persistent story characters (taking
// Lucia while you're Jason would hand the story a ped it doesn't expect), your bodyguards, the dead, animals (Spawner >
// Ped Spawner > Animals has their controls) and anyone in a vehicle (moving them out would leave it driving on).
const char* npcRefused(const Ped& p) {
    if (!isPed(p) || !exists(p)) return "That ped is gone";
    if (p == me() || PED::IS_PED_A_PLAYER(p)) return "That's you";
    loadOriginal();
    if (p == g_original) return "That's your own character: use Restore Original Character";
    if (PED::IS_PED_DEAD_OR_DYING(p, TRUE)) return "That ped is dead";
    if (!PED::IS_PED_HUMAN(p)) return "Animals can't be taken over: become one in Spawner > Ped Spawner > Animals";
    if (bodyguards::isBodyguard(p)) return "That's one of your bodyguards";
    const Entity pc = PERSCHAR::_GET_PERSCHAR_INDEX_FROM_PED_INDEX(p);
    if (pc.valid() && PERSCHAR::VI_GET_PERSCHAR_CHARACTER_HASH(pc)) return "Story characters can't be taken over";
    if (PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) return "That ped is in a vehicle";
    // Only the street's own population (types 1-5, GTA V's random kinds: permanent, parked, patrol, scenario, ambient) or
    // what Kerosene spawned. The rest belongs to a scene the game runs: taking the prison prologue's inmates (type 8) crashed
    // the game seconds later, twice (2026-12-09); 7 is GTA V's mission cast. Copy Nearest NPC becomes a copy of them instead.
    if (!spawnedByKerosene(p)) {
        const uint32_t pop = ENTITY::GET_ENTITY_POPULATION_TYPE(p);
        if (pop < 1 || pop > 5) {
            util::log("play as npc: %llX:%llX refused, population type %u", (unsigned long long)p.a, (unsigned long long)p.b, pop);
            return kNpcInScene;
        }
    }
    return nullptr;
}

static bool playAsNpcImpl(const Ped& p);
bool playAsNpc(const Ped& p) {
    const uint64_t before = modelOf(me());
    const bool ok = playAsNpcImpl(p);
    const uint64_t after = modelOf(me());
    if (ok && after != before) addons::playerModelChanged(before, after);
    return ok;
}
// Worker fiber (waits). Control moves into `p`, then `p` is moved to where you stood, so the camera stays put (woxa99's
// way): onto your spot, which is free (your story character is hidden without collision, as for a model change, and a
// model copy you were is deleted), or 1.5 m beside it when you were an NPC, which stays in the world (releaseBorrowed).
static bool playAsNpcImpl(const Ped& p) {
    Changing busy;
    loadOriginal();
    const Ped cur = me();
    if (!exists(cur) || npcRefused(p)) return false;
    const bool wasBorrowed = g_borrowedNpc;
    const Vector3 pos = wasBorrowed ? offset(cur, 1.5f, 0.f, 0.f) : coords(cur);
    const float h = heading(cur);
    util::log("play as npc: taking %llX:%llX (model 0x%016llX, population type %u)", (unsigned long long)p.a,
              (unsigned long long)p.b, (unsigned long long)modelOf(p), unsigned(ENTITY::GET_ENTITY_POPULATION_TYPE(p)));
    const bool first = rememberOriginal(cur);
    const asplayer::Snapshot you = asplayer::capture(cur);  // read before control moves (0.11.0: fight as them)
    asplayer::keepOwn(p);
    if (!takeControl(p, FALSE)) {
        util::log("play as npc: control didn't move to %llX:%llX", (unsigned long long)p.a, (unsigned long long)p.b);
        if (first) clearOriginal();
        return false;
    }
    leaveBody(cur, wasBorrowed);  // hidden (your story character), back to the world (an NPC) or deleted (a model copy)
    g_borrowedNpc = true;
    g_away = true;
    noteBecame(modelOf(p));
    saveOriginal();
    teleport(p, pos);
    ENTITY::SET_ENTITY_HEADING(p, h);
    show(p);
    g_showUntil = util::now() + 2.0;
    asplayer::apply(p, you, true, animals::controlling());
    util::log("play as npc: now %llX:%llX (model 0x%016llX), story character 0x%08X kept hidden", (unsigned long long)p.a,
              (unsigned long long)p.b, (unsigned long long)modelOf(p), g_originalChar);
    return true;
}

static bool restoreOriginalImpl(std::string* why);
static bool setPlayerModelImpl(uint64_t k);
bool setPlayerModel(uint64_t k) {
    const uint64_t before = modelOf(me());
    const bool ok = setPlayerModelImpl(k);
    const uint64_t after = modelOf(me());
    if (ok && after != before) addons::playerModelChanged(before, after);
    return ok;
}
static bool setPlayerModelImpl(uint64_t k) {
    Changing busy;
    loadOriginal();
    Ped cur = me();
    if (!cur.valid() || !k) return false;
    if (g_original.valid() && exists(g_original) && modelOf(g_original) == k && cur != g_original)
        return restoreOriginalImpl(nullptr);  // "becoming" your own character is just going back to it
    if (g_away && !g_original.valid() && g_originalChar && storyModelMatch(g_originalChar, k) == 1)
        return restoreOriginalImpl(nullptr);  // the same, when your story ped is known only from the game's record
    if (modelOf(cur) == k) return true;
    if (!loadModel(k, 8000)) util::log("model 0x%016llX didn't report loaded; creating anyway", (unsigned long long)k);

    // From a borrowed NPC the new ped goes beside it: the NPC stays where it is, in its seat too.
    const bool wasBorrowed = g_borrowedNpc;
    const Vector3 pos = wasBorrowed ? offset(cur, 1.5f, 0.f, 0.f) : coords(cur);
    const float h = heading(cur);
    const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(cur, FALSE);
    const int seat = seatOf(cur, veh);
    const int hp = ENTITY::GET_ENTITY_HEALTH(cur);

    Ped np;
    // Made a little above you so it doesn't spawn inside your capsule; placed exactly after the switch.
    bool made;
    {
        QuietSpawn quiet;
        made = createPed(k, vec(pos.x, pos.y, pos.z + 0.5f), h, &np);
    }
    releaseModel(k);
    if (!made || !exists(np)) {
        util::log("model change: couldn't create 0x%016llX", (unsigned long long)k);
        return false;
    }
    show(np);
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(np, TRUE, TRUE);

    const bool first = rememberOriginal(cur);
    const asplayer::Snapshot you = asplayer::capture(cur);  // read before control moves (0.11.0: fight as them)
    if (!takeControl(np)) {
        util::log("model change: control didn't move to the new ped");
        deleteEntity(np);
        if (first) clearOriginal();
        return false;
    }
    // Free the spot first: your story character is hidden (collision off), a previous copy is deleted, an NPC you
    // played as stays in the world (in its seat).
    leaveBody(cur, wasBorrowed);
    g_borrowedNpc = false;
    g_away = true;
    noteBecame(k);
    saveOriginal();
    if (wasBorrowed) placeLike(np, pos, h, Vehicle{}, -2);
    else placeLike(np, pos, h, veh, seat);
    show(np);
    if (hp > 0) ENTITY::SET_ENTITY_HEALTH(np, std::max(hp, ENTITY::GET_ENTITY_MAX_HEALTH(np, FALSE)), Entity{}, FALSE, FALSE);
    g_showUntil = util::now() + 2.0;
    asplayer::apply(np, you, false, animals::controlling());
    util::log("model change: now 0x%016llX (%llX:%llX), story character 0x%08X kept hidden", (unsigned long long)k,
              (unsigned long long)np.a, (unsigned long long)np.b, g_originalChar);
    return true;
}

// ---- getting back to your story character ---------------------------------------------------------
static bool settled(int maxMs) {  // waits for a loading screen or a switch to end
    for (int t = 0; t < maxMs && (CAM::IS_SCREEN_FADED_OUT() || STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()); t += 100) WAIT(100);
    return !CAM::IS_SCREEN_FADED_OUT() && !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS();
}
// The characters to try, best first: the one Kerosene moved you off, the one the game says the player is, the lead you
// were last, then Jason and Lucia.
static std::vector<uint32_t> storyCandidates(const Ped& cur) {
    std::vector<uint32_t> out;
    auto add = [&](uint32_t h) {
        if (h && std::find(out.begin(), out.end(), h) == out.end()) out.push_back(h);
    };
    add(g_originalChar);
    const uint32_t playerChar = uint32_t(PLAYER::VI_GET_PLAYER_CHARACTER_HASH(0));
    if (playerChar == kJason || playerChar == kLucia) add(playerChar);
    const int l = leadOf(cur);
    if (l >= 0) add(l ? kJason : kLucia);
    add(kJason);
    add(kLucia);
    return out;
}
// The story character's ped, alive and in the world: revived when it's down, spawned when it's parked, and despawned and
// spawned again when the game won't hand it out. Worker fiber (waits).
static Ped bringStoryPed(uint32_t hash) {
    const Entity pc = persRecord(hash);
    if (!pc.valid() || !PERSCHAR::_IS_PERSISTENT_CHARACTER_VALID(pc)) {
        util::log("restore: no persistent record for 0x%08X", hash);
        return Ped{};
    }
    if (PERSCHAR::_IS_PERSISTENT_CHARACTER_DEAD(pc)) {
        util::log("restore: 0x%08X is down: reviving", hash);
        PERSCHAR::_REVIVE_PERSCHAR(pc);
        WAIT(200);
    }
    auto ready = [&](int waitMs) {
        for (int t = 0;; t += 50) {
            const Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
            if (exists(p) && !ENTITY::IS_ENTITY_DEAD(p)) return p;
            if (t >= waitMs) return Ped{};
            WAIT(50);
        }
    };
    Ped p = ready(0);
    if (exists(p)) return p;
    util::log("restore: 0x%08X isn't in the world: spawning it", hash);
    PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
    if (exists(p = ready(5000))) return p;
    util::log("restore: 0x%08X didn't spawn: despawning and spawning it again", hash);
    PERSCHAR::_FORCE_DESPAWN_PERSCHAR(pc);
    for (int i = 0; i < 40 && exists(Ped(PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc))); ++i) WAIT(50);
    PERSCHAR::_FORCE_SPAWN_PERSCHAR(pc);
    if (exists(p = ready(6000))) return p;
    util::log("restore: the game won't bring 0x%08X into the world", hash);
    return Ped{};
}
static void wake(const Ped& p) {  // a story ped Kerosene (or an earlier run of it) kept hidden, frozen and invincible
    ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
    ENTITY::SET_ENTITY_COLLISION(p, TRUE, TRUE, FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
    ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
}
// Control has moved home from `cur`: an NPC you took over goes back to the world, another story character (the other
// lead) stays in it, awake, a step aside, and a model copy is deleted.
static void leaveForHome(const Ped& cur, bool borrowed, const Ped& home) {
    if (!exists(cur) || cur == me() || cur == home) return;
    if (borrowed) return releaseBorrowed(cur);
    if (charOf(cur)) {
        wake(cur);
        teleport(cur, offset(home, -1.5f, 0.f, 0.f));
        return;
    }
    noteBecame(modelOf(cur));  // a body that was never a lead's own
    Ped copy = cur;
    deleteEntity(copy);
}
// You're in story character `hash`'s ped now. If the game builds it in another body (a save made while you were a model),
// it's built again from its persistent record, which is what the story uses.
// `unsure`: no body is known for them yet and Kerosene had moved you off them: rebuilt too (harmless when it is theirs:
// the Wardrobe rebuilds Jason and Lucia the same way).
static void fixBody(uint32_t hash, bool unsure = false) {
    if (!hash) return;
    const uint64_t m = modelOf(me());
    const int match = storyModelMatch(hash, m);
    if (match == 1 || (match < 0 && !unsure)) return;
    util::log("restore: 0x%08X is in %s body (0x%016llX): rebuilding them from their record", hash,
              match == 0 ? "a body that isn't theirs" : "a body not checked yet", (unsigned long long)m);
    if (!rebuildStoryCharacter(hash)) return util::log("restore: rebuilding 0x%08X failed", hash);
    if (modelOf(me()) != m) noteBecame(m);  // the record built them in another body: the old one wasn't theirs
    util::log("restore: rebuilt 0x%08X: body 0x%016llX%s", hash, (unsigned long long)modelOf(me()),
              storyModelMatch(hash, modelOf(me())) == 0 ? " (still not theirs)" : "");
}
static bool backHome(uint32_t hash, const char* how) {
    show(me());
    g_showUntil = util::now() + 2.0;
    clearOriginal();
    util::log("restore: you're story character 0x%08X again (%s), model 0x%016llX", hash, how, (unsigned long long)modelOf(me()));
    return true;
}

// The way back that doesn't need anything from this run: the story character from the game's own records. Worker fiber.
static bool recoverStory(std::string* why) {
    const Ped cur = me();
    const bool unsure = awayCheck() == 2;
    const bool wasBorrowed = g_borrowedNpc;
    const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(cur, FALSE);
    const int seat = seatOf(cur, veh);
    const Vector3 pos = wasBorrowed || seat >= -1 ? offset(cur, 1.5f, 0.f, 0.f) : coords(cur);
    const float h = heading(cur);
    const std::vector<uint32_t> tries = storyCandidates(cur);
    util::log("restore: from %llX:%llX (model 0x%016llX, story character 0x%08X, player character 0x%08X), %zu to try",
              (unsigned long long)cur.a, (unsigned long long)cur.b, (unsigned long long)modelOf(cur), charOf(cur),
              uint32_t(PLAYER::VI_GET_PLAYER_CHARACTER_HASH(0)), tries.size());
    for (uint32_t hash : tries) {
        if (exists(cur) && charOf(cur) == hash) {
            // The game has this story character in the ped you control: you're them, maybe in a model's body.
            fixBody(hash, unsure || g_away);
            return backHome(hash, "rebuilt in place");
        }
        Ped target = bringStoryPed(hash);
        if (!exists(target)) continue;
        if (target == me()) { fixBody(hash, unsure || g_away); return backHome(hash, "rebuilt in place"); }
        wake(target);
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(target, FALSE, FALSE);  // out of whatever the game had them doing (a car too)
        teleport(target, pos);
        ENTITY::SET_ENTITY_HEADING(target, h);
        WAIT(300);  // never the same frame as the switch
        for (int i = 0; i < 20 && !vh::invoke<BOOL>(0x317FC19343F91A7Bull, target); ++i) WAIT(50);  // ready for a switch
        bool moved = takeControl(target, TRUE);
        if (!moved) {
            util::log("restore: control didn't move to 0x%08X with a fresh switch: trying the lead swap's way", hash);
            moved = takeControl(target, FALSE);
        }
        if (!moved) {
            util::log("restore: control won't move to 0x%08X", hash);
            continue;
        }
        leaveForHome(cur, wasBorrowed, target);
        if (!wasBorrowed && seat >= -1 && !exists(cur)) placeLike(target, pos, h, veh, seat);
        else { teleport(target, wasBorrowed ? pos : coords(target)); ENTITY::SET_ENTITY_HEADING(target, h); }
        fixBody(hash);
        if (hash != tries.front())
            util::notify(i18n::tr("Your own story character wouldn't come back, so you're %s").c_str(),
                         hash == kJason ? "Jason" : hash == kLucia ? "Lucia" : util::fmt("0x%08X", hash).c_str());
        return backHome(hash, "from the game's record");
    }
    if (why) *why = i18n::tr("the game wouldn't hand out Jason or Lucia right now: try again outside a mission or loading screen");
    return false;
}

bool restoreOriginal(std::string* why) {
    const uint64_t before = modelOf(me());
    const bool ok = restoreOriginalImpl(why);
    const uint64_t after = modelOf(me());
    if (ok && after != before) addons::playerModelChanged(before, after);
    return ok;
}
// Worker fiber (waits). First the story ped this run kept hidden (instant, the way it always worked); whatever stands in
// its way (it's gone, it's another ped now, control won't move), the game's own record of the character (recoverStory).
static bool restoreOriginalImpl(std::string* why) {
    Changing busy;
    loadOriginal();
    for (int i = 0; i < 100 && !exists(me()); ++i) WAIT(100);  // a restart's first frames
    if (!settled(15000)) util::log("restore: still a loading screen or a switch after 15 s; trying anyway");
    Ped cur = me();
    if (!exists(cur)) {
        if (why) *why = i18n::tr("there's no player in the world yet");
        return false;
    }
    if (g_original.valid() && cur == g_original) {
        hide(g_original, false);
        fixBody(g_originalChar);
        return backHome(g_originalChar, "already in it");
    }
    const uint32_t c = g_original.valid() ? charOf(g_original) : 0;
    if (g_original.valid() && exists(g_original) && !ENTITY::IS_ENTITY_DEAD(g_original) && (!g_originalChar || !c || c == g_originalChar)) {
        // From a borrowed NPC you come back beside it (it stays in the world, in its seat if it has one); from a model
        // copy, where it is, and into its seat once the copy is gone.
        const bool wasBorrowed = g_borrowedNpc;
        const Vector3 pos = wasBorrowed ? offset(cur, 1.5f, 0.f, 0.f) : coords(cur);
        const float h = heading(cur);
        const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(cur, FALSE);
        const int seat = seatOf(cur, veh);
        const Ped orig = g_original;
        hide(orig, false);
        teleport(orig, pos);
        ENTITY::SET_ENTITY_HEADING(orig, h);
        // Keep orig's own outfit and equipment when it already existed in the world (fresh=FALSE).
        if (takeControl(orig, FALSE)) {
            leaveForHome(cur, wasBorrowed, orig);
            if (!wasBorrowed && seat >= -1 && !exists(cur)) placeLike(orig, pos, h, veh, seat);
            show(orig);
            const uint32_t hash = g_originalChar ? g_originalChar : charOf(orig);
            fixBody(hash, true);  // normally its body is known from when you left it, and this does nothing
            bodyshape::invalidate();
            return backHome(hash, "the ped kept hidden");
        }
        // The ped is there and yours, and the game won't switch now (a phone, a scene, a mission start): the record would
        // hand out the same ped, so this is said and tried again on the next press, not escalated.
        util::log("restore: the game didn't switch to your story ped %llX:%llX right now", (unsigned long long)orig.a,
                  (unsigned long long)orig.b);
        hide(orig, true);
        if (why) *why = i18n::tr("the game didn't hand control back");
        return false;
    } else if (g_original.valid()) {
        util::log("restore: the hidden story ped %llX:%llX is gone or isn't yours any more: asking the game's record",
                  (unsigned long long)g_original.a, (unsigned long long)g_original.b);
    }
    g_original = Ped{};
    if (recoverStory(why)) {
        bodyshape::invalidate();
        return true;
    }
    // Nothing worked this time: keep what's known (the character you left), so the next press tries again.
    g_away = true;
    saveOriginal();
    return false;
}

bool transformed() {
    loadOriginal();
    if (g_original.valid() && me() != g_original) return true;
    return awayCheck() == 1;
}

bool restorable() {
    loadOriginal();
    if (transformed() || awayCheck() == 2) return true;
    // Nothing remembered (state.ini deleted, or from an older build), and you aren't Jason or Lucia in a body Kerosene
    // knows as theirs: still worth a try, but only on what's known, never on a guess. The ped is in a model Kerosene put
    // you in, or the leads' own bodies are known and this isn't one of them. (Without either, "not a lead" can be a
    // story ped the records don't name, and moving control off it would be the wrong thing.)
    const Ped m = me();
    if (g_standIn.valid() && m == g_standIn) return true;  // a rebuild that failed left you in its stand-in
    if (!exists(m) || CAM::IS_SCREEN_FADED_OUT() || !leadsKnown() || leadOf(m) >= 0 || animals::controlling()) return false;
    const uint64_t model = modelOf(m);
    if (becameModel(model)) return true;
    bool known = false;
    for (const auto& sm : g_storyModels) {
        if (sm.second == model) return false;  // a lead's own body
        known = true;
    }
    return known;
}

// Every frame (UI fiber): keep the new ped visible right after a change, keep your hidden story character
// next to you, and bring it back if the borrowed ped dies (the story's death flow expects a story ped). Also learns the
// body each lead has while you play them, and notices when you're back in your story character by any other way.
void transformTick(double now) {
    static double nextFollow = 0, deadSince = 0, nextLearn = 0, nextCheck = 0;
    loadOriginal();
    if (g_changing) return;
    Ped p = me();
    if (!p.valid()) return;
    if (g_placeAgain.p.valid()) {  // a rebuilt lead the game moved off your spot: back on it (a few seconds)
        if (now > g_placeAgain.until || p != g_placeAgain.p || exists(PED::GET_VEHICLE_PED_IS_USING(p, FALSE))) g_placeAgain = {};
        else if (dist(coords(p), g_placeAgain.pos) > 3.f) {
            util::log("wardrobe rebuild: the game moved you off your spot again: put back");
            teleport(p, g_placeAgain.pos);
            ENTITY::SET_ENTITY_HEADING(p, g_placeAgain.h);
        }
    }
    if (!g_away) {
        if (now >= nextLearn) {  // learn the leads' bodies while you're one of them, untouched by Kerosene
            nextLearn = now + 2.0;
            if (exists(p) && !CAM::IS_SCREEN_FADED_OUT() && !STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) {
                const int l = leadOf(p);
                if (l >= 0) noteStoryModel(l ? kJason : kLucia, modelOf(p));
            }
        }
        return;
    }
    if (g_original.valid() && p == g_original) {  // control came back some other way (a cutscene, the game's own switch)
        hide(g_original, false);
        clearOriginal();
        return;
    }
    if (g_original.valid() && now >= nextCheck) {  // the hidden story ped: still there, and still yours?
        nextCheck = now + 1.0;
        const uint32_t c = exists(g_original) ? charOf(g_original) : 0;
        if (!exists(g_original) || (c && g_originalChar && c != g_originalChar)) {
            util::log("restore state: the hidden story ped %llX:%llX is %s; the game's record of 0x%08X is used from now on",
                      (unsigned long long)g_original.a, (unsigned long long)g_original.b,
                      exists(g_original) ? "another ped now" : "gone (a reloaded save, a respawn)", g_originalChar);
            g_original = Ped{};
            saveOriginal();
        }
    }
    if (!g_original.valid()) {  // away since an earlier run, or since the game dropped your story ped
        if (now >= nextCheck) {
            nextCheck = now + 1.0;
            if (awayCheck() == 0 && leadOf(p) >= 0) {
                util::log("restore state: you're story character 0x%08X again", leadOf(p) ? kJason : kLucia);
                clearOriginal();
                return;
            }
        }
    }
    if (now < g_showUntil && !player::state().invisible && !freecam::ghostOn() && !ENTITY::IS_ENTITY_VISIBLE(p))
        show(p);
    if (g_original.valid() && now >= nextFollow && exists(g_original)) {
        nextFollow = now + 1.0;
        Vector3 c = coords(p);
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g_original, vec(c.x, c.y, c.z - 25.f), TRUE, TRUE, FALSE, -1.0f);
        if (ENTITY::IS_ENTITY_VISIBLE(g_original)) hide(g_original, true);
    }
    if (ENTITY::IS_ENTITY_DEAD(p) && transformed()) {
        if (deadSince == 0) deadSince = now;
        if (now - deadSince > 2.5 && !jobs::busy()) {
            deadSince = 0;
            jobs::post("Restoring your character", [] {
                if (restoreOriginal()) util::notify("Your ped died: back to your story character");
            });
        }
    } else {
        deadSince = 0;
    }
}

// ---- deletion -------------------------------------------------------------------------------------
bool deleteEntity(Entity& e) {
    if (!exists(e)) { e = Entity{}; return true; }
    if (e == me()) return false;  // never the player
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    Entity ref = e;  // the DELETE_* natives take the address of a reference and clear it
    if (ENTITY::IS_ENTITY_A_PED(ref)) PED::DELETE_PED(reinterpret_cast<Any>(&ref));
    else if (ENTITY::IS_ENTITY_A_VEHICLE(ref)) VEHICLE::DELETE_VEHICLE(reinterpret_cast<Any>(&ref));
    else ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    if (ENTITY::DOES_ENTITY_EXIST(e)) {
        ref = e;  // second try through the generic native
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    bool gone = !ENTITY::DOES_ENTITY_EXIST(e);
    if (gone) e = Entity{};
    return gone;
}

// ---- creation ---------------------------------------------------------------------------------------
// What Kerosene made, so World's Clear Area can tell it from the game's own mission entities (Kerosene makes its
// spawns mission entities too, so they don't despawn). Pruned of what no longer exists as it grows.
static std::vector<Entity> g_ours;
static void remember(const Entity& e) {
    if (g_ours.size() >= 256)
        g_ours.erase(std::remove_if(g_ours.begin(), g_ours.end(), [](const Entity& o) { return !exists(o); }), g_ours.end());
    if (g_ours.size() < 512) g_ours.push_back(e);
}
bool spawnedByKerosene(const Entity& e) {
    for (const Entity& o : g_ours)
        if (o == e) return true;
    return false;
}

bool createVehicle(uint64_t key, Vector3 pos, float heading, Vehicle* out) {
    std::string why;
    if (!vspawn::vehicle(key, pos, heading, out, &why)) {
        util::log("create vehicle 0x%016llX: %s; trying ViceHook's spawnVehicle", (unsigned long long)key, why.c_str());
        if (!spawnVehicle(key, pos, heading, out) || !out->valid()) return false;
    }
    show(*out);
    remember(*out);
    addons::entitySpawned(KEROSENE_ENTITY_VEHICLE, key, *out);
    return true;
}
// A ped Kerosene only uses for a moment and deletes again (Saved NPCs tries looks on one): addons hear nothing of it.
bool createHelperPed(uint64_t key, Vector3 pos, float heading, Ped* out) {
    QuietSpawn quiet;
    return createPed(key, pos, heading, out);
}

bool createPed(uint64_t key, Vector3 pos, float heading, Ped* out) {
    std::string why;
    // The game's async create leaves new peds invisible until a script shows them.
    if (!vspawn::ped(key, pos, heading, out, &why)) {
        util::log("create ped 0x%016llX: %s; trying ViceHook's spawnPed", (unsigned long long)key, why.c_str());
        if (!spawnPed(key, pos, heading, out) || !out->valid()) return false;
    }
    show(*out);
    remember(*out);
    if (!g_quietSpawns) addons::entitySpawned(KEROSENE_ENTITY_PED, key, *out);
    return true;
}

// ---- ground ---------------------------------------------------------------------------------------
bool groundZ(Vector3 at, float* z) {
    alignas(16) float found[4] = {};
    alignas(16) float normal[4] = {};
    at.z = 1000.f;
    if (!MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(at, reinterpret_cast<Any>(found), reinterpret_cast<Any>(normal)))
        return false;
    *z = found[0];
    return std::isfinite(*z);
}

Entity aimedEntity() {
    Entity target;
    if (!PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(player(), reinterpret_cast<Any>(&target))) return Entity{};
    return target;
}

static Ped g_aimedPed;
static double g_aimedAt = 0;
void trackAim(double now) {
    Entity e = aimedEntity();
    if (isPed(e) && e != me() && !ENTITY::IS_ENTITY_DEAD(e) && !bodyguards::isBodyguard(e)) {
        g_aimedPed = e;
        g_aimedAt = now;
    }
}
Ped recentAimedPed(double maxAge) {
    Entity now = aimedEntity();
    if (isPed(now) && !bodyguards::isBodyguard(now)) return now;
    if (!g_aimedPed.valid() || util::now() - g_aimedAt > maxAge || !exists(g_aimedPed) || ENTITY::IS_ENTITY_DEAD(g_aimedPed)) return Ped{};
    return g_aimedPed;
}

// ---- nearby entities ------------------------------------------------------------------------------------
// GET_PED_NEARBY_PEDS / _VEHICLES don't fill the buffer you pass: they write a pointer to the game's own
// managed array into its first cell. Seen in game 2026-12-02: array object = {type, ?, count, ?, element type,
// then 16-byte entity references from qword 5}. Every reference is still checked with DOES_ENTITY_EXIST.
// If the array isn't there (another build), the scan falls back to GET_CLOSEST_* sampled on a ring.
namespace {
bool readablePtr(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}

template <typename Fill, typename Accept>
bool scanManaged(Fill fill, Accept accept) {
    alignas(16) uint64_t buf[8] = {};
    fill(reinterpret_cast<Any>(buf));
    uint64_t arr = buf[0];
    if (!readablePtr(arr, 0x30)) return false;
    const uint64_t* q = reinterpret_cast<const uint64_t*>(arr);
    uint64_t count = q[2];
    if (count > 512) return false;
    if (count == 0) return true;
    if (!readablePtr(arr + 0x28, size_t(count) * 16)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        Entity e;
        e.a = q[5 + i * 2];
        e.b = q[6 + i * 2];
        if (e.valid()) accept(e);
    }
    return true;
}
}  // namespace

std::vector<Ped> nearbyPeds(float radius, int max) {
    std::vector<Ped> out;
    Ped self = me();
    if (!self.valid()) return out;
    Vector3 c = coords(self);
    auto accept = [&](const Entity& e) {
        if ((int)out.size() >= max || e == self) return false;
        for (const Ped& o : out)
            if (o == e) return false;
        if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_PED(e) || PED::IS_PED_A_PLAYER(e)) return false;
        if (dist(coords(e), c) > radius) return false;
        out.push_back(e);
        return true;
    };
    bool managed = nativeOk(id::GET_PED_NEARBY_PEDS) &&
                   scanManaged([&](Any buf) { PED::GET_PED_NEARBY_PEDS(self, buf, -1); }, accept);
    // Ring sampling only when the game's list can't be read at all. An empty list is an answer, not a failure:
    // the GET_CLOSEST_* natives fault while the world is still loading (GET_CLOSEST_VEHICLE, 2026-12-05).
    if (!managed) {
        // Ring sampling: the closest ped to 9 points around the player.
        const float r = radius * 0.6f;
        for (int i = -1; i < 8 && (int)out.size() < max; ++i) {
            Vector3 p = c;
            if (i >= 0) { p.x += r * std::cos(i * 0.785398f); p.y += r * std::sin(i * 0.785398f); }
            Entity found;
            if (PED::GET_CLOSEST_PED(p, radius * 0.5f, TRUE, TRUE, reinterpret_cast<Any>(&found), FALSE, FALSE, FALSE, FALSE))
                accept(found);
        }
    }
    std::sort(out.begin(), out.end(), [&](const Ped& a, const Ped& b) { return dist(coords(a), c) < dist(coords(b), c); });
    return out;
}

std::vector<Vehicle> nearbyVehicles(float radius, int max) {
    std::vector<Vehicle> out;
    Ped self = me();
    if (!self.valid()) return out;
    Vector3 c = coords(self);
    Vehicle mine = vehicle();
    auto accept = [&](const Entity& e) {
        if ((int)out.size() >= max || e == mine) return false;
        for (const Vehicle& o : out)
            if (o == e) return false;
        if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_VEHICLE(e)) return false;
        if (dist(coords(e), c) > radius) return false;
        out.push_back(e);
        return true;
    };
    bool managed = nativeOk(id::GET_PED_NEARBY_VEHICLES) &&
                   scanManaged([&](Any buf) { PED::GET_PED_NEARBY_VEHICLES(self, buf); }, accept);
    if (!managed) {  // see nearbyPeds: GET_CLOSEST_VEHICLE faulted (0xC0000005) on load, 2026-12-05
        const float r = radius * 0.6f;
        for (int i = -1; i < 8 && (int)out.size() < max; ++i) {
            Vector3 p = c;
            if (i >= 0) { p.x += r * std::cos(i * 0.785398f); p.y += r * std::sin(i * 0.785398f); }
            // 70: the flags ViceMenu passes (tested in game, 2026-11-30).
            accept(VEHICLE::GET_CLOSEST_VEHICLE(p, radius * 0.5f, 0, 70));
        }
    }
    return out;
}

// The game's nearby list of any ped (what its AI knows is around it): the same managed array nearbyPeds reads for
// you. Every ped has one, so starting from yours and reading the lists of the peds found reaches past the
// player's own list (often about 16 entries). No radius here: callers filter by distance.
std::vector<Ped> pedsNear(const Ped& who, int max) {
    std::vector<Ped> out;
    if (!exists(who) || !nativeOk(id::GET_PED_NEARBY_PEDS)) return out;
    Ped self = me();
    scanManaged([&](Any buf) { PED::GET_PED_NEARBY_PEDS(who, buf, -1); }, [&](const Entity& e) {
        if ((int)out.size() >= max || e == self || e == who) return false;
        if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_PED(e) || PED::IS_PED_A_PLAYER(e)) return false;
        out.push_back(e);
        return true;
    });
    return out;
}
std::vector<Vehicle> vehiclesNear(const Ped& who, int max) {
    std::vector<Vehicle> out;
    if (!exists(who) || !nativeOk(id::GET_PED_NEARBY_VEHICLES)) return out;
    Vehicle mine = vehicle();
    scanManaged([&](Any buf) { PED::GET_PED_NEARBY_VEHICLES(who, buf); }, [&](const Entity& e) {
        if ((int)out.size() >= max || e == mine) return false;
        if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_VEHICLE(e)) return false;
        out.push_back(e);
        return true;
    });
    return out;
}
// ---- camera rotation units ---------------------------------------------------------------------------
namespace {
int g_degVotes = 0, g_radVotes = 0;
int g_units = 0;  // 0 unknown (assume degrees, as GTA V), 1 degrees, 2 radians

Vector3 dirFrom(Vector3 rot, bool degrees) {
    const float k = degrees ? 0.01745329252f : 1.0f;
    float px = rot.x * k, yz = rot.z * k;
    return vec(-std::sin(yz) * std::cos(px), std::cos(yz) * std::cos(px), std::sin(px));
}
float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector3 norm(Vector3 v) {
    float l = std::sqrt(dot(v, v));
    return l > 1e-5f ? vec(v.x / l, v.y / l, v.z / l) : vec(0, 1, 0);
}
}  // namespace

bool rotIsDegrees() { return g_units != 2; }

void learnRotationUnits() {
    if (g_units != 0 || !CAM::IS_GAMEPLAY_CAM_RENDERING()) return;
    Ped p = me();
    if (!p.valid()) return;
    Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
    Vector3 rot = CAM::GET_GAMEPLAY_CAM_ROT(2);
    Vector3 tgt = coords(p);
    tgt.z += 0.4f;
    Vector3 d = norm(vec(tgt.x - cam.x, tgt.y - cam.y, tgt.z - cam.z));
    float dd = dot(dirFrom(rot, true), d), dr = dot(dirFrom(rot, false), d);
    if (std::fabs(dd - dr) < 0.4f) return;  // this angle can't tell them apart
    if (dd > 0.8f && dd > dr) ++g_degVotes;
    if (dr > 0.8f && dr > dd) ++g_radVotes;
    if (g_degVotes >= 12 && g_degVotes > g_radVotes * 4) { g_units = 1; util::log("camera rotations are degrees"); }
    if (g_radVotes >= 12 && g_radVotes > g_degVotes * 4) { g_units = 2; util::log("camera rotations are radians"); }
}

Vector3 rotToDir(Vector3 rot) { return dirFrom(rot, rotIsDegrees()); }

// ---- world to screen ---------------------------------------------------------------------------------
bool worldToScreen(Vector3 w, float* sx, float* sy) {
    static bool nativeWorked = false;
    static int nativeFails = 0;
    if (nativeOk(id::GET_SCREEN_COORD_FROM_WORLD) && nativeFails < 600) {
        alignas(16) float x[4] = {}, y[4] = {};
        BOOL on = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(w, reinterpret_cast<Any>(x), reinterpret_cast<Any>(y));
        if (on && x[0] >= 0.f && x[0] <= 1.f && y[0] >= 0.f && y[0] <= 1.f) {
            nativeWorked = true;
            *sx = x[0];
            *sy = y[0];
            return true;
        }
        if (nativeWorked) return false;  // the native works: this point is simply off screen
        ++nativeFails;                   // never worked yet: try our own projection
    }
    // Own projection from the rendered camera (vertical FOV in degrees, as in GTA V).
    Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    float fov = CAM::GET_FINAL_RENDERED_CAM_FOV();
    if (!(fov > 1.f && fov < 170.f)) fov = 50.f;
    const float k = rotIsDegrees() ? 0.01745329252f : 1.0f;
    float yaw = rot.z * k, pitch = rot.x * k;
    Vector3 fwd = vec(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    Vector3 right = vec(std::cos(yaw), std::sin(yaw), 0.f);
    Vector3 up = vec(right.y * fwd.z - right.z * fwd.y, right.z * fwd.x - right.x * fwd.z, right.x * fwd.y - right.y * fwd.x);
    Vector3 d = vec(w.x - cam.x, w.y - cam.y, w.z - cam.z);
    float zf = dot(d, fwd);
    if (zf < 0.2f) return false;
    float th = std::tan(fov * 0.5f * 0.01745329252f);
    float aspect = ui::winAspect();
    float nx = dot(d, right) / (zf * th * aspect), ny = dot(d, up) / (zf * th);
    *sx = 0.5f + nx * 0.5f;
    *sy = 0.5f - ny * 0.5f;
    return *sx >= 0.f && *sx <= 1.f && *sy >= 0.f && *sy <= 1.f;
}

// ---- weapons -------------------------------------------------------------------------------------
// The game's cheat loadouts through the synchronous collection native (ViceMenu, tested in game
// 2026-11-30; ScriptHook VI runs 47 and 50). A collection replaces what the ped carries.
const char* const kWeaponSetNames[] = {"Basic", "Gunslinger", "Heavy", "Stealth"};
const int kWeaponSetCount = 4;
static const char* const kWeaponSets[] = {"LOADOUT_CHEAT_BASIC_WEAPONS", "LOADOUT_CHEAT_GUNSLINGER_WEAPONS",
                                          "LOADOUT_CHEAT_HEAVY_WEAPONS", "LOADOUT_CHEAT_STEALTH_WEAPONS"};
void giveWeaponSet(const Ped& p, int index) {
    if (!exists(p) || index < 0 || index >= kWeaponSetCount) return;
    WEAPON::_GIVE_WEAPON_COLLECTION_TO_PED(p, util::joaat(kWeaponSets[index]), util::joaat("loadout"));
}

}  // namespace game
