// Kerosene - Auto Drive: the vehicle you're driving takes you somewhere by itself.
//
// 0.11.0, from akarakalp's pull request #94 (cars checked in game by its author; boats, helicopters and planes not yet).
// Changes from #94: arriving where the game itself clears the waypoint (as GTA does on arrival) is an arrival, not
// "the waypoint was removed" with the car left rolling at speed; a pad takes the wheel back too (left stick or either
// trigger), not only the keyboard; Turn Everything Off and Unload stop it (the game's drive task outlived Kerosene);
// saving speed and style keeps settings.ini's header; Drive to Saved Location shows live distances.
//
// The player ped gets the game's own drive task (TASK_VEHICLE_DRIVE_TO_COORD, the call Menyoo's Auto Drive uses in GTA V)
// with a cruise speed and a driving style: the game's own driver AI does the driving. The natives are in this build's
// table, but their arguments are GTA V's. Everything it starts it also stops: on arrival, when you press a driving key,
// leave the vehicle, change vehicles, die, or press the hotkey / Stop again.
//
// A car goes to the road node nearest the target (a point off the road left the task circling), slows down on the last
// stretch and rolls to a stop. Standing still behind another vehicle (a red light, a queue) is waiting, not stuck; stuck
// with nothing behind, it backs up a little before it tries again. Speed and style apply at once while driving and are
// kept in settings.ini (auto_drive_speed, auto_drive_style). Targets: the map waypoint (followed when you move it), a
// saved location, or any of the named places; or none (Cruise Around: TASK_VEHICLE_DRIVE_WANDER). Boats
// (TASK_BOAT_MISSION), helicopters (TASK_HELI_MISSION, lands at the end) and planes (TASK_PLANE_MISSION) get the game's
// own pilot tasks with GTA V's arguments: not yet checked in game (the menu says so).
// UI fiber (vehicles::tick, menu actions, the hotkey).
#include "kerosene.h"

namespace vautodrive {
namespace {
// GTA V driving-style flags (the task's int). Unverified in GTA VI: if a style misbehaves, the log line says which.
// GTA V's bits used here: 256 go off-road when avoiding, 512 drive into oncoming traffic, 262144 use shortcut links,
// 2097152 use switched-off nodes (dirt tracks, closed roads), 4194304 prefer a navmesh route (across open ground).
struct Style { const char* name; int flags; float aggression; bool road; };
const Style kStyles[] = {
    {"Calm (obeys traffic)", 786603, 0.0f, true},                        // stops at lights, keeps to its lane
    {"Fast (avoids traffic)", 786468, 0.5f, true},                       // overtakes and goes round traffic, ignores lights
    {"Aggressive (rushed)", 1074528293 | 256 | 512 | 2097152, 1.0f, true},  // as fast as it can, cuts through, dirt tracks too
    {"Off-Road (shortest way)", 786468 | 256 | 512 | 2097152 | 4194304, 1.0f, false},  // straight at it, across fields
};
constexpr int kStyleCount = int(sizeof kStyles / sizeof *kStyles);
constexpr float kArrive = 15.f;      // metres (flat) from the destination: you're there (cars, boats)
constexpr float kArriveAir = 60.f;   // aircraft: close enough to land / hand back
constexpr float kSlowDown = 80.f;    // the last stretch: no faster than kSlowKmh
constexpr int kSlowKmh = 40;
constexpr int kPlaneMinKmh = 250;    // below this a plane stalls
constexpr float kRetarget = 25.f;    // the waypoint moved this far: go to the new one
constexpr float kSnapMax = 120.f;    // a road node further than this from the target isn't used
constexpr double kCheckEvery = 0.25;
constexpr double kGrace = 1.0;       // driving keys are ignored this long after the start (the key that started it)
// Standing still this long while far away: back up, then the task again. Calm waits at red lights and in traffic, so it
// gets much longer (4 s backed it up at every light in the first test).
constexpr double kStuckAfter = 8.0;
constexpr double kStuckAfterCalm = 25.0;
constexpr double kReverseFor = 1.5;
constexpr double kQueueMax = 45.0;  // behind another vehicle: waited this long, the task is given again (no reversing)
constexpr int kMaxRetries = 5;
constexpr double kLandFor = 40.0;    // a helicopter gets this long to land

constexpr uint64_t kClosestNode = 0x34DBCCABDC3002B3ull;
constexpr uint64_t kDriverAbility = 0xFBD03A3C4E6A0057ull;
constexpr uint64_t kDriverAggression = 0x35EFB1C358CE09F7ull;
constexpr uint64_t kWander = 0x62CC82FFB7FEBD6Aull;
constexpr uint64_t kBoatMission = 0xED8319C0EA379FECull;
constexpr uint64_t kHeliMission = 0x785D414B252FD61Eull;
constexpr uint64_t kPlaneMission = 0xAB17C477DC8FC32Eull;
constexpr int kMissionGoto = 4, kMissionLand = 20;  // GTA V's eVehicleMission

enum class Kind { Car, Boat, Heli, Plane };
enum class Target { Waypoint, Fixed, Wander };
enum class Phase { Off, Driving, Reversing, Stopping, Landing };

Phase g_phase = Phase::Off;
Kind g_kind = Kind::Car;
Target g_target = Target::Waypoint;
std::string g_label;                       // the place's name (Fixed)
int g_speedKmh = 90;
int g_style = 0;
int g_savedSpeed = -1, g_savedStyle = -1;  // what settings.ini has
bool g_loaded = false;
bool g_slow = false;                       // on the last stretch (cruise speed lowered)
Vehicle g_car;
Vector3 g_wp{};                            // the target: the waypoint or the place
Vector3 g_dest{};                          // where the task goes: the road node nearest it (cars), else the target
double g_next = 0, g_since = 0, g_stillSince = -1, g_phaseUntil = 0;
int g_retries = 0;
std::string g_query;                       // Drive to a Place: what you typed
int g_savedMenu = -1, g_placesMenu = -1;

std::wstring iniPath() { return util::dataDir() + L"settings.ini"; }

void loadSettings() {
    if (g_loaded) return;
    g_loaded = true;
    util::Ini ini;
    if (ini.load(iniPath())) {
        g_speedKmh = std::max(30, std::min(200, ini.geti("auto_drive_speed", g_speedKmh)));
        g_style = std::max(0, std::min(kStyleCount - 1, ini.geti("auto_drive_style", g_style)));
    }
    g_savedSpeed = g_speedKmh;
    g_savedStyle = g_style;
}

void saveSettings() {
    if (g_speedKmh == g_savedSpeed && g_style == g_savedStyle) return;
    util::Ini ini;
    ini.load(iniPath());  // keep everything else
    ini.seti("auto_drive_speed", g_speedKmh);
    ini.seti("auto_drive_style", g_style);
    if (ini.save(iniPath(), "# Kerosene settings (written by the menu; safe to edit while the game is closed)\n")) {
        g_savedSpeed = g_speedKmh;
        g_savedStyle = g_style;
        settingsm::save();  // puts settings.ini's own header back (it keeps the auto_drive_* keys)
    }
}

const Style& style() { return kStyles[std::max(0, std::min(g_style, kStyleCount - 1))]; }

float flatDist(Vector3 a, Vector3 b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

bool driving(const Ped& me, const Vehicle& v) {
    return game::exists(v) && VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, -1) == me;
}

bool waypointNow(Vector3* out) {
    if (!HUD::IS_WAYPOINT_ACTIVE()) return false;
    *out = MAP::_GET_WAYPOINT_COORDS();
    return std::isfinite(out->x) && std::isfinite(out->y);
}

// What the vehicle is, from Kerosene's model list (its category) and the game's boat check.
Kind kindOf(const Vehicle& v) {
    const uint64_t key = game::modelOf(v);
    if (const models::Model* m = models::find(models::VEHICLES, key)) {
        if (m->category == "Helicopters") return Kind::Heli;
        if (m->category == "Planes") return Kind::Plane;
        if (m->category == "Boats") return Kind::Boat;
    }
    if (game::modelIsBoat(key)) return Kind::Boat;
    return Kind::Car;
}

const char* kindName(Kind k) {
    switch (k) {
        case Kind::Boat: return "Boat";
        case Kind::Heli: return "Helicopter";
        case Kind::Plane: return "Plane";
        default: return "Car";
    }
}

bool air() { return g_kind == Kind::Heli || g_kind == Kind::Plane; }

// The road node nearest the target (the drive task keeps to roads: a point off them it can't reach). The waypoint's
// height is often 0 (the map has none), so the probe tries it at the car's height too.
Vector3 roadNear(const Vector3& wp, float carZ) {
    if (!game::nativeOk(kClosestNode)) return wp;
    Vector3 best = wp;
    float bestD = kSnapMax;
    for (float z : {wp.z, carZ}) {
        alignas(16) float pos[8] = {};
        alignas(16) float hdg[4] = {};
        const Vector3 probe = game::vec(wp.x, wp.y, z);
        if (!PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(probe, reinterpret_cast<Any>(pos), reinterpret_cast<Any>(hdg), 1, 3.0f, FALSE))
            continue;
        if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) continue;
        const Vector3 node = game::vec(pos[0], pos[1], pos[2]);
        const float d = flatDist(node, wp);
        if (d < bestD) bestD = d, best = node;
    }
    return best;
}

float cruise() {
    int kmh = g_slow ? std::min(g_speedKmh, kSlowKmh) : g_speedKmh;
    if (g_kind == Kind::Plane) kmh = std::max(kmh, kPlaneMinKmh);
    return float(kmh) / 3.6f;
}

float arriveAt() { return air() ? kArriveAir : kArrive; }

void giveTask(const Ped& me, const Vehicle& v) {
    const Style& s = style();
    const float speed = cruise();
    const Vector3 zero{};
    if (game::nativeOk(kDriverAbility)) PED::SET_DRIVER_ABILITY(me, 1.0f);
    if (game::nativeOk(kDriverAggression)) PED::SET_DRIVER_AGGRESSIVENESS(me, s.aggression);
    if (air() || g_kind == Kind::Boat) VEHICLE::SET_VEHICLE_ENGINE_ON(v, TRUE, TRUE, FALSE);
    if (g_target == Target::Wander) {
        TASK::TASK_VEHICLE_DRIVE_WANDER(me, v, speed, Hash(s.flags), FALSE);
        TASK::SET_DRIVE_TASK_CRUISE_SPEED(me, speed);
        util::log("autodrive: cruising around at %.0f km/h, style %s (%d)", speed * 3.6f, s.name, s.flags);
        return;
    }
    switch (g_kind) {
        case Kind::Boat:
            TASK::TASK_BOAT_MISSION(me, v, Entity(), Entity(), g_dest, kMissionGoto, speed, Hash(s.flags), arriveAt() * 0.5f, 0);
            break;
        case Kind::Heli:
            // GTA V: mission, speed, radius, heading (-1: any), max height, min height, slow-down distance / flags.
            TASK::TASK_HELI_MISSION(me, v, Entity(), Entity(), g_dest, kMissionGoto, speed, 20.f, -1.f, 150, 40.f, 0, zero, zero);
            break;
        case Kind::Plane:
            TASK::TASK_PLANE_MISSION(me, v, Entity(), Entity(), game::vec(g_dest.x, g_dest.y, g_dest.z + 150.f), kMissionGoto, speed,
                                     50.f, -1.f, 300, zero, zero);
            break;
        default:
            TASK::TASK_VEHICLE_DRIVE_TO_COORD(me, v, g_dest, speed, 1, 0, s.flags, kArrive * 0.5f, -1.f);
            TASK::SET_DRIVE_TASK_DRIVING_STYLE(me, Hash(s.flags));
            TASK::SET_DRIVE_TASK_CRUISE_SPEED(me, speed);
            break;
    }
    util::log("autodrive: %s to %.0f, %.0f, %.0f (target %.0f, %.0f) at %.0f km/h, style %s (%d)", kindName(g_kind), g_dest.x, g_dest.y,
              g_dest.z, g_wp.x, g_wp.y, speed * 3.6f, s.name, s.flags);
}

void setTarget(const Vector3& wp, const Vector3& carAt) {
    g_wp = wp;
    g_dest = g_kind == Kind::Car && style().road ? roadNear(wp, carAt.z) : wp;
    g_slow = false;
}

void end(const char* why) {
    if (g_phase == Phase::Off) return;
    g_phase = Phase::Off;
    const Ped me = game::me();
    if (game::exists(me)) TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);  // not _IMMEDIATELY: that would pull you out of the seat
    g_car = Vehicle();
    if (why && *why) util::notify(why);
}

// Another vehicle within 4.5 m of this point (the spot just ahead of or behind the car).
bool vehicleNear(const Vector3& p) {
    for (const Vehicle& o : game::nearbyVehicles(25.f, 24))
        if (game::dist(game::coords(o), p) < 4.5f) return true;
    return false;
}

// You're driving: a driving key, or on a pad the left stick or either trigger.
bool driveKeyDown() {
    static const int keys[] = {'W', 'A', 'S', 'D', VK_SPACE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT};
    for (int k : keys) if (ui::keyDown(k)) return true;
    util::Pad pad{};
    if (util::padState(&pad)) {
        constexpr int kStick = 16000, kTrigger = 60;  // well past the dead zone: a resting stick or finger isn't driving
        if (std::abs(int(pad.lx)) > kStick || std::abs(int(pad.ly)) > kStick || pad.leftTrigger > kTrigger || pad.rightTrigger > kTrigger)
            return true;
    }
    return false;
}

// Speed or style changed in the menu: at once while driving.
void applyChange() {
    saveSettings();
    if (g_phase != Phase::Driving) return;
    const Ped me = game::me();
    const Vehicle v = game::vehicle();
    if (!game::exists(me) || !driving(me, v)) return;
    giveTask(me, v);
}

// Every start goes through here: the checks, then the task.
void begin(Target t, const Vector3& to, const std::string& label) {
    loadSettings();
    const Ped me = game::me();
    const Vehicle v = game::vehicle();
    if (!v.valid() || !driving(me, v)) return util::notify("Get in the driver's seat first");
    g_kind = kindOf(v);
    if (t == Target::Wander && g_kind != Kind::Car) return util::notify("Cruise Around works in cars only");
    if (g_kind == Kind::Heli && !game::nativeOk(kHeliMission)) return util::notify("%s: not available in this game build", kindName(g_kind));
    if (g_kind == Kind::Plane && !game::nativeOk(kPlaneMission)) return util::notify("%s: not available in this game build", kindName(g_kind));
    if (g_kind == Kind::Boat && !game::nativeOk(kBoatMission)) return util::notify("%s: not available in this game build", kindName(g_kind));
    if (t == Target::Wander && !game::nativeOk(kWander)) return util::notify("%s: not available in this game build", "Cruise Around");
    const Vector3 at = game::coords(v);
    if (t != Target::Wander && flatDist(at, to) < arriveAt()) return util::notify("You're already there");
    if (active()) TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
    g_target = t;
    g_label = label;
    if (t != Target::Wander) setTarget(to, at);
    g_car = v;
    g_phase = Phase::Driving;
    g_since = util::now();
    g_next = 0;
    g_stillSince = -1;
    g_retries = 0;
    giveTask(me, v);
    std::string key = ui::keyName(ui::hotkey(ui::Hotkey::AutoDrive));
    if (key.empty()) key = i18n::tr("Stop Auto Drive");  // no hotkey picked
    if (t == Target::Wander)
        util::notify("Cruise Around: on (%d km/h). A driving key or %s takes over", g_speedKmh, key.c_str());
    else
        util::notify("Auto Drive: on the way (%d km/h, %.1f km). A driving key or %s takes over", int(cruise() * 3.6f + 0.5f),
                     flatDist(at, g_dest) / 1000.f, key.c_str());
}

// Where you are: the vehicle you're in, else you.
Vector3 here() {
    const Vehicle v = game::vehicle();
    return v.valid() ? game::coords(v) : game::coords(game::me());
}

// Aircraft at the end: a helicopter lands, a plane is handed back to you in the air.
void arrive(const Ped& me, const Vehicle& v, double now) {
    if (g_kind == Kind::Heli) {
        TASK::TASK_HELI_MISSION(me, v, Entity(), Entity(), g_dest, kMissionLand, 10.f, 10.f, -1.f, 0, 0.f, 0, Vector3{}, Vector3{});
        g_phase = Phase::Landing;
        g_phaseUntil = now + kLandFor;
        util::notify("Auto Drive: landing");
        return;
    }
    if (g_kind == Kind::Plane) return end("Auto Drive: you're there: take the controls");
    TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
    g_phase = Phase::Stopping;
    g_phaseUntil = now + 4.0;
}
}  // namespace

bool active() { return g_phase != Phase::Off; }

void start() {
    Vector3 wp;
    if (!waypointNow(&wp)) return util::notify("No waypoint set: put one on the map first");
    begin(Target::Waypoint, wp, "");
}

void stop() { end("Auto Drive stopped"); }
void reset() { end(""); }  // Turn Everything Off, Unload: quietly

void toggle() {
    if (active()) stop();
    else start();
}

void tick(double now) {
    loadSettings();
    if (ui::hotkeyPressed(ui::Hotkey::AutoDrive)) toggle();
    if (g_phase == Phase::Off) return;
    // Your own keys take over at once (every frame, not only on the checks below), unless the menu has them.
    if (now - g_since > kGrace && !ui::isOpen() && driveKeyDown()) return end("Auto Drive off: you're driving");
    if (now < g_next) return;
    g_next = now + (g_phase == Phase::Driving || g_phase == Phase::Landing ? kCheckEvery : 0.1);

    const Ped me = game::me();
    if (!game::exists(me) || PED::IS_PED_DEAD_OR_DYING(me, TRUE)) return end("");
    const Vehicle v = game::vehicle();
    if (v != g_car || !driving(me, v)) return end("Auto Drive off: you left the driver's seat");
    const float speed = ENTITY::GET_ENTITY_SPEED(v);

    if (g_phase == Phase::Stopping) {  // rolling to a stop at the end
        if (speed < 1.0f || now > g_phaseUntil) {
            VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 0.f, FALSE);
            if (g_label.empty()) return end("Auto Drive: you've arrived");
            end("");
            return util::notify("Auto Drive: you've arrived at %s", g_label.c_str());
        }
        VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, speed * 0.75f, FALSE);
        return;
    }
    if (g_phase == Phase::Landing) {  // a helicopter setting down
        if ((ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(v, TRUE) < 2.f && speed < 1.f) || now > g_phaseUntil)
            return end("Auto Drive: you've arrived");
        return;
    }
    if (g_phase == Phase::Reversing) {  // backing out of where it got stuck
        if (now < g_phaseUntil && !vehicleNear(game::offset(v, 0.f, -5.5f, 0.f))) {
            VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, -4.f, FALSE);
            return;
        }
        VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 0.f, FALSE);
        g_phase = Phase::Driving;
        g_stillSince = -1;
        giveTask(me, v);
        return;
    }

    const Vector3 at = game::coords(v);
    if (g_target == Target::Waypoint) {
        Vector3 wp;
        if (!waypointNow(&wp)) {
            // The game clears a waypoint you reach: near the end that's an arrival, not a waypoint taken away.
            if (std::min(flatDist(at, g_dest), flatDist(at, g_wp)) < kSlowDown) return arrive(me, v, now);
            return end("Auto Drive off: the waypoint was removed");
        }
        if (flatDist(wp, g_wp) > kRetarget) {  // a new waypoint: go there instead
            setTarget(wp, at);
            g_retries = 0;
            g_stillSince = -1;
            giveTask(me, v);
            util::notify("Auto Drive: new waypoint");
            return;
        }
    }
    if (g_target != Target::Wander) {
        const float left = std::min(flatDist(at, g_dest), flatDist(at, g_wp));
        if (left < arriveAt()) return arrive(me, v, now);
        if (!air() && !g_slow && left < kSlowDown && g_speedKmh > kSlowKmh) {  // the last stretch
            g_slow = true;
            TASK::SET_DRIVE_TASK_CRUISE_SPEED(me, cruise());
        }
    }
    // Standing still. Waiting behind another vehicle (a red light, a queue) isn't stuck: the timer only runs with nothing
    // just ahead, and then it backs up only when nothing is just behind (it backed into the car behind at red lights in
    // testing); otherwise it only gives the task again. After kMaxRetries in a row, give up. Aircraft: the task again.
    if (speed < 0.5f) {
        const bool ahead = !air() && vehicleNear(game::offset(v, 0.f, 6.5f, 0.f));
        if (g_stillSince < 0 || (ahead && now - g_stillSince < kQueueMax)) {
            if (g_stillSince < 0) g_stillSince = now;
            if (ahead) return;
        }
        const double wait = air() ? kStuckAfter * 2 : ahead ? kQueueMax : g_style == 0 ? kStuckAfterCalm : kStuckAfter;
        if (now - g_stillSince > wait) {
            if (++g_retries > kMaxRetries) return end("Auto Drive off: the car isn't moving (no road route?)");
            const bool behind = !air() && vehicleNear(game::offset(v, 0.f, -6.5f, 0.f));
            util::log("autodrive: standing still for %.0f s (%s ahead, %s behind), trying again (%d)", now - g_stillSince,
                      ahead ? "a vehicle" : "nothing", behind ? "a vehicle" : "nothing", g_retries);
            if (air() || ahead || behind) {
                g_stillSince = now;
                giveTask(me, v);
            } else {
                TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
                g_phase = Phase::Reversing;
                g_phaseUntil = now + kReverseFor;
            }
        }
    } else {
        g_stillSince = -1;
        if (speed > 5.f) g_retries = 0;
    }
}

int buildMenu() {
    loadSettings();
    std::vector<std::string> styles;
    for (const Style& s : kStyles) styles.push_back(s.name);
    const int id = ui::create("Auto Drive", "auto_drive");
    ui::get(id).newIn = "0.11.0";  // NEW on the Auto Drive link until it's opened
    g_savedMenu = ui::create("Drive to Saved Location", "auto_drive_saved");
    g_placesMenu = ui::create("Drive to a Place", "auto_drive_places");

    ui::get(g_savedMenu).rebuild = [](ui::Menu& m) {
        const auto marks = bookmarks::list();
        if (marks.empty()) {
            m.info("Nothing here yet.", "Save a spot in Teleport > Saved Locations first.");
            return;
        }
        for (const auto& p : marks)
            m.action(p.name, "Drive there by itself.", [p] { begin(Target::Fixed, p.pos, p.name); })
                .val([p] { return util::fmt("%.1f km", flatDist(here(), p.pos) / 1000.f); });  // live, while you drive
    };
    ui::get(g_placesMenu).rebuild = [](ui::Menu& m) {
        const Vehicle v = game::vehicle();
        const Vector3 at = v.valid() ? game::coords(v) : game::coords(game::me());
        m.action("Search...", "Type part of a name, street or area, e.g. \"ocean beach\" or \"gas\".", [] {
            ui::textInput("Search locations (name, street or area):", g_query, [](const std::string& s) {
                g_query = s;
                ui::refresh();
            });
        }).val([] { return g_query.empty() ? i18n::tr("Nearest to You") : g_query; });
        const auto places = locations::find(g_query, at, 40);
        if (places.empty()) m.info("No matches", "Nothing in locations.txt matches that.");
        for (const auto& p : places)
            m.action(p.name, "Drive there by itself.", [p] { begin(Target::Fixed, p.pos, p.name); })
                .val([p] { return util::fmt("%.1f km", flatDist(here(), p.pos) / 1000.f); });
    };

    ui::get(id)
        .action("Drive to Waypoint", "Your vehicle takes itself to the waypoint on the map (a car to the road nearest it). Get in the "
                "driver's seat and set a waypoint first. W, A, S, D, Space or the arrow keys take the wheel back; it slows down near "
                "the end and stops when you arrive. Boats, helicopters (they land) and planes too: not yet checked in game.",
                [] { start(); })
        .val([] {
            if (!active()) return i18n::tr("Off");
            if (g_target == Target::Wander) return i18n::tr("Cruising");
            const Vehicle v = game::vehicle();
            if (!v.valid()) return i18n::tr("Driving");
            return i18n::tr("Driving") + util::fmt(" (%.1f km)", flatDist(game::coords(v), g_dest) / 1000.f);
        })
        .link("Drive to Saved Location", g_savedMenu, "Your saved locations (bookmarks): pick one and it drives there.")
        .link("Drive to a Place", g_placesMenu, "The 1,400+ named places: nearest first, or search by name, street or area.")
        .action("Cruise Around", "No destination: the car drives around the city by itself, keeping to the roads, until you take "
                "the wheel or stop it. For filming. Cars only.", [] { begin(Target::Wander, Vector3{}, ""); })
        .action("Stop Auto Drive", "Gives the wheel back to you.", [] { stop(); })
        .integer("Auto Drive Speed", &g_speedKmh, 30, 200, 10, "%d km/h", "The speed the car keeps on the way (it slows for "
                 "corners and near the end). Changes at once, also while driving, and is remembered.", [] { applyChange(); })
        .list("Driving Style", &g_style, styles, "Calm keeps to the traffic rules; Fast goes round traffic and through red lights; "
              "Aggressive drives as fast as it can, dirt tracks too; Off-Road goes the shortest way, across fields. Changes at once, also while "
              "driving, and is remembered.", [] { applyChange(); })
        .info("Vehicle Type", "What Auto Drive takes it for: Car (roads), Boat, Helicopter (lands at the end) or Plane (hands "
              "you the controls at the end, at least 250 km/h).", [] {
            const Vehicle v = game::vehicle();
            return v.valid() ? i18n::tr(kindName(kindOf(v))) : std::string("-");
        })
        .action("Hotkey", "Starts or stops Auto Drive. Press this, then the key you want (Esc: no key; Backspace cancels), or hold "
                "one pad button and press another (B alone cancels); also in Settings > Hotkeys. Right clears it.",
                [] { settingsm::rebindHotkey(ui::Hotkey::AutoDrive); })
        .val([] { return settingsm::hotkeyValue(ui::Hotkey::AutoDrive); })
        .right([] { settingsm::clearHotkey(ui::Hotkey::AutoDrive); }, "Clear Hotkey");
    return id;
}

}  // namespace vautodrive
