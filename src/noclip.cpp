// Kerosene - Noclip: fly your character, or the vehicle you're in, through walls, ground and everything else.
//
// Unlike the detached freecam this really moves you: the gameplay camera keeps following, your character (and
// vehicle) turn see-through, and when you switch it off you're released right where you are.
// Each frame the flown entity is frozen, has no collision, faces the camera and is placed at a position we keep
// ourselves (so the game can't pull it back). If something else moves it (a teleport, a bookmark), noclip
// carries on from there. You stay invincible until you land after switching it off, so a high exit can't kill you.
#include "kerosene.h"

namespace noclip {
namespace {
bool g_want = false;          // the toggle / hotkey
bool g_on = false;            // the effect is applied to g_ent
Entity g_ent;                 // what we fly: the vehicle you're using, or you
Ped g_ped;                    // you, when g_ent is a vehicle (made see-through too)
Vector3 g_pos, g_last;        // where we want it / where we last put it
float g_speed = 1.0f;         // times 10 m/s
int g_transp = 60;            // percent
bool g_loaded = false;
double g_nextAlpha = 0;
bool g_logged = false;
// After switching off: keep the last flown entities invincible until they land (or 8 s pass).
Entity g_landEnt;
Ped g_landPed;
double g_landUntil = 0;
const wchar_t* kStateFile = L"state.ini";

float stick(SHORT v) {
    float f = float(v) / 32767.f;
    return std::fabs(f) < 0.18f ? 0.f : f;
}

void loadPrefs() {
    if (g_loaded) return;
    g_loaded = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    g_speed = std::max(0.1f, std::min(10.f, ini.getf("noclip_speed", g_speed)));
    g_transp = std::max(0, std::min(100, ini.geti("noclip_transparency", g_transp)));
}
void savePrefs() {
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    ini.setf("noclip_speed", g_speed);
    ini.seti("noclip_transparency", g_transp);
    ini.save(util::dataDir() + L"settings.ini", nullptr);
}
void saveState(bool on) {
    util::Ini ini;
    ini.load(util::dataDir() + kStateFile);
    ini.seti("noclip_active", on ? 1 : 0);
    ini.save(util::dataDir() + kStateFile, "# Kerosene runtime state (used to recover after a hot reload)\n");
}

float toRad(float v) { return game::rotIsDegrees() ? v * 0.01745329252f : v; }

void setAlpha(const Entity& e) {
    if (!game::exists(e)) return;
    if (g_transp <= 0) ENTITY::RESET_ENTITY_ALPHA(e);
    else ENTITY::SET_ENTITY_ALPHA(e, int(255.f * (1.f - float(g_transp) / 100.f) + 0.5f), FALSE);
}

// Undo everything noclip did to one entity. `ped`: it's your character.
void release(const Entity& e, bool ped) {
    if (!game::exists(e)) return;
    ENTITY::RESET_ENTITY_ALPHA(e);
    ENTITY::SET_ENTITY_COLLISION(e, TRUE, TRUE, FALSE);
    if (!ped || !player::state().freeze) ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
    ENTITY::SET_ENTITY_VELOCITY(e, game::vec(0, 0, 0));
}

void grab(const Entity& e, const Ped& pedInside) {
    g_ent = e;
    g_ped = pedInside;
    g_pos = g_last = game::coords(e);
    ENTITY::SET_ENTITY_COLLISION(e, FALSE, FALSE, FALSE);
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
    ENTITY::SET_ENTITY_INVINCIBLE(e, TRUE);
    setAlpha(e);
    if (pedInside.valid()) {
        ENTITY::SET_ENTITY_INVINCIBLE(pedInside, TRUE);
        setAlpha(pedInside);
    }
    g_nextAlpha = util::now() + 0.5;
}

// Let go of the current entity; it keeps invincibility until it lands.
void letGo() {
    bool vehicle = g_ped.valid();
    release(g_ent, !vehicle);
    if (vehicle) ENTITY::RESET_ENTITY_ALPHA(g_ped);
    g_landEnt = g_ent;
    g_landPed = g_ped;
    g_landUntil = util::now() + 8.0;
    g_ent = Entity{};
    g_ped = Ped{};
}

void start() {
    Ped me = game::me();
    if (!me.valid()) return;
    loadPrefs();
    Vehicle v = game::vehicle();
    if (v.valid()) grab(v, me);
    else grab(me, Ped{});
    g_on = true;
    saveState(true);
}

void stop() {
    if (!g_on) return;
    letGo();
    g_on = false;
    saveState(false);
}

void endLanding(double now) {
    if (!g_landUntil) return;
    bool airborne = game::exists(g_landEnt) && ENTITY::IS_ENTITY_IN_AIR(g_landEnt);
    if (airborne && now < g_landUntil) return;
    // Back to normal damage. God Mode / Indestructible put theirs back on their next half-second tick.
    if (game::exists(g_landEnt) && !(g_landEnt == game::me() && player::state().god)) ENTITY::SET_ENTITY_INVINCIBLE(g_landEnt, FALSE);
    if (game::exists(g_landPed) && !player::state().god) ENTITY::SET_ENTITY_INVINCIBLE(g_landPed, FALSE);
    g_landEnt = Entity{};
    g_landPed = Ped{};
    g_landUntil = 0;
}

void fly(double now, float dt) {
    // Something else moved it (a teleport, a bookmark, a script): carry on from there.
    Vector3 at = game::coords(g_ent);
    if (game::dist(at, g_last) > 3.0f) g_pos = at;

    Vector3 gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
    const float yaw = toRad(gr.z), pitch = toRad(gr.x);
    float fwd = 0, side = 0, up = 0;
    // The menu doesn't use these keys or the sticks, so you can fly with it open (not while typing in it).
    if (!ui::textInputActive()) {
        fwd += (ui::keyDown('W') ? 1.f : 0.f) - (ui::keyDown('S') ? 1.f : 0.f);
        side += (ui::keyDown('D') ? 1.f : 0.f) - (ui::keyDown('A') ? 1.f : 0.f);
        up += ((ui::keyDown(VK_SPACE) || ui::keyDown('E')) ? 1.f : 0.f) - ((ui::keyDown(VK_CONTROL) || ui::keyDown('Q')) ? 1.f : 0.f);
    }
    util::Pad pad;
    if (util::padState(&pad)) {
        fwd += stick(pad.ly);
        side += stick(pad.lx);
        up += float(pad.rightTrigger) / 255.f - float(pad.leftTrigger) / 255.f;
    }
    fwd = std::max(-1.f, std::min(1.f, fwd));
    side = std::max(-1.f, std::min(1.f, side));
    up = std::max(-1.f, std::min(1.f, up));
    const float mult = (ui::keyDown(VK_SHIFT) ? 4.f : 1.f) * (ui::keyDown(VK_MENU) ? 0.25f : 1.f);
    const float v = 10.f * g_speed * mult * dt;
    // Forward follows where the camera looks (pitch included), strafing stays level.
    const Vector3 f = game::vec(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    const Vector3 r = game::vec(std::cos(yaw), std::sin(yaw), 0.f);
    g_pos.x += (f.x * fwd + r.x * side) * v;
    g_pos.y += (f.y * fwd + r.y * side) * v;
    g_pos.z += (f.z * fwd + up) * v;

    ENTITY::FREEZE_ENTITY_POSITION(g_ent, TRUE);
    ENTITY::SET_ENTITY_COLLISION(g_ent, FALSE, FALSE, FALSE);
    // SET_ENTITY_COORDS, as the freecam's no-clip fallback (tested in game); _NO_OFFSET didn't move you.
    game::teleport(g_ent, g_pos);
    ENTITY::SET_ENTITY_HEADING(g_ent, yaw);
    g_last = game::coords(g_ent);  // where the game says it is now, so a pivot offset isn't taken for a teleport
    if (!g_logged && (fwd != 0 || side != 0 || up != 0)) {  // once per session: does moving work?
        g_logged = true;
        util::log("noclip: moving: wanted %.1f %.1f %.1f, now at %.1f %.1f %.1f (was %.1f %.1f %.1f)", g_pos.x, g_pos.y,
                  g_pos.z, g_last.x, g_last.y, g_last.z, at.x, at.y, at.z);
    }
    if (now >= g_nextAlpha) {  // game scripts can reset these; cheap to put back twice a second
        g_nextAlpha = now + 0.5;
        setAlpha(g_ent);
        ENTITY::SET_ENTITY_INVINCIBLE(g_ent, TRUE);
        if (g_ped.valid()) {
            setAlpha(g_ped);
            ENTITY::SET_ENTITY_INVINCIBLE(g_ped, TRUE);
        }
    }
}
}  // namespace

bool active() { return g_on; }

void setActive(bool on) {
    if (on && freecam::active()) {
        g_want = false;
        return util::notify("Turn the freecam off first");
    }
    g_want = on;
}

void off() {
    g_want = false;
    stop();
}

void toggleRow(ui::Menu& m) {
    loadPrefs();
    m.toggle("Noclip", &g_want,
             "Fly through anything, on foot or in a vehicle (the vehicle comes with you). You and your vehicle turn "
             "see-through; switch it off and you're released right where you are. WASD move (where the camera looks), "
             "Space/E up, Ctrl/Q down, Shift fast, Alt slow. Pad: left stick, triggers. Hotkey: Settings > Hotkeys.",
             [] { setActive(g_want); })
        .noSave()  // never switched on by itself at a game start (Remember Options)
        .real("Noclip Speed", &g_speed, 0.1f, 10.0f, 0.1f, "%.1fx", "Base speed 10 m/s times this. Shift x4, Alt x0.25.", [] { savePrefs(); })
        .integer("Noclip Transparency", &g_transp, 0, 100, 10, "%d%%", "How see-through you and your vehicle are while flying. 0: solid.", [] {
            savePrefs();
            if (g_on) g_nextAlpha = 0;
        });
}

void tick(double now, float dt) {
    if (ui::hotkeyPressed(ui::Hotkey::Noclip)) {
        setActive(!g_want);
        if (!freecam::active()) util::notify(g_want ? "Noclip on" : "Noclip off");
    }
    if (g_want && freecam::active()) {  // the freecam (or Ghost Observer) took over
        g_want = false;
        util::notify("Noclip off: the freecam is on");
    }
    endLanding(now);
    if (g_want && !g_on) start();
    if (!g_want && g_on) stop();
    if (!g_on) return;

    Ped me = game::me();
    if (!me.valid()) return;
    if (ENTITY::IS_ENTITY_DEAD(me)) return off();
    // You got into or out of a vehicle (spawned inside one, switched character): fly the new one.
    Vehicle v = game::vehicle();
    Entity want = v.valid() ? v : me;
    if (want != g_ent || !game::exists(g_ent)) {
        letGo();
        if (v.valid()) grab(v, me);
        else grab(me, Ped{});
    }
    pads::block(VH_BLOCK_KEYBOARD | (ui::isOpen() ? VH_BLOCK_PAD_NAV : 0));  // WASD must not walk or drive
    fly(now, dt);
}

void drawHud() {
    if (!g_on || ui::hidden() || ui::isOpen()) return;
    std::string s = util::fmt("NOCLIP   speed %.1fx   |   WASD move  Space/Ctrl up/down  Shift fast  Alt slow  %s exit",
                              g_speed, ui::keyName(ui::hotkey(ui::Hotkey::Noclip)).c_str());
    float w = float(util::utf8Len(s)) * 0.0125f * 0.56f / ui::winAspect() + ui::PX(24);
    ui::rect(0.5f - w * 0.5f, 0.955f, w, ui::PY(24), 0x0A0713B0);
    ui::rect(0.5f - w * 0.5f, 0.955f, w, ui::PY(2), ui::accent());
    ui::text(s, 0.5f, 0.955f + ui::PY(13), 0.0125f, 0xE9E4F5FF, 1);
}

void recoverAfterReload() {
    util::Ini ini;
    if (!ini.load(util::dataDir() + kStateFile) || ini.geti("noclip_active", 0) == 0) return;
    // Unloaded (hot reload or crash) while flying: give back collision, movement and full opacity.
    Ped me = game::me();
    Vehicle v = game::vehicle();
    if (v.valid()) {
        release(v, false);
        ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
    }
    if (me.valid()) {
        release(me, true);
        if (!player::state().god) ENTITY::SET_ENTITY_INVINCIBLE(me, FALSE);
    }
    saveState(false);
    util::log("recovered after an unload during noclip");
}
}  // namespace noclip
