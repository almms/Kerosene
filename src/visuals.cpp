// Kerosene - Visuals: ESP for peds and vehicles, waypoint marker, crosshair, radar and an info panel, drawn on
// ViceHook's overlay. On the engine (core.h + engine.h only, no hook code; see ENGINE.md).
//
// Everything is built on calls already proven in game: GET_SCREEN_COORD_FROM_WORLD_COORD (NPC Inspector marker),
// the nearby ped / vehicle scan (World, NPC Inspector), health, position and IS_PED_IN_COMBAT (Bodyguards), the
// waypoint pair (Teleport to Waypoint) and the rendered camera (freecam). The one unverified call is
// IS_PLAYER_FREE_AIMING, behind the crosshair's "Only When Aiming" (EXP).
//
// What gets drawn is chosen, never "everything": each kind has its own switch, category filters, a maximum
// distance and a maximum count (the nearest that pass the filters). The scan runs 4 times a second and spreads
// through the peds' own nearby lists (see discover()); each frame only re-reads positions and projects them.
//
// Recording: ViceHook draws in its own window on top of the game, so a recording of the game's own picture
// (OBS Game Capture) never contains Kerosene. Clean Recording Mode hides it all for display capture as before;
// Hide From Capture (EXP, ui::hideFromCapture) keeps it on your screen and out of captures and screenshots.
// "Show In Clean Mode" keeps the visuals drawn in clean mode (for use together with Hide From Capture).
//
// Minimap blips (Radar > Game Minimap Blips): the same scan also puts the game's own blips on the minimap and pause
// map, one per ped / vehicle, pinned to it so the game moves it (engine::blips; research/map/BLIPS.md). They are
// synced with the scan: made for what newly passes the filters (a few per scan, so turning it on never hitches),
// removed for what leaves, and made again when their look changes. The game removes a pinned blip itself when its
// entity goes. They are game objects, so Hide From Capture can't hide them; Clean Recording Mode removes them.
//
// Settings: settings.ini, keys vis_*.
//
// Translations (0.10.0): ESP, waypoint and info panel labels in the selected language, by xuanwoa (github.com/xuanwoa,
// pull request #15).
#include "core.h"
#include "engine.h"

#include <algorithm>
#include <map>

namespace visuals {
namespace {
namespace ent = engine::entity;
using engine::Handle;
using engine::Vec3;

// ---- palette ----------------------------------------------------------------------------------
const char* const kColourNames[] = {"Theme Accent", "White", "Red", "Orange", "Yellow", "Green", "Cyan", "Blue", "Purple", "Pink", "Grey"};
const uint32_t kColours[] = {0, 0xFFFFFFFF, 0xFF4848FF, 0xFF9A2EFF, 0xFFE14AFF, 0x4CE06AFF, 0x3EE0F0FF, 0x4A90FFFF, 0xA66BFFFF, 0xFF6BC8FF, 0xA0A0A8FF};
constexpr int kColourCount = int(sizeof(kColours) / sizeof(kColours[0]));

// ---- ped categories (from the category in peds.txt) -------------------------------------------
enum PedCat { POLICE, GANG, CIVIL, ANIMAL, STORY, OTHER, GUARD, PEDCAT_COUNT };
const char* const kPedCatNames[] = {"Police", "Gang", "Civilian", "Animal", "Story", "Ped", "Bodyguard"};

// ---- vehicle categories (from vehicles.txt) and box sizes (length, width, height in m) ---------
enum VehCat { CARS, BIKES, AIR, BOATS, EMERGENCY, TRAILERS, VEHCAT_COUNT };
const float kVehDims[VEHCAT_COUNT][3] = {{4.6f, 2.0f, 1.5f}, {2.2f, 0.8f, 1.3f}, {12.f, 11.f, 4.f}, {7.f, 2.6f, 2.2f}, {5.4f, 2.2f, 2.2f}, {9.f, 2.6f, 3.6f}};

// ---- settings (settings.ini, vis_*) -----------------------------------------------------------
struct Settings {
    // Ped ESP
    bool ped = false;
    bool pedCat[PEDCAT_COUNT] = {true, true, true, false, true, true, true};
    bool pedHostileOnly = false, pedDead = false, pedInVehicles = false, pedArrows = true;
    int pedDist = 100, pedMax = 15;
    int pedBox = 2;  // 0 off, 1 full, 2 corners
    bool pedType = true, pedName = false, pedDistance = true, pedHealth = true, pedTracer = false, pedHead = false;
    // Vehicle ESP
    bool veh = false;
    bool vehCat[VEHCAT_COUNT] = {true, true, true, true, true, false};
    int vehDist = 150, vehMax = 10;
    int vehBox = 2;
    bool vehName = true, vehDistance = true, vehHealth = false, vehTracer = false;
    // Waypoint
    bool wp = false, wpDistance = true, wpArrow = true;
    // Crosshair
    bool ch = false, chOutline = true, chAiming = false;
    int chStyle = 2, chSize = 7, chThick = 2, chGap = 3;
    // Radar
    bool radar = false, radarRotate = true, radarPeds = true, radarVehicles = true, radarWaypoint = true;
    int radarPlace = 0, radarSize = 1, radarRange = 1;
    // Game minimap blips: what gets one, and a look (style, icon) for each kind (MmKind)
    bool mm = false, mmPeds = true, mmVehicles = true, mmHostileOnly = false, mmDead = true, mmWrecks = true;
    int mmRange = 1, mmMaxPeds = 20, mmMaxVehs = 12, mmSize = 100;
    struct Look { int style, icon; bool pulse; };
    Look mmLook[9] = {
        {0, 1, false},  // people: Friendly (light blue), person
        {1, 1, false},  // police: Police (dark blue), person
        {2, 1, false},  // hostile: Hostile (dark red), person
        {3, 1, false},  // bodyguards: Companion (teal), person
        {4, 2, false},  // dead: Dead (black), X
        {12, 3, false},  // vehicles: Personal Vehicle (teal), car (by type); grey vanished on the daytime map
        {1, 3, false},  // police vehicles: Police (dark blue), car (by type)
        {2, 3, false},  // hostile vehicles: Enemy (red), car (by type)
        {4, 8, false},  // wrecks: Dead (black), wrecked car
    };
    // Info panel
    bool info = false, infoCoords = true, infoHeading = true, infoSpeed = true, infoTime = true, infoFps = true,
         infoWanted = false, infoCounts = false;
    int infoPlace = 0, infoUnits = 0;
    // Style
    int textSize = 1, thick = 1, opacity = 100, tracerFrom = 0;
    bool outline = true, fade = true;
    int colPed[PEDCAT_COUNT] = {7, 2, 1, 5, 4, 10, 6};  // Blue, Red, White, Green, Yellow, Grey, Cyan
    int colHostile = 3, colVeh = 6, colWaypoint = 0, colCrosshair = 5, colRadar = 0;
    // Recording
    bool hideCapture = false, showInClean = false;
};
Settings S;

const char* const kBoxNames[] = {"Off", "Full Box", "Corners"};
const char* const kTextNames[] = {"Small", "Medium", "Large"};
const float kTextSizes[] = {0.0115f, 0.0135f, 0.0160f};
const char* const kTracerNames[] = {"Bottom", "Centre", "Top"};
const char* const kChStyleNames[] = {"Dot", "Cross", "Cross + Dot", "T-Shape", "Square"};
const char* const kCornerNames[] = {"Top Right", "Bottom Right", "Top Left", "Bottom Left"};
const char* const kRadarSizeNames[] = {"Small", "Medium", "Large"};
const float kRadarSizes[] = {0.16f, 0.21f, 0.27f};
const char* const kRangeNames[] = {"50 m", "100 m", "200 m", "400 m"};
const float kRanges[] = {50.f, 100.f, 200.f, 400.f};
const char* const kInfoPlaceNames[] = {"Top Right", "Bottom Right", "Top Centre", "Bottom Centre"};
const char* const kUnitNames[] = {"mph", "km/h"};

// The game's own blip styles and icons. Names and what each style draws come from the game's
// data/ui/loose/map/data/blip_data.zmt and main_colortable.zmt (research/map/BLIPS.md): a style sets the colour,
// size and default icon; the icon replaces the style's own.
// Not blip_style_cop or blip_style_enemy: their data puts them under the game's own police / threat rules (the
// blip_law category, and timed components that fade them), so Kerosene's cop blips stayed hidden and hostile ones
// flashed up and faded (2026-12-05). Every style listed here was seen drawing in game (lab style grid): Cop
// Persistent is the same dark blue without the rules, Heat Vehicle a dark red that stays. (The unnamed red parent
// of Enemy, 0x6026a382, made blips that exist but never draw, so it isn't offered.) (A free colour isn't offered: _BLIP_OVERRIDE_COLOUR
// only writes to blips that already carry the game's override component, and these don't; see BLIPS.md.)
struct GameName { const char* label; const char* name; };
const GameName kBlipStyles[] = {
    {"Friendly (light blue)", "blip_style_friendly"}, {"Police (dark blue)", "blip_style_cop_persistent"},
    {"Hostile (dark red)", "blip_style_heat_vehicle"}, {"Companion (teal)", "blip_style_companion"},
    {"Dead (black)", "blip_style_dead"}, {"Investigation (grey, faint by day)", "blip_style_investigation"},
    {"Temporary Vehicle (white)", "blip_style_temporary_vehicle"}, {"Objective (pink)", "blip_style_objective"},
    {"Mission (pink)", "blip_style_mission"}, {"Activity (lavender)", "blip_style_activity"},
    {"Safehouse (teal)", "blip_style_safehouse"}, {"Store (white)", "blip_style_store"},
    {"Personal Vehicle (teal)", "blip_style_personal_vehicle"}, {"Waypoint (teal)", "blip_style_waypoint"},
};
constexpr int kBlipStyleCount = int(sizeof(kBlipStyles) / sizeof(kBlipStyles[0]));
// Index 3 ("Car, Boat, Plane") picks by the vehicle's type; the others are one icon.
const GameName kBlipIcons[] = {
    {"Style's Own", nullptr}, {"Person", "blip_npc"}, {"X", "blip_player_dead"}, {"Car, Boat, Plane", "blip_car"},
    {"Car", "blip_car"}, {"Van", "blip_van"}, {"Boat", "blip_boat"}, {"Plane", "blip_plane"},
    {"Wrecked Car", "blip_vehicle_destroyed"}, {"Person (Large)", "blip_npc_large"}, {"Target", "blip_npc_target"},
    {"Wanted Star", "blip_wanted_star"}, {"Skull", "blip_emoji_skull"}, {"Objective", "blip_objective"},
    {"Pistol", "blip_weapon_pistol"}, {"Taxi", "blip_taxi"}, {"Cash", "blip_cash"}, {"Lock", "blip_lock"},
};
constexpr int kBlipIconCount = int(sizeof(kBlipIcons) / sizeof(kBlipIcons[0]));
constexpr int kIconByType = 3;

// What gets its own look on the map.
enum MmKind { MK_PED, MK_POLICE, MK_HOSTILE, MK_GUARD, MK_DEAD, MK_VEH, MK_VEH_POLICE, MK_VEH_HOSTILE, MK_WRECK, MK_COUNT, MK_SKIP = MK_COUNT };
struct MmKindInfo { const char* key; const char* title; const char* desc; bool vehicle; };
const MmKindInfo kMmKinds[MK_COUNT] = {
    {"ped", "People", "Peds that aren't police, your bodyguards or fighting you.", false},
    {"police", "Police", "Police and law peds on foot that aren't fighting you.", false},
    {"hostile", "Hostile", "Peds fighting you, whatever their type.", false},
    {"guard", "Bodyguards", "The guards from the Bodyguards page.", false},
    {"dead", "Dead", "Dead peds (Dead Peds on the Game Minimap page).", false},
    {"vehicles", "Vehicles", "Vehicles with no police or hostile driver.", true},  // key renamed: the grey default was saved
    {"police_vehicle", "Police Vehicles", "Driven by police, or a police model.", true},
    {"hostile_vehicle", "Hostile Vehicles", "Driven by someone fighting you.", true},
    {"wreck", "Wrecked Vehicles", "Destroyed vehicles (Wrecked Vehicles on the Game Minimap page).", true},
};

std::wstring iniPath() { return util::dataDir() + L"settings.ini"; }

// One table for loading and saving every setting.
struct BoolKey { const char* key; bool* v; };
struct IntKey { const char* key; int* v; int mn, mx; };
std::vector<BoolKey> boolKeys() {
    std::vector<BoolKey> k = {
        {"vis_ped", &S.ped}, {"vis_ped_hostile_only", &S.pedHostileOnly}, {"vis_ped_dead", &S.pedDead},
        {"vis_ped_in_vehicles", &S.pedInVehicles}, {"vis_ped_arrows", &S.pedArrows}, {"vis_ped_type", &S.pedType},
        {"vis_ped_name", &S.pedName}, {"vis_ped_distance", &S.pedDistance}, {"vis_ped_health", &S.pedHealth},
        {"vis_ped_tracer", &S.pedTracer}, {"vis_ped_head", &S.pedHead},
        {"vis_veh", &S.veh}, {"vis_veh_name", &S.vehName}, {"vis_veh_distance", &S.vehDistance},
        {"vis_veh_health", &S.vehHealth}, {"vis_veh_tracer", &S.vehTracer},
        {"vis_wp", &S.wp}, {"vis_wp_distance", &S.wpDistance}, {"vis_wp_arrow", &S.wpArrow},
        {"vis_ch", &S.ch}, {"vis_ch_outline", &S.chOutline}, {"vis_ch_aiming", &S.chAiming},
        {"vis_radar", &S.radar}, {"vis_radar_rotate", &S.radarRotate}, {"vis_radar_peds", &S.radarPeds},
        {"vis_radar_vehicles", &S.radarVehicles}, {"vis_radar_waypoint", &S.radarWaypoint},
        {"vis_mm", &S.mm}, {"vis_mm_peds", &S.mmPeds}, {"vis_mm_vehicles", &S.mmVehicles},
        {"vis_mm_hostile_only", &S.mmHostileOnly}, {"vis_mm_dead", &S.mmDead}, {"vis_mm_wrecks", &S.mmWrecks},
        {"vis_info", &S.info}, {"vis_info_coords", &S.infoCoords}, {"vis_info_heading", &S.infoHeading},
        {"vis_info_speed", &S.infoSpeed}, {"vis_info_time", &S.infoTime}, {"vis_info_fps", &S.infoFps},
        {"vis_info_wanted", &S.infoWanted}, {"vis_info_counts", &S.infoCounts},
        {"vis_outline", &S.outline}, {"vis_fade", &S.fade},
        {"vis_hide_capture", &S.hideCapture}, {"vis_show_in_clean", &S.showInClean},
    };
    static const char* const pc[PEDCAT_COUNT] = {"vis_ped_police", "vis_ped_gangs", "vis_ped_civilians", "vis_ped_animals",
                                                  "vis_ped_story", "vis_ped_other", "vis_ped_bodyguards"};
    for (int i = 0; i < PEDCAT_COUNT; ++i) k.push_back({pc[i], &S.pedCat[i]});
    static const char* const vc[VEHCAT_COUNT] = {"vis_veh_cars", "vis_veh_bikes", "vis_veh_air", "vis_veh_boats",
                                                 "vis_veh_emergency", "vis_veh_trailers"};
    for (int i = 0; i < VEHCAT_COUNT; ++i) k.push_back({vc[i], &S.vehCat[i]});
    for (int i = 0; i < MK_COUNT; ++i) {
        static std::string pulse[MK_COUNT];
        pulse[i] = std::string("vis_mm_") + kMmKinds[i].key + "_pulse";
        k.push_back({pulse[i].c_str(), &S.mmLook[i].pulse});
    }
    return k;
}
std::vector<IntKey> intKeys() {
    std::vector<IntKey> k = {
        {"vis_ped_dist", &S.pedDist, 10, 500}, {"vis_ped_max", &S.pedMax, 1, 64}, {"vis_ped_box", &S.pedBox, 0, 2},
        {"vis_veh_dist", &S.vehDist, 10, 500}, {"vis_veh_max", &S.vehMax, 1, 48}, {"vis_veh_box", &S.vehBox, 0, 2},
        {"vis_ch_style", &S.chStyle, 0, 4}, {"vis_ch_size", &S.chSize, 1, 30}, {"vis_ch_thick", &S.chThick, 1, 6},
        {"vis_ch_gap", &S.chGap, 0, 16},
        {"vis_radar_place", &S.radarPlace, 0, 3}, {"vis_radar_size", &S.radarSize, 0, 2}, {"vis_radar_range", &S.radarRange, 0, 3},
        {"vis_mm_range", &S.mmRange, 0, 3}, {"vis_mm_max_peds", &S.mmMaxPeds, 1, 40}, {"vis_mm_max_vehicles", &S.mmMaxVehs, 1, 30},
        {"vis_mm_size", &S.mmSize, 50, 200},
        {"vis_info_place", &S.infoPlace, 0, 3}, {"vis_info_units", &S.infoUnits, 0, 1},
        {"vis_text_size", &S.textSize, 0, 2}, {"vis_thickness", &S.thick, 1, 4}, {"vis_opacity", &S.opacity, 20, 100},
        {"vis_tracer_from", &S.tracerFrom, 0, 2},
        {"vis_col_hostile", &S.colHostile, 0, kColourCount - 1}, {"vis_col_vehicles", &S.colVeh, 0, kColourCount - 1},
        {"vis_col_waypoint", &S.colWaypoint, 0, kColourCount - 1}, {"vis_col_crosshair", &S.colCrosshair, 0, kColourCount - 1},
        {"vis_col_radar", &S.colRadar, 0, kColourCount - 1},
    };
    static const char* const pc[PEDCAT_COUNT] = {"vis_col_police", "vis_col_gangs", "vis_col_civilians", "vis_col_animals",
                                                  "vis_col_story", "vis_col_other", "vis_col_bodyguards"};
    for (int i = 0; i < PEDCAT_COUNT; ++i) k.push_back({pc[i], &S.colPed[i], 0, kColourCount - 1});
    for (int i = 0; i < MK_COUNT; ++i) {
        static std::string names[MK_COUNT][2];
        for (int f = 0; f < 2; ++f) names[i][f] = std::string("vis_mm_") + kMmKinds[i].key + (f == 0 ? "_style" : "_icon");
        k.push_back({names[i][0].c_str(), &S.mmLook[i].style, 0, kBlipStyleCount - 1});
        k.push_back({names[i][1].c_str(), &S.mmLook[i].icon, 0, kBlipIconCount - 1});
    }
    return k;
}

void save() {
    util::Ini ini;
    ini.load(iniPath());  // keep everything else in settings.ini
    for (const BoolKey& b : boolKeys()) ini.seti(b.key, *b.v ? 1 : 0);
    for (const IntKey& i : intKeys()) ini.seti(i.key, *i.v);
    ini.save(iniPath(), "# Kerosene settings (written by the menu; safe to edit while the game is closed)\n");
}

// ---- scan (4 times a second) ------------------------------------------------------------------
struct PedEntry { Handle h; int cat = OTHER; bool hostile = false, dead = false, inVeh = false; std::string name; float d = 0; };
struct VehEntry { Handle h; int cat = CARS; std::string name; float d = 0; };
std::vector<PedEntry> g_peds;
std::vector<PedEntry> g_mmPeds;  // the minimap's own list: its filters, not the ESP's (dead, in vehicles, hostile only)
std::vector<VehEntry> g_vehs;
double g_nextScan = 0;
std::map<uint64_t, std::pair<int, std::string>> g_pedInfo, g_vehInfo;  // model key -> category, display name

// By model, worked out once: the category in peds.txt, and any ped the game says isn't human is an animal
// (pigeons and other birds aren't all in the list, and would otherwise count as "Other Peds").
std::pair<int, std::string> pedInfo(uint64_t key, const Handle& sample) {
    auto it = g_pedInfo.find(key);
    if (it != g_pedInfo.end()) return it->second;
    int cat = OTHER;
    std::string name;
    if (const models::Model* m = models::find(models::PEDS, key)) {
        const std::string& c = m->category;
        if (c == "Police & Law") cat = POLICE;
        else if (c == "Gangs") cat = GANG;
        else if (c == "Ambient Female" || c == "Ambient Male" || c == "Service & Workers") cat = CIVIL;
        else if (c == "Animals") cat = ANIMAL;
        else if (c == "Story Characters" || c == "Player & Protagonists") cat = STORY;
        name = i18n::name("ped", m->name, models::prettyName(m->name));
    }
    if (cat != ANIMAL && !engine::ped::isHuman(sample)) cat = ANIMAL;
    return g_pedInfo[key] = {cat, name};
}

std::pair<int, std::string> vehInfo(uint64_t key) {
    auto it = g_vehInfo.find(key);
    if (it != g_vehInfo.end()) return it->second;
    int cat = CARS;
    std::string name = "Vehicle";
    if (const models::Model* m = models::find(models::VEHICLES, key)) {
        const std::string& c = m->category;
        if (c == "Motorcycles & Bicycles") cat = BIKES;
        else if (c == "Helicopters" || c == "Planes") cat = AIR;
        else if (c == "Boats") cat = BOATS;
        else if (c == "Emergency & Military") cat = EMERGENCY;
        else if (c == "Trailers & Trains") cat = TRAILERS;
        name = i18n::name("vehicle", m->name, models::prettyName(m->name));
    }
    return g_vehInfo[key] = {cat, name};
}

float radarRange() { return kRanges[S.radarRange]; }

// Finding what's around you. The player's own nearby list is short (the game keeps about 16 peds in it), so the
// search spreads: your list, then each scan the lists of 6 live, human peds already found, in turn. What's found is
// kept while it exists and stays in range, so the count and distance settings are what limit the ESP, not the
// game's short list. No GET_CLOSEST_* probes: GET_CLOSEST_VEHICLE faulted (0xC0000005) on load and blacked out the
// game (2026-12-05).
std::vector<Handle> g_knownPeds, g_knownVehs;
size_t g_pedCursor = 0;
// Nothing runs until you've been in control for this long: loading, respawning and character switches
// stream the world in, and that is when natives fault.
constexpr double kSettle = 10.0;
double g_readySince = -1;
Handle g_lastPlayer;
constexpr size_t kKnownCap = 400;

void addUnique(std::vector<Handle>& v, const Handle& h) {
    if (!h.valid() || v.size() >= kKnownCap) return;
    for (const Handle& o : v)
        if (o == h) return;
    v.push_back(h);
}

void prune(std::vector<Handle>& v, Vec3 at, float r) {
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Handle& h) {
                return r <= 0 || !ent::exists(h) || engine::dist(ent::position(h), at) > r * 1.15f;
            }), v.end());
}

void discover(const Handle& me, Vec3 at, float pedR, float vehR) {
    if (pedR > 0) for (const Handle& p : engine::world::pedsNear(me, 128)) addUnique(g_knownPeds, p);
    if (vehR > 0) for (const Handle& v : engine::world::vehiclesNear(me, 128)) addUnique(g_knownVehs, v);
    const size_t n = g_knownPeds.size();
    for (int k = 0; k < 6 && n > 0; ++k) {
        const Handle src = g_knownPeds[g_pedCursor++ % n];
        if (!ent::exists(src) || ent::isDead(src) || !engine::ped::isHuman(src)) continue;
        if (engine::dist(ent::position(src), at) > std::max(pedR, vehR)) continue;
        if (pedR > 0) for (const Handle& p : engine::world::pedsNear(src, 128)) addUnique(g_knownPeds, p);
        if (vehR > 0) for (const Handle& v : engine::world::vehiclesNear(src, 64)) addUnique(g_knownVehs, v);
    }
    // The people in vehicles: cops arrive by car and the nearby-ped lists don't always carry them, so the driver and
    // passengers of 8 known vehicles a scan (in turn) are added too; they're known when they get out.
    static size_t vehCursor = 0;
    const size_t nv = g_knownVehs.size();
    if (pedR > 0)
        for (int k = 0; k < 8 && nv > 0; ++k) {
            const Handle v = g_knownVehs[vehCursor++ % nv];
            if (!ent::exists(v) || engine::dist(ent::position(v), at) > pedR) continue;
            for (int seat = -1; seat < 3; ++seat) addUnique(g_knownPeds, engine::vehicle::pedInSeat(v, seat));
        }
    prune(g_knownPeds, at, pedR);
    prune(g_knownVehs, at, vehR);
}

// "Fighting you" as the minimap and ESP show it: IS_PED_IN_COMBAT flickers during a chase, so a ped stays hostile
// for 4 s after it last said so. One entry per ped seen fighting (at most 128, oldest dropped).
struct HostileMemo { Handle h; double lastSeen = 0; };
std::vector<HostileMemo> g_hostileMemo;
constexpr double kHostileHold = 4.0;
bool hostile(const Handle& p, const Handle& me, double now) {
    HostileMemo* m = nullptr;
    for (HostileMemo& x : g_hostileMemo)
        if (x.h == p) { m = &x; break; }
    if (engine::ped::inCombatWith(p, me)) {
        if (!m) {
            if (g_hostileMemo.size() >= 128) g_hostileMemo.erase(g_hostileMemo.begin());
            g_hostileMemo.push_back({p, now});
        } else {
            m->lastSeen = now;
        }
        return true;
    }
    return m && now - m->lastSeen < kHostileHold;
}

void scan() {
    const Handle me = engine::world::player();
    const double now = util::now();
    g_peds.clear();
    g_vehs.clear();
    g_mmPeds.clear();
    if (!me.valid()) return;
    const Vec3 at = ent::position(me);
    float pedR = 0, vehR = 0;
    if (S.ped) pedR = float(S.pedDist);
    if (S.radar && S.radarPeds) pedR = std::max(pedR, radarRange());
    if (S.mm && S.mmPeds) pedR = std::max(pedR, kRanges[S.mmRange]);
    if (S.info && S.infoCounts) pedR = std::max(pedR, float(S.pedDist));
    if (S.veh) vehR = float(S.vehDist);
    if (S.radar && S.radarVehicles) vehR = std::max(vehR, radarRange());
    if (S.mm && S.mmVehicles) vehR = std::max(vehR, kRanges[S.mmRange]);
    if (S.info && S.infoCounts) vehR = std::max(vehR, float(S.vehDist));
    discover(me, at, pedR, vehR);
    // Cheapest tests first: most of what's known is filtered by distance or type before the rest is asked. Each
    // ped is asked once and then sorted into the ESP's list and the minimap's, which filter differently.
    const bool mmP = S.mm && S.mmPeds;
    const float mmR = kRanges[S.mmRange];
    g_mmPeds.clear();
    for (const Handle& p : g_knownPeds) {
        PedEntry e;
        e.h = p;
        e.d = engine::dist(ent::position(p), at);
        if (e.d > pedR) continue;
        const auto info = pedInfo(ent::model(p), p);
        e.cat = bodyguards::isBodyguard(p) ? GUARD : info.first;
        if (!S.pedCat[e.cat]) continue;
        e.dead = engine::ped::isKilled(p);  // health too: killed peds often aren't flagged dead in this build
        const bool forMap = mmP && e.d <= mmR && (!e.dead || S.mmDead);
        if (!S.pedDead && e.dead && !forMap) continue;
        // IS_PED_IN_ANY_VEHICLE, not GET_VEHICLE_PED_IS_USING: the latter can still name the car after they got out.
        e.inVeh = !e.dead && engine::ped::inAnyVehicle(p);
        e.name = info.second;
        e.hostile = !e.dead && hostile(p, me, now);
        if ((S.pedDead || !e.dead) && (S.pedInVehicles || !e.inVeh) && (!S.pedHostileOnly || e.hostile)) g_peds.push_back(e);
        // On the map, a ped in a vehicle is shown by the vehicle's blip (when vehicles are on).
        if (forMap && (!e.inVeh || !S.mmVehicles) && (!S.mmHostileOnly || e.hostile)) g_mmPeds.push_back(e);
    }
    auto nearer = [](const PedEntry& a, const PedEntry& b) { return a.d < b.d; };
    std::sort(g_peds.begin(), g_peds.end(), nearer);
    std::sort(g_mmPeds.begin(), g_mmPeds.end(), nearer);
    for (const Handle& v : g_knownVehs) {
        VehEntry e;
        e.h = v;
        e.d = engine::dist(ent::position(v), at);
        if (e.d > vehR) continue;
        const auto info = vehInfo(ent::model(v));
        e.cat = info.first;
        if (!S.vehCat[e.cat]) continue;
        e.name = info.second;
        g_vehs.push_back(e);
    }
    std::sort(g_vehs.begin(), g_vehs.end(), [](const VehEntry& a, const VehEntry& b) { return a.d < b.d; });
}

// ---- frame counter (Info panel) ---------------------------------------------------------------
int g_frames = 0;
double g_fpsSince = 0;
float g_fps = 0;

// ---- drawing helpers --------------------------------------------------------------------------
uint32_t colour(int idx) {
    if (idx <= 0 || idx >= kColourCount) return (ui::accent() & 0xFFFFFF00u) | 0xFFu;
    return kColours[idx];
}
uint32_t alpha(uint32_t c, float a) {
    a = std::max(0.f, std::min(1.f, a));
    return (c & 0xFFFFFF00u) | uint32_t(float(c & 0xFFu) * a + 0.5f);
}
float baseAlpha() { return float(S.opacity) / 100.f; }
float textSize() { return kTextSizes[S.textSize]; }
float textW(const std::string& s, float size) { return float(util::utf8Len(s)) * size * 0.56f / ui::winAspect(); }

void label(const std::string& s, float x, float cy, uint32_t c, float a) {
    if (s.empty()) return;
    const float size = textSize();
    if (S.outline) ui::text(s, x + ui::PX(1), cy + ui::PY(1), size, alpha(0x000000FF, 0.75f * a), 1);
    ui::text(s, x, cy, size, alpha(c, a), 1);
}

// A rectangle edge or a corner bracket box, thickness in pixels, with an optional dark outline.
void boxShape(float x, float y, float w, float h, uint32_t c, float a, bool corners) {
    const float tx = ui::PX(float(S.thick)), ty = ui::PY(float(S.thick));
    auto shape = [&](float ox, float oy, float ex, float ey, uint32_t col) {
        const float X = x - ox, Y = y - oy, W = w + 2 * ox, H = h + 2 * oy, TX = tx + 2 * ox, TY = ty + 2 * oy;
        if (!corners) {
            ui::rect(X, Y, W, TY, col);
            ui::rect(X, Y + H - TY, W, TY, col);
            ui::rect(X, Y, TX, H, col);
            ui::rect(X + W - TX, Y, TX, H, col);
            return;
        }
        const float lx = W * 0.28f + ex, ly = H * 0.22f + ey;
        ui::rect(X, Y, lx, TY, col);             ui::rect(X, Y, TX, ly, col);
        ui::rect(X + W - lx, Y, lx, TY, col);    ui::rect(X + W - TX, Y, TX, ly, col);
        ui::rect(X, Y + H - TY, lx, TY, col);    ui::rect(X, Y + H - ly, TX, ly, col);
        ui::rect(X + W - lx, Y + H - TY, lx, TY, col); ui::rect(X + W - TX, Y + H - ly, TX, ly, col);
    };
    if (S.outline) shape(ui::PX(1), ui::PY(1), 0, 0, alpha(0x000000FF, 0.6f * a));
    shape(0, 0, 0, 0, alpha(c, a));
}

// A dotted line (the overlay draws rectangles only).
void dotted(float x0, float y0, float x1, float y1, uint32_t c, float a) {
    const float px = (x1 - x0) / ui::PX(1), py = (y1 - y0) / ui::PY(1);
    const int n = std::max(2, std::min(24, int(std::sqrt(px * px + py * py) / 16.f)));  // each dot is one overlay rectangle
    const float sx = ui::PX(float(S.thick + 1)), sy = ui::PY(float(S.thick + 1));
    for (int i = 0; i <= n; ++i) {
        const float t = float(i) / float(n);
        ui::rect(x0 + (x1 - x0) * t - sx * 0.5f, y0 + (y1 - y0) * t - sy * 0.5f, sx, sy, alpha(c, a));
    }
}

// Vertical health bar to the left of a box.
void healthBar(float x, float y, float h, int hp, int maxHp, float a) {
    if (maxHp <= 0) return;
    const float f = std::max(0.f, std::min(1.f, float(hp) / float(maxHp)));
    const float w = ui::PX(3), gap = ui::PX(4);
    const uint32_t c = f > 0.6f ? 0x4CE06AFF : f > 0.3f ? 0xFFE14AFF : 0xFF4848FF;
    ui::rect(x - gap - w - ui::PX(1), y - ui::PY(1), w + ui::PX(2), h + ui::PY(2), alpha(0x000000FF, 0.7f * a));
    ui::rect(x - gap - w, y + h * (1.f - f), w, h * f, alpha(c, a));
}

void tracerOrigin(float* x, float* y) {
    *x = 0.5f;
    *y = S.tracerFrom == 0 ? 1.f : S.tracerFrom == 1 ? 0.5f : 0.f;
}

// Where a point lies relative to where the camera looks: right and forward, in metres (ignores pitch).
void cameraLocal(Vec3 p, float* right, float* fwd) {
    const Vec3 c = engine::screen::cameraPosition();
    const float yaw = engine::screen::cameraYaw();
    const float dx = p.x - c.x, dy = p.y - c.y;
    *right = dx * std::cos(yaw) + dy * std::sin(yaw);
    *fwd = -dx * std::sin(yaw) + dy * std::cos(yaw);
}

// A marker on an ellipse near the screen edge, in the direction of something off screen.
void edgeArrow(Vec3 p, uint32_t c, float a, const std::string& text) {
    float r, f;
    cameraLocal(p, &r, &f);
    const float ang = std::atan2(r, f);
    const float x = 0.5f + std::sin(ang) * 0.44f, y = 0.5f - std::cos(ang) * 0.40f;
    const float s = ui::PX(9), sy = ui::PY(9);
    ui::rect(x - s * 0.5f - ui::PX(1), y - sy * 0.5f - ui::PY(1), s + ui::PX(2), sy + ui::PY(2), alpha(0x000000FF, 0.7f * a));
    ui::rect(x - s * 0.5f, y - sy * 0.5f, s, sy, alpha(c, a));
    if (!text.empty()) label(text, x, y + sy + textSize() * 0.6f, c, a);
}

std::string metres(float d) { return d >= 1000.f ? util::fmt("%.1f km", d / 1000.f) : util::fmt("%.0f m", d); }

// ---- the parts ----------------------------------------------------------------------------------
void drawPeds(Vec3 me) {
    int drawn = 0;
    float ox, oy;
    tracerOrigin(&ox, &oy);
    for (const PedEntry& e : g_peds) {
        if (drawn >= S.pedMax) break;
        if (!ent::exists(e.h)) continue;
        const Vec3 p = ent::position(e.h);
        const float d = engine::dist(p, me);
        if (d > float(S.pedDist)) continue;
        ++drawn;
        const uint32_t c = e.hostile ? colour(S.colHostile) : colour(S.colPed[e.cat]);
        const float a = baseAlpha() * (S.fade ? 1.f - 0.55f * d / float(S.pedDist) : 1.f);
        float hx, hy, fx, fy;
        const bool headOk = engine::screen::project({p.x, p.y, p.z + 0.85f}, &hx, &hy);
        const bool footOk = engine::screen::project({p.x, p.y, p.z - 1.0f}, &fx, &fy);
        if (!headOk || !footOk) {
            if (S.pedArrows && e.hostile) edgeArrow(p, c, a, metres(d));
            continue;
        }
        const float h = std::max(ui::PY(6), fy - hy), w = h * 0.42f / ui::winAspect();
        const float x = (hx + fx) * 0.5f - w * 0.5f, y = hy;
        if (S.pedBox) boxShape(x, y, w, h, c, a, S.pedBox == 2);
        if (S.pedHealth) healthBar(x, y, h, ent::health(e.h), ent::maxHealth(e.h), a);
        if (S.pedHead) ui::rect(hx - ui::PX(2), hy + h * 0.06f - ui::PY(2), ui::PX(4), ui::PY(4), alpha(c, a));
        if (S.pedTracer) dotted(ox, oy, (hx + fx) * 0.5f, S.tracerFrom == 2 ? hy : fy, c, a * 0.8f);
        // One label line (text is the overlay's costliest item): "Police  34 m", the model name on a second line.
        const float line = textSize() * 1.15f;
        std::string top;
        if (S.pedType) {
            const std::string kind = i18n::tr(kPedCatNames[e.cat]);
            top = e.hostile ? util::fmt("%s (hostile)", kind.c_str()) : kind;
        }
        if (S.pedDistance) top += (top.empty() ? "" : "  ") + metres(d);
        float ty = y - line * 0.6f;
        if (!top.empty()) { label(top, x + w * 0.5f, ty, c, a); ty -= line; }
        if (S.pedName && !e.name.empty()) label(e.name, x + w * 0.5f, ty, c, a);
    }
}

void drawVehicles(Vec3 me) {
    int drawn = 0;
    float ox, oy;
    tracerOrigin(&ox, &oy);
    const uint32_t c = colour(S.colVeh);
    for (const VehEntry& e : g_vehs) {
        if (drawn >= S.vehMax) break;
        if (!ent::exists(e.h)) continue;
        const Vec3 p = ent::position(e.h);
        const float d = engine::dist(p, me);
        if (d > float(S.vehDist)) continue;
        ++drawn;
        const float a = baseAlpha() * (S.fade ? 1.f - 0.55f * d / float(S.vehDist) : 1.f);
        // The 8 corners of a box the size of this kind of vehicle, turned with it; the 2D box encloses them.
        const float* dim = kVehDims[e.cat];
        const float hd = ent::heading(e.h);
        const float fxv = -std::sin(hd), fyv = std::cos(hd), rxv = std::cos(hd), ryv = std::sin(hd);
        float x0 = 2, y0 = 2, x1 = -1, y1 = -1;
        int seen = 0;
        for (int i = 0; i < 8; ++i) {
            const float l = (i & 1 ? 0.5f : -0.5f) * dim[0], wv = (i & 2 ? 0.5f : -0.5f) * dim[1], z = i & 4 ? dim[2] - 0.6f : -0.6f;
            float sx, sy;
            if (!engine::screen::project({p.x + fxv * l + rxv * wv, p.y + fyv * l + ryv * wv, p.z + z}, &sx, &sy)) continue;
            ++seen;
            x0 = std::min(x0, sx); x1 = std::max(x1, sx);
            y0 = std::min(y0, sy); y1 = std::max(y1, sy);
        }
        if (seen < 4) continue;
        const float w = x1 - x0, h = y1 - y0;
        if (S.vehBox) boxShape(x0, y0, w, h, c, a, S.vehBox == 2);
        if (S.vehHealth) healthBar(x0, y0, h, ent::health(e.h), ent::maxHealth(e.h), a);
        if (S.vehTracer) dotted(ox, oy, x0 + w * 0.5f, S.tracerFrom == 2 ? y0 : y1, c, a * 0.8f);
        std::string top = S.vehName ? e.name : std::string();
        if (S.vehDistance) top += (top.empty() ? "" : "  ") + metres(d);
        if (!top.empty()) label(top, x0 + w * 0.5f, y0 - textSize() * 0.7f, c, a);
    }
}

void drawWaypoint(Vec3 me) {
    Vec3 w;
    if (!engine::world::waypoint(&w)) return;
    if (w.z == 0.f) w.z = me.z;  // not streamed in yet: use your height
    const float d = engine::dist2d(w, me);
    const uint32_t c = colour(S.colWaypoint);
    const float a = baseAlpha();
    float sx, sy;
    if (engine::screen::project({w.x, w.y, w.z + 2.f}, &sx, &sy)) {
        // A diamond from pixel rows.
        for (int r = -7; r <= 7; ++r) {
            const float half = ui::PX(float(8 - std::abs(r)));
            ui::rect(sx - half, sy + ui::PY(float(r)), half * 2.f, ui::PY(1), alpha(r == -7 || r == 7 ? 0x000000FF : c, a));
        }
        const std::string waypoint = i18n::tr("Waypoint");
        label(waypoint, sx, sy - ui::PY(16), c, a);
        if (S.wpDistance) label(metres(d), sx, sy + ui::PY(18), c, a);
    } else if (S.wpArrow) {
        edgeArrow(w, c, a, S.wpDistance ? i18n::tr("Waypoint") + " " + metres(d) : i18n::tr("Waypoint"));
    }
}

void drawCrosshair() {
    if (S.chAiming && !engine::world::playerAiming()) return;
    const uint32_t c = alpha(colour(S.colCrosshair), baseAlpha());
    const uint32_t o = alpha(0x000000FF, 0.75f * baseAlpha());
    const float t = float(S.chThick), len = float(S.chSize), gap = float(S.chGap);
    auto bar = [&](float px, float py, float pw, float ph) {  // pixels from the centre
        if (S.chOutline) ui::rect(0.5f + ui::PX(px - 1), 0.5f + ui::PY(py - 1), ui::PX(pw + 2), ui::PY(ph + 2), o);
        ui::rect(0.5f + ui::PX(px), 0.5f + ui::PY(py), ui::PX(pw), ui::PY(ph), c);
    };
    const bool arms = S.chStyle == 1 || S.chStyle == 2 || S.chStyle == 3;
    if (arms) {
        bar(-gap - len, -t / 2, len, t);       // left
        bar(gap, -t / 2, len, t);              // right
        bar(-t / 2, gap, t, len);              // down
        if (S.chStyle != 3) bar(-t / 2, -gap - len, t, len);  // up (not on the T)
    }
    if (S.chStyle == 0 || S.chStyle == 2) bar(-t / 2 - 0.5f, -t / 2 - 0.5f, t + 1, t + 1);
    if (S.chStyle == 4) {
        const float r = len + gap;
        bar(-r, -r, 2 * r, t);
        bar(-r, r - t, 2 * r, t);
        bar(-r, -r, t, 2 * r);
        bar(r - t, -r, t, 2 * r);
    }
}

void radarRect(float* x, float* y, float* w, float* h) {
    const float aspect = ui::winAspect();
    *h = kRadarSizes[S.radarSize];
    *w = *h / aspect;
    const float mx = 0.020f / aspect;
    const bool right = S.radarPlace == 0 || S.radarPlace == 1, top = S.radarPlace == 0 || S.radarPlace == 2;
    *x = right ? 1.f - *w - mx : mx;
    *y = top ? 0.050f : 0.950f - *h;
}

void drawRadar(Vec3 me) {
    float x, y, w, h;
    radarRect(&x, &y, &w, &h);
    const float a = baseAlpha();
    const uint32_t frame = colour(S.colRadar);
    ui::rect(x, y, w, h, alpha(0x0A0713FF, 0.78f * a));
    ui::rect(x, y, w, ui::PY(2), alpha(frame, a));
    ui::rect(x, y + h * 0.5f, w, ui::PY(1), alpha(0xFFFFFFFF, 0.10f * a));
    ui::rect(x + w * 0.5f, y, ui::PX(1), h, alpha(0xFFFFFFFF, 0.10f * a));
    label(kRangeNames[S.radarRange], x + w - textW(kRangeNames[S.radarRange], textSize()) * 0.5f - ui::PX(6), y + h - textSize() * 0.8f, 0xFFFFFFFF, 0.6f * a);
    const float range = radarRange();
    const float yaw = S.radarRotate ? engine::screen::cameraYaw() : 0.f;
    const float cs = std::cos(yaw), sn = std::sin(yaw);
    const float cx = x + w * 0.5f, cy = y + h * 0.5f;
    // In the panel, or on its edge when clamp is set. Returns false when outside and not clamped.
    auto place = [&](Vec3 p, bool clamp, float* px, float* py) {
        const float dx = p.x - me.x, dy = p.y - me.y;
        float rr = dx * cs + dy * sn, ff = -dx * sn + dy * cs;
        float nx = rr / range, ny = ff / range;
        const float m = std::max(std::fabs(nx), std::fabs(ny));
        if (m > 0.94f) {
            if (!clamp) return false;
            nx *= 0.94f / m;
            ny *= 0.94f / m;
        }
        *px = cx + nx * w * 0.5f;
        *py = cy - ny * h * 0.5f;
        return true;
    };
    const float dot = 4.f;
    if (S.radarVehicles)
        for (const VehEntry& e : g_vehs) {
            if (!ent::exists(e.h)) continue;
            float px, py;
            if (!place(ent::position(e.h), false, &px, &py)) continue;
            ui::rect(px - ui::PX(dot), py - ui::PY(dot * 0.6f), ui::PX(dot * 2), ui::PY(dot * 1.2f), alpha(colour(S.colVeh), 0.8f * a));
        }
    if (S.radarPeds)
        for (const PedEntry& e : g_peds) {
            if (!ent::exists(e.h)) continue;
            float px, py;
            if (!place(ent::position(e.h), false, &px, &py)) continue;
            const uint32_t c = e.hostile ? colour(S.colHostile) : colour(S.colPed[e.cat]);
            ui::rect(px - ui::PX(dot * 0.5f), py - ui::PY(dot * 0.5f), ui::PX(dot), ui::PY(dot), alpha(c, a));
        }
    Vec3 wpt;
    if (S.radarWaypoint && engine::world::waypoint(&wpt)) {
        float px, py;
        place(wpt, true, &px, &py);
        ui::rect(px - ui::PX(4), py - ui::PY(4), ui::PX(8), ui::PY(8), alpha(0x000000FF, a));
        ui::rect(px - ui::PX(3), py - ui::PY(3), ui::PX(6), ui::PY(6), alpha(colour(S.colWaypoint), a));
    }
    // You: a small chevron pointing where the camera looks (up when the radar turns with the camera).
    float px = cx, py = cy;
    if (!S.radarRotate) {  // north up: point the chevron's tip in the camera's direction
        const float yw = engine::screen::cameraYaw();
        px = cx - std::sin(yw) * ui::PX(5);
        py = cy - std::cos(yw) * ui::PY(5);
    }
    for (int r = 0; r < 6; ++r) {
        const float half = ui::PX(float(r) * 0.8f + 1.f);
        ui::rect(cx - half, cy - ui::PY(3) + ui::PY(float(r)), half * 2.f, ui::PY(1), alpha(frame, a));
    }
    if (!S.radarRotate) ui::rect(px - ui::PX(1.5f), py - ui::PY(1.5f), ui::PX(3), ui::PY(3), alpha(0xFFFFFFFF, a));
}

// ---- game minimap blips ------------------------------------------------------------------------
// One game blip per ped / vehicle that passes the filters, pinned to it so the game moves it. g_mm is what Kerosene
// has on the map. Everything here is bounded: at most kMaxMm blips (40 peds + 30 vehicles), kMmMakePerSync new ones
// per scan, 256 remembered refusals, and the buffers are kept between scans (no allocation once warmed up).
struct MapBlip { Handle h; int blip = 0; uint64_t look = 0; bool pinned = true, follow = false; };
// Peds and vehicles the game won't keep a pinned blip on (police the wanted system manages, for one): theirs is a
// point blip Kerosene moves every frame instead. Kept while they exist (at most 128).
std::vector<Handle> g_mmNoPin;
bool noPin(const Handle& h) {
    for (const Handle& x : g_mmNoPin)
        if (x == h) return true;
    return false;
}
void markNoPin(const Handle& h) {
    if (noPin(h)) return;
    if (g_mmNoPin.size() >= 128)
        g_mmNoPin.erase(std::remove_if(g_mmNoPin.begin(), g_mmNoPin.end(), [](const Handle& x) { return !ent::exists(x); }),
                        g_mmNoPin.end());
    if (g_mmNoPin.size() >= 128) g_mmNoPin.erase(g_mmNoPin.begin());
    g_mmNoPin.push_back(h);
}
// Dead peds and wrecks aren't pinned: the game may not keep a blip on a corpse, so theirs is a point blip moved
// onto the body every scan (bodies in cars, bodies that slide).
struct Want { Handle h; uint32_t style = 0, icon = 0; bool pulse = false, pin = true; uint64_t look = 0; int kind = 0; };
struct Refused { Handle h; double until = 0; int times = 0; };
std::vector<MapBlip> g_mm;
std::vector<Want> g_mmWant;         // this scan's wanted blips, reused
std::vector<Refused> g_mmRefused;   // entities the game wouldn't blip: left alone for a while
struct KindMemo { Handle h; int kind = MK_VEH; double until = 0; };
std::vector<KindMemo> g_kindMemo;  // vehicleKind(): each vehicle's kind, kept a second
int g_mmSizeMade = 100;             // the size the blips on the map were made with
bool g_mmLeftoversDone = false, g_mmWarned = false, g_mmDirty = false;
double g_mmNextWrite = 0;
constexpr int kMmMakePerSync = 6;   // new blips per scan (4 scans a second): no hitch when it's switched on
constexpr size_t kMaxMm = 70;
const uint32_t kPulse = util::joaat("blip_modifier_pulse_forever");


template <size_t N>
uint32_t nameHash(const GameName (&t)[N], int i) {
    static uint32_t h[N] = {};
    i = std::max(0, std::min(int(N) - 1, i));
    if (!h[i] && t[i].name)  // a name, or a hash the game's data uses that no name list has ("0x6026a382")
        h[i] = strncmp(t[i].name, "0x", 2) == 0 ? uint32_t(strtoul(t[i].name, nullptr, 16)) : util::joaat(t[i].name);
    return h[i];
}
uint64_t mix(uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001B3ull; }

void want(const Handle& h, int kind, int vehCat = CARS) {
    const Settings::Look& L = S.mmLook[kind];
    Want w;
    w.h = h;
    w.style = nameHash(kBlipStyles, L.style);
    if (L.icon == kIconByType)  // Car, Boat, Plane: by the vehicle's type
        w.icon = util::joaat(vehCat == BOATS ? "blip_boat" : vehCat == AIR ? "blip_plane" : "blip_car");
    else
        w.icon = nameHash(kBlipIcons, L.icon);
    w.pulse = L.pulse;
    w.kind = kind;
    w.pin = kind != MK_DEAD && kind != MK_WRECK;
    w.look = mix(mix(mix(0xCBF29CE484222325ull, w.style), w.icon), w.pulse);
    g_mmWant.push_back(w);
}

// Kerosene's blips, written down so a hot reload (ViceHook's Insert) can take away what the unloaded copy left.
std::wstring mmFile() { return util::dataDir() + L"minimap_blips.txt"; }
void mmWrite() {
    std::string t = util::fmt("%lu\n", (unsigned long)GetCurrentProcessId());
    for (const MapBlip& m : g_mm) t += util::fmt("%d\n", m.blip);
    util::writeFile(mmFile(), t);
    g_mmDirty = false;
}
// The same game process only: a blip handle carries a sequence number, so one the old copy made is either still
// that blip (left over: remove it) or gone and not handed out again this soon.
void mmLeftovers() {
    g_mmLeftoversDone = true;
    const std::vector<std::string> lines = util::readLines(mmFile());
    if (lines.size() < 2 || strtoul(lines[0].c_str(), nullptr, 10) != GetCurrentProcessId()) return;
    int removed = 0;
    for (size_t i = 1; i < lines.size(); ++i) {
        int b = atoi(lines[i].c_str());
        if (engine::blips::exists(b)) { engine::blips::remove(b); ++removed; }
    }
    if (removed) util::log("visuals: removed %d minimap blips left by the copy before a reload", removed);
    util::writeFile(mmFile(), util::fmt("%lu\n", (unsigned long)GetCurrentProcessId()));
}

void mmClear() {
    for (MapBlip& m : g_mm) engine::blips::remove(m.blip);
    const bool had = !g_mm.empty();
    g_mm.clear();
    g_mmRefused.clear();
    g_kindMemo.clear();
    g_mmNoPin.clear();
    if (had) mmWrite();
}

bool refused(const Handle& h, double now) {
    for (const Refused& r : g_mmRefused)
        if (r.h == h) return now < r.until;
    return false;
}
void refuse(const Handle& h, double now) {
    for (Refused& r : g_mmRefused)
        if (r.h == h) { r.until = now + std::min(30.0, 2.0 * ++r.times); return; }
    if (g_mmRefused.size() >= 256) g_mmRefused.erase(g_mmRefused.begin());
    g_mmRefused.push_back({h, now + 2.0, 1});
}

// A vehicle's kind from its state and its driver (police by the driver's model, or a police vehicle model).
// About five native calls, so each vehicle's answer is kept for a second (a cache as long as the blip list).
int vehicleKindNow(const VehEntry& e, const Handle& me);
int vehicleKind(const VehEntry& e, const Handle& me, double now) {
    for (KindMemo& k : g_kindMemo)
        if (k.h == e.h) {
            if (now >= k.until) { k.kind = vehicleKindNow(e, me); k.until = now + 1.0; }
            return k.kind;
        }
    if (g_kindMemo.size() >= 64) g_kindMemo.erase(g_kindMemo.begin());  // oldest first
    g_kindMemo.push_back({e.h, vehicleKindNow(e, me), now + 1.0});
    return g_kindMemo.back().kind;
}
int vehicleKindNow(const VehEntry& e, const Handle& me) {
    // Wrecked only when both agree: IS_ENTITY_DEAD alone isn't proven on vehicles in GTA VI (Kerosene used it on peds
    // only), and health is what the Vehicle ESP's health bar reads.
    if (ent::isDead(e.h) && ent::health(e.h) <= 0) return MK_WRECK;
    const Handle driver = engine::vehicle::pedInSeat(e.h, -1);
    // A dead driver: the car isn't blipped, so the driver's X is the one blip there (blips can't be layered reliably:
    // SET_BLIP_PRIORITY made blips that never drew).
    if (driver.valid() && driver != me && engine::ped::isKilled(driver)) return MK_SKIP;
    if (driver.valid() && driver != me) {
        if (!engine::ped::isKilled(driver) && hostile(driver, me, util::now())) return MK_VEH_HOSTILE;
        if (pedInfo(ent::model(driver), driver).first == POLICE) return MK_VEH_POLICE;
    }
    if (e.cat == EMERGENCY) {
        const std::string n = util::lower(e.name);
        for (const char* k : {"police", "polic", "sheriff", "trooper", "fbi", "swat", "ranger", "cop"})
            if (n.find(k) != std::string::npos) return MK_VEH_POLICE;
    }
    return MK_VEH;
}

// Every frame: point blips that stand in for a pin follow their ped or vehicle smoothly (one call each; a handful).
void mmFollow() {
    int n = 0;
    for (MapBlip& m : g_mm) {
        if (!m.follow) continue;
        if (++n > 32) break;
        engine::blips::moveTo(m.blip, ent::position(m.h));
    }
}

// After each scan: what should be on the map, from the scan's sorted lists, then the difference.
void mmSync(double now) {
    if (!engine::blips::available()) {
        if (!g_mmWarned) util::log("visuals: minimap blips need natives this game build doesn't have; off");
        g_mmWarned = true;
        return;
    }
    if (!g_mmLeftoversDone) mmLeftovers();
    if (g_mmSizeMade != S.mmSize) { mmClear(); g_mmSizeMade = S.mmSize; }  // size is set when a blip is made

    const Handle me = engine::world::player();
    const Handle mine = engine::world::playerVehicle();
    g_mmWant.clear();
    if (S.mmPeds) {
        // Hostile peds, police and bodyguards first (nearest first), then everyone else, up to Max Ped Blips: a crowd
        // never pushes a cop or an attacker off the map.
        int n = 0;
        for (int pass = 0; pass < 2; ++pass)
            for (const PedEntry& e : g_mmPeds) {  // nearest first, already within range and filtered
                if (n >= S.mmMaxPeds) break;
                const int kind = e.dead ? MK_DEAD : e.hostile ? MK_HOSTILE : e.cat == GUARD ? MK_GUARD : e.cat == POLICE ? MK_POLICE : MK_PED;
                const bool first = kind == MK_HOSTILE || kind == MK_POLICE || kind == MK_GUARD;
                if (first != (pass == 0)) continue;
                want(e.h, kind);
                ++n;
            }
    }
    if (S.mmVehicles) {
        const float range = kRanges[S.mmRange];
        int n = 0;
        for (const VehEntry& e : g_vehs) {
            if (e.d > range || n >= S.mmMaxVehs) break;
            if (e.h == mine) continue;
            const int kind = vehicleKind(e, me, now);
            if (kind == MK_SKIP || (kind == MK_WRECK && !S.mmWrecks)) continue;
            want(e.h, kind, e.cat);
            ++n;
        }
    }
    auto findWant = [](const Handle& h) -> const Want* {
        for (const Want& w : g_mmWant)
            if (w.h == h) return &w;
        return nullptr;
    };

    // Take away what's no longer wanted, looks different now, or the game removed. A pinned blip the game removed
    // while its ped is still there is made again this scan as a point blip Kerosene moves (no gap on the map).
    for (size_t i = 0; i < g_mm.size();) {
        MapBlip& m = g_mm[i];
        const Want* w = findWant(m.h);
        bool keep = w && w->look == m.look;
        if (keep && !engine::blips::exists(m.blip)) {
            keep = false;
            if (m.pinned && ent::exists(m.h)) markNoPin(m.h);
            else refuse(m.h, now);  // a point blip removed too: leave it a while
        }
        if (keep) {
            if (!m.pinned) engine::blips::moveTo(m.blip, ent::position(m.h));
            ++i;
            continue;
        }
        engine::blips::remove(m.blip);
        g_mm[i] = g_mm.back();
        g_mm.pop_back();
        g_mmDirty = true;
    }
    // Make what's missing, nearest first, a few per scan.
    int made = 0;
    for (const Want& w : g_mmWant) {
        if (made >= kMmMakePerSync || g_mm.size() >= kMaxMm) break;
        bool have = false;
        for (const MapBlip& m : g_mm)
            if (m.h == w.h) { have = true; break; }
        if (have || refused(w.h, now) || !ent::exists(w.h)) continue;
        int b = engine::blips::addAt(ent::position(w.h), w.style);  // made where it is, so it never shows elsewhere
        if (!b) { refuse(w.h, now); continue; }
        engine::blips::setIcon(b, w.icon);
        if (S.mmSize != 100) engine::blips::setScale(b, float(S.mmSize) / 100.f);
        bool pinned = w.pin && !noPin(w.h);
        if (pinned && !engine::blips::attach(b, w.h)) {
            if (!engine::blips::exists(b)) {  // the failed pin took the blip with it: make the point blip again
                b = engine::blips::addAt(ent::position(w.h), w.style);
                if (!b) { refuse(w.h, now); continue; }
                engine::blips::setIcon(b, w.icon);
                if (S.mmSize != 100) engine::blips::setScale(b, float(S.mmSize) / 100.f);
            }
            markNoPin(w.h);  // the game won't pin to this one: a point blip Kerosene moves
            pinned = false;
        }
        if (w.pulse) engine::blips::addModifier(b, kPulse);
        g_mm.push_back({w.h, b, w.look, pinned, !pinned && w.pin});
        g_mmDirty = true;
        ++made;
    }
    // ViceHook.log: how many of each kind are wanted, when that changes (at most every 5 s), for checking in game.
    static int lastCounts[MK_COUNT] = {-1};
    static double nextLog = 0;
    if (now >= nextLog) {
        int counts[MK_COUNT] = {};
        for (const Want& w : g_mmWant) ++counts[w.kind];
        if (!std::equal(counts, counts + MK_COUNT, lastCounts)) {
            std::copy(counts, counts + MK_COUNT, lastCounts);
            std::string t;
            for (int k = 0; k < MK_COUNT; ++k)
                if (counts[k]) t += util::fmt("%s%s %d", t.empty() ? "" : ", ", kMmKinds[k].title, counts[k]);
            int moved = 0;
            for (const MapBlip& m : g_mm) moved += !m.pinned;
            util::log("visuals: minimap blips: %s (%d on the map, %d moved by Kerosene)", t.empty() ? "none wanted" : t.c_str(),
                      int(g_mm.size()), moved);
            nextLog = now + 5.0;
        }
    }
    // The leftovers file: only for a hot reload, so every 5 s at most.
    if (g_mmDirty && now >= g_mmNextWrite) {
        mmWrite();
        g_mmNextWrite = now + 5.0;
    }
}

const char* compass(float deg) {  // GTA heading: 0 north, counter-clockwise
    static const char* const k[] = {"N", "NW", "W", "SW", "S", "SE", "E", "NE"};
    return k[int(std::fmod(deg + 22.5f + 360.f, 360.f) / 45.f) % 8];
}

void drawInfo(Vec3 me, const Handle& player) {
    std::vector<std::string> lines;
    if (S.infoCoords) lines.push_back(util::fmt("X %.1f  Y %.1f  Z %.1f", me.x, me.y, me.z));
    if (S.infoHeading) {
        const float deg = std::fmod(ent::heading(player) * 57.29578f + 360.f, 360.f);
        lines.push_back(util::fmt("%s %.0f° %s", i18n::tr("Heading").c_str(), deg, compass(deg)));
    }
    if (S.infoSpeed) {
        const Handle v = engine::world::playerVehicle();
        const float mps = ent::speed(v.valid() ? v : player);
        lines.push_back(util::fmt("%s %.0f %s", i18n::tr("Speed").c_str(), mps * (S.infoUnits == 0 ? 2.2369363f : 3.6f), kUnitNames[S.infoUnits]));
    }
    if (S.infoTime) {
        int hh = 0, mm = 0;
        engine::world::clock(&hh, &mm);
        lines.push_back(util::fmt("%s %02d:%02d", i18n::tr("Time").c_str(), hh, mm));
    }
    if (S.infoFps) lines.push_back(util::fmt("%s %.0f", i18n::tr("FPS").c_str(), g_fps));
    if (S.infoWanted) lines.push_back(util::fmt("%s %d", i18n::tr("Wanted").c_str(), engine::world::wantedLevel()));
    if (S.infoCounts) {
        int p = 0, v = 0;
        for (const PedEntry& e : g_peds) p += e.d <= float(S.pedDist);
        for (const VehEntry& e : g_vehs) v += e.d <= float(S.vehDist);
        lines.push_back(util::fmt("Peds %d  Vehicles %d", p, v));
    }
    if (lines.empty()) return;
    const float size = textSize(), line = size * 1.35f, pad = ui::PY(8);
    float w = 0;
    for (const std::string& l : lines) w = std::max(w, textW(l, size));
    w += ui::PX(20);
    const float h = line * float(lines.size()) + pad;
    float x = 1.f - w - 0.020f / ui::winAspect(), y = 0.050f;
    if (S.infoPlace == 1) y = 0.950f - h;
    if (S.infoPlace == 2) { x = 0.5f - w * 0.5f; y = 0.020f; }
    if (S.infoPlace == 3) { x = 0.5f - w * 0.5f; y = 0.975f - h; }
    // Stack under / over the radar when they share a corner.
    if (S.radar && (S.infoPlace == 0 || S.infoPlace == 1) && S.radarPlace == S.infoPlace) {
        float rx, ry, rw, rh;
        radarRect(&rx, &ry, &rw, &rh);
        x = rx + rw - w;
        y = S.infoPlace == 0 ? ry + rh + ui::PY(8) : ry - h - ui::PY(8);
    }
    const float a = baseAlpha();
    ui::rect(x, y, w, h, alpha(0x0A0713FF, 0.78f * a));
    ui::rect(x, y, ui::PX(2), h, alpha(ui::accent(), a));
    for (size_t i = 0; i < lines.size(); ++i)
        ui::text(lines[i], x + ui::PX(10), y + pad * 0.5f + line * (float(i) + 0.5f), size, alpha(0xFFFFFFFF, a), 0);
}

bool anyOn() { return S.ped || S.veh || S.wp || S.ch || S.radar || S.info || S.mm; }
std::vector<std::string> names(const char* const* a, int n) { return std::vector<std::string>(a, a + n); }
}  // namespace

// ---- public -------------------------------------------------------------------------------------
void load() {
    util::Ini ini;
    if (ini.load(iniPath())) {
        for (const BoolKey& b : boolKeys()) *b.v = ini.geti(b.key, *b.v ? 1 : 0) != 0;
        for (const IntKey& i : intKeys()) *i.v = std::max(i.mn, std::min(i.mx, ini.geti(i.key, *i.v)));
    }
    if (S.hideCapture) ui::hideFromCapture(true);
}

void dumpMinimap() {
    const Handle me = engine::world::player();
    if (!me.valid()) return util::log("mmdump: no player");
    const Vec3 at = ent::position(me);
    int known = 0, police = 0;
    for (const Handle& p : g_knownPeds) {
        ++known;
        if (!ent::exists(p)) continue;
        const auto info = pedInfo(ent::model(p), p);
        if (info.first != POLICE) continue;
        ++police;
        const MapBlip* rec = nullptr;
        for (const MapBlip& m : g_mm)
            if (m.h == p) rec = &m;
        bool inList = false;
        for (const PedEntry& e : g_mmPeds) inList = inList || e.h == p;
        util::log("mmdump: police %llX:%llX %s %.0f m, killed %d, in vehicle %d, combat %d, in minimap list %d, blip %d%s%s",
                  (unsigned long long)p.a, (unsigned long long)p.b, info.second.c_str(), engine::dist(ent::position(p), at),
                  engine::ped::isKilled(p) ? 1 : 0, engine::ped::inAnyVehicle(p) ? 1 : 0, engine::ped::inCombatWith(p, me) ? 1 : 0,
                  inList ? 1 : 0, rec ? rec->blip : 0, rec ? (rec->pinned ? " pinned" : " moved") : "",
                  rec ? (engine::blips::exists(rec->blip) ? " exists" : " GONE") : "");
    }
    int policeVeh = 0;
    for (const KindMemo& k : g_kindMemo) policeVeh += k.kind == MK_VEH_POLICE;
    util::log("mmdump: %d peds known (%d police), %d vehicles known (%d police vehicles), %d in the minimap ped list, %d blips, "
              "%d refused, %d not pinnable, Police & Law filter %s, peds %s, vehicles %s, range %.0f m",
              known, police, int(g_knownVehs.size()), policeVeh, int(g_mmPeds.size()), int(g_mm.size()), int(g_mmRefused.size()),
              int(g_mmNoPin.size()), S.pedCat[POLICE] ? "on" : "OFF", S.mmPeds ? "on" : "off", S.mmVehicles ? "on" : "off",
              kRanges[S.mmRange]);
}

void reset() {
    const bool had = anyOn() || S.hideCapture;
    S.ped = S.veh = S.wp = S.ch = S.radar = S.info = S.mm = false;
    mmClear();
    if (S.hideCapture) { S.hideCapture = false; ui::hideFromCapture(false); }
    g_peds.clear();
    g_vehs.clear();
    g_knownPeds.clear();
    g_knownVehs.clear();
    if (had) save();
}

void tick(double now) {
    ++g_frames;
    if (now - g_fpsSince >= 0.5) {
        g_fps = g_fpsSince > 0 ? float(g_frames / (now - g_fpsSince)) : 0.f;
        g_frames = 0;
        g_fpsSince = now;
    }
    if (!S.mm && !g_mm.empty()) mmClear();
    // Once per load, 10 s in (in game, past loading): blips a copy unloaded by a hot reload left on the map.
    static const double loadedAt = now;
    if (!g_mmLeftoversDone && now - loadedAt > 10.0 && engine::world::player().valid()) {
        if (util::fileExists(mmFile()) && engine::blips::available()) mmLeftovers();
        g_mmLeftoversDone = true;
    }
    if (!anyOn()) return;
    const Handle me = engine::world::player();
    if (!me.valid() || me != g_lastPlayer || ent::isDead(me)) {
        g_lastPlayer = me;
        g_readySince = -1;
        mmClear();  // dying, respawning and switching character: start the map again once settled
        g_peds.clear();
        g_vehs.clear();
        g_knownPeds.clear();
        g_knownVehs.clear();
        return;
    }
    if (g_readySince < 0) g_readySince = now;
    if (now - g_readySince < kSettle) return;
    if (now >= g_nextScan) {
        g_nextScan = now + 0.25;
        scan();
        if (S.mm) {
            if (ui::hidden() && !S.showInClean) mmClear();  // Clean Recording Mode: off the map too
            else mmSync(now);
        }
    } else if (S.mm && !g_mm.empty()) {
        mmFollow();
    }
}

void draw() {
    if (!anyOn() || g_readySince < 0 || util::now() - g_readySince < kSettle) return;
    if (ui::hidden() && !S.showInClean) return;
    const Handle me = engine::world::player();
    if (!me.valid()) return;
    const Vec3 at = ent::position(me);
    if (S.veh) drawVehicles(at);
    if (S.ped) drawPeds(at);
    if (S.wp) drawWaypoint(at);
    if (S.radar) drawRadar(at);
    if (S.info) drawInfo(at, me);
    if (S.ch) drawCrosshair();
}

int buildMenu() {
    auto sv = [] { save(); };
    auto colours = names(kColourNames, kColourCount);

    const int pedM = ui::create("Ped ESP");
    ui::get(pedM)
        .toggle("Show Peds", &S.ped, "Boxes, labels and health over the peds around you that pass the filters below.", sv)
        .integer("Max Distance", &S.pedDist, 10, 500, 10, "%d m", "Peds further away are not drawn. The game only has peds loaded within a few hundred metres, so very far settings find no more.", sv)
        .integer("Max Peds Drawn", &S.pedMax, 1, 64, 1, "%d", "Only the nearest this many are drawn.", sv)
        .toggle("Police & Law", &S.pedCat[POLICE], "Show police, security and other law peds.", sv)
        .toggle("Gangs", &S.pedCat[GANG], "Show gang members.", sv)
        .toggle("Civilians & Workers", &S.pedCat[CIVIL], "Show ambient people and service workers.", sv)
        .toggle("Animals", &S.pedCat[ANIMAL], "Show animals: birds, dogs, fish and any other ped the game says isn't human.", sv)
        .toggle("Story Characters", &S.pedCat[STORY], "Show story characters.", sv)
        .toggle("Other Peds", &S.pedCat[OTHER], "Mission peds and people not in the lists.", sv)
        .toggle("Your Bodyguards", &S.pedCat[GUARD], "Show the guards from the Bodyguards page.", sv)
        .toggle("Only Hostile", &S.pedHostileOnly, "Only peds fighting you.", sv)
        .toggle("Include Dead", &S.pedDead, "Also draw dead peds.", sv)
        .toggle("Include Peds In Vehicles", &S.pedInVehicles, "Also draw drivers and passengers.", sv)
        .list("Box", &S.pedBox, names(kBoxNames, 3), "A full box, corner brackets or none.", sv)
        .toggle("Type", &S.pedType, "Police, Gang, Civilian... above the box (and \"hostile\" when fighting you).", sv)
        .toggle("Model Name", &S.pedName, "The ped's model name, when it's in the list.", sv)
        .toggle("Distance", &S.pedDistance, "Metres from you, beside the type.", sv)
        .toggle("Health Bar", &S.pedHealth, "Green to red, left of the box.", sv)
        .toggle("Tracer", &S.pedTracer, "A dotted line from the screen edge to the ped (origin in Colours & Style).", sv)
        .toggle("Head Dot", &S.pedHead, "A dot at the head.", sv)
        .toggle("Off-Screen Threat Arrows", &S.pedArrows, "Hostile peds you can't see show as a marker at the screen edge, toward them.", sv);

    const int vehM = ui::create("Vehicle ESP");
    ui::get(vehM)
        .toggle("Show Vehicles", &S.veh, "Boxes and labels over the vehicles around you that pass the filters below (not yours).", sv)
        .integer("Max Distance", &S.vehDist, 10, 500, 10, "%d m", "Vehicles further away are not drawn.", sv)
        .integer("Max Vehicles Drawn", &S.vehMax, 1, 48, 1, "%d", "Only the nearest this many are drawn.", sv)
        .toggle("Cars, SUVs & Trucks", &S.vehCat[CARS], "Every road vehicle not listed below.", sv)
        .toggle("Motorcycles & Bicycles", &S.vehCat[BIKES], "Two wheels.", sv)
        .toggle("Helicopters & Planes", &S.vehCat[AIR], "Aircraft.", sv)
        .toggle("Boats", &S.vehCat[BOATS], "Boats.", sv)
        .toggle("Emergency & Military", &S.vehCat[EMERGENCY], "Police cars, ambulances, fire trucks, military.", sv)
        .toggle("Trailers & Trains", &S.vehCat[TRAILERS], "Trailers, trains and carriages.", sv)
        .list("Box", &S.vehBox, names(kBoxNames, 3), "A full box, corner brackets or none. Sized by the kind of vehicle and turned with it.", sv)
        .toggle("Name", &S.vehName, "The vehicle's name.", sv)
        .toggle("Distance", &S.vehDistance, "Metres from you.", sv)
        .toggle("Health Bar", &S.vehHealth, "The vehicle's body health.", sv)
        .toggle("Tracer", &S.vehTracer, "A dotted line from the screen edge to the vehicle.", sv);

    const int wpM = ui::create("Waypoint Marker");
    ui::get(wpM)
        .toggle("Show Waypoint", &S.wp, "A marker in the world where your map waypoint is.", sv)
        .toggle("Distance", &S.wpDistance, "How far away it is.", sv)
        .toggle("Off-Screen Arrow", &S.wpArrow, "When it's behind you or off screen, a marker at the screen edge points to it.", sv);

    const int chM = ui::create("Crosshair");
    ui::get(chM)
        .toggle("Show Crosshair", &S.ch, "Your own crosshair in the middle of the screen.", sv)
        .list("Style", &S.chStyle, names(kChStyleNames, 5), "Dot, cross, cross with a dot, T-shape or square.", sv)
        .integer("Size", &S.chSize, 1, 30, 1, "%d px", "Arm length.", sv)
        .integer("Thickness", &S.chThick, 1, 6, 1, "%d px", "Line thickness.", sv)
        .integer("Gap", &S.chGap, 0, 16, 1, "%d px", "Space in the middle.", sv)
        .toggle("Outline", &S.chOutline, "A dark edge so it shows on bright scenes.", sv)
        .toggle("Only When Aiming", &S.chAiming, "Only while you aim a weapon (IS_PLAYER_FREE_AIMING, not yet verified in GTA VI).", sv).exp();

    auto labels = [](const GameName* t, int n) {
        std::vector<std::string> v;
        for (int i = 0; i < n; ++i) v.push_back(t[i].label);
        return v;
    };
    const auto styles = labels(kBlipStyles, kBlipStyleCount), icons = labels(kBlipIcons, kBlipIconCount);
    auto refreshed = [] { mmClear(); save(); };  // made again with the new look on the next scan

    // One page per kind: the game's style (colour and size), the icon, and a pulse.
    // A change re-makes those blips within a second (their look no longer matches).
    const int lookM = ui::create("Blip Look");
    for (int k = 0; k < MK_COUNT; ++k) {
        Settings::Look& L = S.mmLook[k];
        const int page = ui::create(kMmKinds[k].title);
        ui::get(page)
            .list("Style", &L.style, styles,
                  "The game's own blip style: its colour, size and default icon (colours as the game's blip data has them).", sv)
            .list("Icon", &L.icon, icons,
                  kMmKinds[k].vehicle ? "The icon on the map. Car, Boat, Plane picks by the vehicle's type. Style's Own keeps the style's."
                                      : "The icon on the map. X is the game's dead-ped icon. Style's Own keeps the style's.", sv)
            .toggle("Pulse", &L.pulse, "The blip pulses (the game's blip_modifier_pulse_forever; not yet tested in game).", sv).exp();
        ui::get(lookM).link(kMmKinds[k].title, page, kMmKinds[k].desc, {});
        const int kk = k;
        ui::get(lookM).val([kk] {
            const Settings::Look& l = S.mmLook[kk];
            std::string v = kBlipStyles[std::max(0, std::min(kBlipStyleCount - 1, l.style))].label;
            v = v.substr(0, v.find(" ("));
            if (l.icon > 0) v += std::string(", ") + kBlipIcons[std::min(kBlipIconCount - 1, l.icon)].label;
            return v;
        });
    }
    ui::get(lookM).integer("Blip Size", &S.mmSize, 50, 200, 10, "%d%%",
                           "Size of all of Kerosene's blips (SET_BLIP_SCALE; not yet tested in game). 100% is each style's own size.",
                           refreshed).exp();

    const int mmM = ui::create("Game Minimap Blips");
    ui::get(mmM)
        .toggle("Show On Game Minimap", &S.mm,
                "Puts the peds and vehicles around you on the game's own minimap and pause map, as the game's blips, "
                "following them. Uses the Ped ESP and Vehicle ESP type filters. They are part of the game's picture: "
                "Hide From Capture can't hide them, Clean Recording Mode takes them off.", sv).exp()
        .toggle("Peds", &S.mmPeds, "A blip on each ped that passes the Ped ESP type filters. Peds in a vehicle show as the vehicle's blip while Vehicles is on.", sv)
        .toggle("Vehicles", &S.mmVehicles, "A blip on each vehicle that passes the Vehicle ESP filters (not yours), coloured by its driver: police, hostile.", sv)
        .toggle("Dead Peds", &S.mmDead, "Dead peds get the Dead look (an X) instead of disappearing.", sv)
        .toggle("Wrecked Vehicles", &S.mmWrecks, "Destroyed vehicles get the Wrecked Vehicles look.", sv)
        .toggle("Only Hostile Peds", &S.mmHostileOnly, "Only peds fighting you.", sv)
        .list("Range", &S.mmRange, names(kRangeNames, 4), "How far from you blips are kept.", sv)
        .integer("Max Ped Blips", &S.mmMaxPeds, 1, 40, 1, "%d", "The nearest this many peds get a blip.", sv)
        .integer("Max Vehicle Blips", &S.mmMaxVehs, 1, 30, 1, "%d", "The nearest this many vehicles get a blip.", sv)
        .link("Blip Look", lookM, "Style (colour) and icon for people, police, hostile, bodyguards, dead, and each kind of vehicle.")
        .info("Blips On The Map", "How many blips Kerosene has on the game's map now.",
              [] { return S.mm ? util::fmt("%d", int(g_mm.size())) : std::string("Off"); })
        .action("Refresh Blips", "Takes Kerosene's blips off the map; they come back on the next scan.", [] { mmClear(); });

    const int radarOvM = ui::create("Overlay Radar");
    ui::get(radarOvM)
        .toggle("Show Overlay Radar", &S.radar, "Kerosene's own square radar with the peds, vehicles and waypoint around you.", sv)
        .list("Position", &S.radarPlace, names(kCornerNames, 4), "Which corner it sits in.", sv)
        .list("Size", &S.radarSize, names(kRadarSizeNames, 3), "How big it is.", sv)
        .list("Range", &S.radarRange, names(kRangeNames, 4), "Distance from the centre to the edge.", sv)
        .toggle("Turn With Camera", &S.radarRotate, "On: up is where you look. Off: north is up.", sv)
        .toggle("Peds", &S.radarPeds, "Peds as dots, with the Ped ESP filters and colours.", sv)
        .toggle("Vehicles", &S.radarVehicles, "Vehicles as small bars, with the Vehicle ESP filters.", sv)
        .toggle("Waypoint", &S.radarWaypoint, "Your waypoint, held on the edge when it's out of range.", sv);

    const int radarM = ui::create("Radar");
    ui::get(radarM)
        .toggle("Game Minimap Blips", &S.mm, "The peds and vehicles around you as blips on the game's own minimap and pause map.", sv).exp()
        .link("Game Minimap Settings", mmM, "What gets a blip, how far, how many, and how they look.")
        .toggle("Overlay Radar", &S.radar, "Kerosene's own square radar, drawn over the game.", sv)
        .link("Overlay Radar Settings", radarOvM, "Position, size, range, rotation and what it shows.");

    const int infoM = ui::create("Info Panel");
    ui::get(infoM)
        .toggle("Show Info Panel", &S.info, "A small panel with the lines below.", sv)
        .list("Position", &S.infoPlace, names(kInfoPlaceNames, 4), "Where it sits. In the radar's corner it stacks with the radar.", sv)
        .toggle("Coordinates", &S.infoCoords, "X, Y, Z.", sv)
        .toggle("Heading", &S.infoHeading, "Degrees and compass direction.", sv)
        .toggle("Speed", &S.infoSpeed, "Yours, or your vehicle's.", sv)
        .list("Speed Units", &S.infoUnits, names(kUnitNames, 2), "mph or km/h.", sv)
        .toggle("Game Time", &S.infoTime, "The in-game clock.", sv)
        .toggle("FPS", &S.infoFps, "Frames per second.", sv)
        .toggle("Wanted Level", &S.infoWanted, "Your stars. EXP: the engine reads them with the player index, which the native table disputes; compare with the HUD.", sv).exp()
        .toggle("Nearby Counts", &S.infoCounts, "Peds and vehicles within the ESP distances that pass the filters.", sv);

    const int styleM = ui::create("Colours & Style");
    ui::get(styleM)
        .list("Text Size", &S.textSize, names(kTextNames, 3), "Labels on the ESP, radar and info panel.", sv)
        .integer("Line Thickness", &S.thick, 1, 4, 1, "%d px", "Boxes and tracers.", sv)
        .integer("Opacity", &S.opacity, 20, 100, 5, "%d%%", "How solid everything is drawn.", sv)
        .toggle("Outline", &S.outline, "Dark edges behind boxes and text so they read on any background.", sv)
        .toggle("Fade With Distance", &S.fade, "Further things are drawn fainter.", sv)
        .list("Tracer Origin", &S.tracerFrom, names(kTracerNames, 3), "Where tracers start.", sv)
        .list("Police", &S.colPed[POLICE], colours, "Colour for police and law.", sv)
        .list("Gangs", &S.colPed[GANG], colours, "Colour for gang members.", sv)
        .list("Civilians", &S.colPed[CIVIL], colours, "Colour for ambient people and workers.", sv)
        .list("Animals", &S.colPed[ANIMAL], colours, "Colour for animals.", sv)
        .list("Story Characters", &S.colPed[STORY], colours, "Colour for story characters.", sv)
        .list("Other Peds", &S.colPed[OTHER], colours, "Colour for everyone else.", sv)
        .list("Bodyguards", &S.colPed[GUARD], colours, "Colour for your bodyguards.", sv)
        .list("Hostile", &S.colHostile, colours, "Any ped fighting you, whatever its type.", sv)
        .list("Vehicles", &S.colVeh, colours, "Colour for vehicles.", sv)
        .list("Waypoint", &S.colWaypoint, colours, "Colour for the waypoint marker.", sv)
        .list("Crosshair", &S.colCrosshair, colours, "Colour for the crosshair.", sv)
        .list("Radar Frame", &S.colRadar, colours, "Colour for the radar's edge and your marker.", sv);

    const int recM = ui::create("Recording & Capture");
    ui::get(recM)
        .toggle("Hide From Capture", &S.hideCapture,
                "You still see the menu and visuals, but screen recordings, display capture (OBS), screenshots and screen "
                "sharing don't. Windows 10 2004 or later. OBS Game Capture never records Kerosene anyway: it draws in its own window.",
                [] { ui::hideFromCapture(S.hideCapture); save(); })
        .exp()
        .val([] {
            const int st = ui::captureState();
            if (!S.hideCapture) return std::string();
            return i18n::tr(st == 1 ? "Hidden" : st == -1 ? "Refused" : "Waiting");
        })
        .toggle("Show In Clean Mode", &S.showInClean,
                "Keep drawing the visuals while Clean Recording Mode is on. Use it with Hide From Capture, or they will be recorded.", sv)
        .info("Clean Recording Mode", "Hides everything Kerosene draws (menu closed). Switch it with its hotkey or in Creator & Freecam.",
              [] { return std::string(ui::settings.cleanMode ? "On" : "Off") + "  (" + ui::keyName(ui::hotkey(ui::Hotkey::CleanMode)) + ")"; });

    const int id = ui::create("Visuals");
    ui::get(id)
        .link("Ped ESP", pedM, "Boxes, type, name, distance, health and tracers over the peds you choose.")
        .link("Vehicle ESP", vehM, "Boxes, names and distance over the vehicles you choose.")
        .link("Waypoint Marker", wpM, "Your map waypoint in the world, with distance.")
        .link("Crosshair", chM, "Your own crosshair: style, size, gap, colour.")
        .link("Radar", radarM, "Peds and vehicles on the game's own minimap as blips, and Kerosene's overlay radar.")
        .link("Info Panel", infoM, "Coordinates, heading, speed, game time, FPS.")
        .link("Colours & Style", styleM, "Colours by type, text size, thickness, opacity.")
        .link("Recording & Capture", recM, "Hide From Capture, and visuals in Clean Recording Mode.")
        .action("Turn All Visuals Off", "Switches every visual off (your settings stay).", [] {
            const bool cap = S.hideCapture;
            reset();
            if (cap) { S.hideCapture = true; ui::hideFromCapture(true); save(); }  // capture choice isn't a visual
            util::notify("Visuals off");
        });
    return id;
}

}  // namespace visuals
