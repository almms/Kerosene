// Kerosene - playing as an animal (0.10.0): attack, jump, sounds and flight for an animal you became (Model Changer or the Ped Spawner).
//
// Why: as an animal the game gives you its movement and nothing else; the attack, jump and call buttons do nothing.
// GTA VI has the animal side of RDR2's task set, so Kerosene drives it from your keys and pad:
//   - Attack: Kerosene's own pounce, not the game's AI. The animal turns to the ped in front of it and, when that
//     ped is a few metres away, leaps at it (on the ground the animation sets a ped's speed every frame, so only a
//     leap moves it); in reach it bites: TASK_COMBAT_ANIMAL_CHARGE_PED for 0.7 s, just for the animal's own attack
//     clip and sound, while APPLY_DAMAGE_TO_PED, PLAY_PAIN and a knock-back land the hit. The task is cut short when
//     the animal starts chasing (moves 1.2 m) or you move, so it never runs off. (0.10.0 first sent the charge task
//     from 7 m: the AI ran after the ped and often never bit.)
//   - Jump: TASK_JUMP; an animal with no jump of its own gets a hop (its speed, plus an upward push for 3 frames).
//   - Sound: a dog barks (TASK_BARK), any other animal warns the nearest ped (TASK_COMBAT_ANIMAL_WARN: growl, hiss,
//     rattle, snort), and with nobody around it cries out (PLAY_PAIN). The task is cleared after 1.2-1.6 s, at once
//     when you move or when it starts walking the animal toward the ped (it used to run on).
//   - Held still: nothing moves the animal but you. Its own reactions are blocked (SET_BLOCKING_OF_NON_TEMPORARY_
//     EVENTS, as for any player), and when it moves on the ground with no key or stick held for 0.6 s its tasks are
//     cleared, then cleared at once (CLEAR_PED_TASKS_IMMEDIATELY) if it keeps going.
//   - Birds fly: take off, then TASK_FLY_TO_COORD every 0.3 s toward where the camera looks (climb, dive, land).
// Becoming an animal also puts its animal weapon in its paws when the game has one for it (weapon_animal,
// weapon_alligator, weapon_bear, weapon_cougar, weapon_horse, weapon_shark, weapon_snake: GTA VI ships their weapon
// info), and says when a water animal is out of the water. Everything is logged (`animal:` lines) so a control that
// the game ignores for some species shows in ViceHook.log.
#include "kerosene.h"

#include <algorithm>
#include <cmath>

namespace animals {
namespace {
bool g_on = true;            // Animal Controls (settings.ini animal_controls)
bool g_loaded = false;
Ped g_ped;                   // by the whole handle: its first half is the same for every ped in this build
uint64_t g_model = 0;
bool g_animal = false, g_bird = false, g_water = false, g_dog = false;
int g_size = 1;              // 0 small, 1 medium, 2 large: damage and hop
std::string g_name;          // the model's name (crm_dog_boxer_m_00)
std::string g_label;         // and what the menu calls it (Boxer (Male))
double g_nextLook = 0;
// attack: a pounce (g_pounceUntil), then the bite (g_attackUntil, the game's attack task for its clip)
Ped g_target;
double g_attackUntil = 0, g_attackFrom = 0, g_pounceUntil = 0;
bool g_hit = false;
int g_pounceFrames = 0;
float g_pounceSpeed = 0.f;
Vector3 g_biteAt{};
// call: the bark / warn task, cleared at g_callUntil
double g_callUntil = 0;
Vector3 g_callAt{};
// held still: no movement of its own
double g_lastInput = 0, g_stageAt = 0, g_nextBlock = 0;
int g_stage = 0;  // 0 still or yours, 1 tasks cleared, 2 cleared at once
Ped g_blocked;  // the ped whose reactions Kerosene blocked
int g_driftLogged = 0;  // 1 cleared, 2 cleared at once: logged once each per animal
// jump
double g_jumpCheck = 0;
int g_hopFrames = 0;
bool g_hopLogged = false;
// flight
bool g_flying = false, g_landing = false;
double g_nextFly = 0, g_flyFrom = 0;
// pad edges
WORD g_padPrev = 0;

void loadPrefs() {
    if (g_loaded) return;
    g_loaded = true;
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    g_on = ini.geti("animal_controls", 1) != 0;
}
void savePrefs() {
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    ini.seti("animal_controls", g_on ? 1 : 0);
    ini.save(util::dataDir() + L"settings.ini", nullptr);
}

bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
float toRad(float v) { return game::rotIsDegrees() ? v * 0.01745329252f : v; }
constexpr WORD kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadLeftThumb = 0x0040;  // XINPUT_GAMEPAD_* bits

// What the ped you control is, read again when it changes.
void look(const Ped& me) {
    const uint64_t m = game::modelOf(me);
    if (me == g_ped && m == g_model) return;
    g_ped = me;
    g_model = m;
    const models::Model* mm = models::find(models::PEDS, m);
    g_name = mm ? util::lower(mm->name) : std::string();
    g_label = peds::nameOf(m);
    g_animal = ENTITY::GET_IS_ANIMAL(me) != FALSE || g_name.rfind("cr", 0) == 0 || g_name.rfind("a_c_", 0) == 0;
    g_bird = g_animal && (ENTITY::_GET_IS_BIRD(me) != FALSE || g_name.rfind("crb_", 0) == 0 || has(g_name, "parrot") || has(g_name, "goose") ||
                          has(g_name, "_bat_") || has(g_name, "fly_blow"));
    if (has(g_name, "chicken") || has(g_name, "dodo") || has(g_name, "peafowl") || has(g_name, "turkey")) g_bird = false;  // they don't fly
    g_water = g_animal && (g_name.rfind("crf_", 0) == 0 || has(g_name, "whale") || has(g_name, "dolphin") || has(g_name, "manatee"));
    g_dog = has(g_name, "_dog_");
    static const char* const kLarge[] = {"bear", "panther", "tiger", "alligator", "crocodile", "caiman", "shark", "boar", "cattle",
                                         "horse", "whale", "manatee", "dolphin", "bobcat"};
    static const char* const kSmall[] = {"rat", "mouse", "squirrel", "frog", "toad", "crab", "crawfish", "lobster", "fly_", "tarantula",
                                         "chihuahua", "maltese", "yorkshire", "rabbit", "finch", "sparrow", "chickadee", "robin"};
    g_size = 1;
    for (const char* w : kLarge) if (has(g_name, w)) g_size = 2;
    for (const char* w : kSmall) if (has(g_name, w)) g_size = 0;
    g_flying = g_landing = false;
    g_attackUntil = g_pounceUntil = g_callUntil = 0;
    g_pounceFrames = 0;
    g_stage = 0;
    g_driftLogged = 0;
    g_nextBlock = 0;
}

// The ped to attack or call at: in front of you within `reach`, else the nearest within half of it.
Ped pickTarget(const Ped& me, float reach) {
    const Vector3 at = game::coords(me);
    const float h = game::heading(me);
    const float fx = -std::sin(h), fy = std::cos(h);
    Ped best;
    float bestScore = 1e9f;
    for (const Ped& p : game::nearbyPeds(reach, 32)) {
        if (p == me || !game::exists(p) || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) continue;
        const Vector3 o = game::coords(p);
        const float dx = o.x - at.x, dy = o.y - at.y, d = std::sqrt(dx * dx + dy * dy + (o.z - at.z) * (o.z - at.z));
        if (d > reach) continue;
        const float facing = d > 0.01f ? (dx * fx + dy * fy) / std::sqrt(dx * dx + dy * dy + 1e-6f) : 1.f;
        if (facing < 0.2f && d > reach * 0.5f) continue;
        const float score = d * (facing > 0.5f ? 1.f : 2.f);
        if (score < bestScore) bestScore = score, best = p;
    }
    return best;
}
float reachOf() { return g_size == 2 ? 3.2f : g_size == 1 ? 2.4f : 1.4f; }
float pounceOf() { return reachOf() + (g_size == 2 ? 4.f : g_size == 1 ? 3.5f : 1.6f); }  // how far it leaps from
int damageOf() { return g_size == 2 ? 90 : g_size == 1 ? 45 : 10; }
float headingTo(Vector3 a, Vector3 b) { return std::atan2(-(b.x - a.x), b.y - a.y); }  // radians, GTA VI's unit
float flatDist(Vector3 a, Vector3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
float hspeed(const Ped& me) {
    const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);  // GET_ENTITY_SPEED_VECTOR
    return std::sqrt(v.x * v.x + v.y * v.y);
}
// A key or stick that moves you (W A S D, the left stick): while one is held, nothing of Kerosene's moves the animal.
bool moving() {
    if (!ui::textInputActive())
        for (int k : {'W', 'A', 'S', 'D'})
            if (ui::keyDown(k)) return true;
    util::Pad pad;
    return util::padState(&pad) && (std::abs(int(pad.lx)) > 8000 || std::abs(int(pad.ly)) > 8000);
}
uint32_t weaponOf(const std::string& n) {
    if (has(n, "alligator") || has(n, "crocodile") || has(n, "caiman")) return util::joaat("weapon_alligator");
    if (has(n, "bear")) return util::joaat("weapon_bear");
    if (has(n, "panther") || has(n, "bobcat") || has(n, "tiger")) return util::joaat("weapon_cougar");
    if (has(n, "horse")) return util::joaat("weapon_horse");
    if (has(n, "shark")) return util::joaat("weapon_shark");
    if (has(n, "snake")) return util::joaat("weapon_snake");
    return util::joaat("weapon_animal");
}

void hit(const Ped& me) {
    if (g_hit || !game::exists(g_target)) return;
    if (game::dist(game::coords(me), game::coords(g_target)) > reachOf()) return;
    g_hit = true;
    PED::APPLY_DAMAGE_TO_PED(g_target, damageOf(), 0, me, FALSE, weaponOf(g_name));
    AUDIO::PLAY_PAIN(g_target, 1, 0.f, FALSE, FALSE);
    // knocked back, away from the animal (a big one knocks a ped over)
    const Vector3 a = game::coords(me), b = game::coords(g_target);
    const float l = std::max(0.1f, flatDist(a, b)), f = g_size == 2 ? 40.f : g_size == 1 ? 18.f : 4.f;
    ENTITY::APPLY_FORCE_TO_ENTITY(g_target, 1, game::vec((b.x - a.x) / l * f, (b.y - a.y) / l * f, f * 0.25f), game::vec(0, 0, 0), 0, FALSE,
                                  TRUE, TRUE, FALSE, TRUE);
    util::log("animal: %s hit %s for %d", g_name.c_str(), peds::nameOf(game::modelOf(g_target)).c_str(), damageOf());
}

void moveInput(float* fwd, float* up, bool* fast) {
    *fwd = *up = 0.f;
    *fast = false;
    if (!ui::isOpen() && !ui::textInputActive()) {
        *fwd += (ui::keyDown('W') ? 1.f : 0.f) - (ui::keyDown('S') ? 1.f : 0.f);
        *up += (ui::keyDown(VK_SPACE) ? 1.f : 0.f) - (ui::keyDown(VK_CONTROL) ? 1.f : 0.f);
        *fast = ui::keyDown(VK_SHIFT);
    }
    util::Pad pad;
    if (util::padState(&pad)) {
        const float ly = float(pad.ly) / 32767.f;
        if (std::fabs(ly) > 0.2f) *fwd += ly;
        *up += float(pad.rightTrigger) / 255.f - float(pad.leftTrigger) / 255.f;
        *fast = *fast || (pad.buttons & kPadLeftThumb);
    }
    *fwd = std::max(-1.f, std::min(1.f, *fwd));
    *up = std::max(-1.f, std::min(1.f, *up));
}

void flyStep(const Ped& me, double now) {
    if (now < g_nextFly) return;
    g_nextFly = now + 0.3;
    float fwd, up;
    bool fast;
    moveInput(&fwd, &up, &fast);
    const Vector3 at = game::coords(me);
    if (g_landing) {
        float gz = at.z - 30.f;
        game::groundZ(at, &gz);
        if (!ENTITY::IS_ENTITY_IN_AIR(me) || at.z - gz < 0.8f || now - g_flyFrom > 8.0) {
            g_flying = g_landing = false;
            TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
            util::log("animal: %s landed", g_name.c_str());
            return;
        }
        const Vector3 cam = CAM::GET_GAMEPLAY_CAM_ROT(2);
        const float yaw = toRad(cam.z);
        TASK::TASK_FLY_TO_COORD(me, 1.f, game::vec(at.x - std::sin(yaw) * 4.f, at.y + std::cos(yaw) * 4.f, gz), TRUE, FALSE);
        return;
    }
    const Vector3 cam = CAM::GET_GAMEPLAY_CAM_ROT(2);
    const float yaw = toRad(cam.z), pitch = toRad(cam.x);
    const float ahead = fwd > 0.05f ? 30.f * fwd : 3.f;  // no stick: hold position, a little ahead
    Vector3 to = game::vec(at.x - std::sin(yaw) * std::cos(pitch) * ahead, at.y + std::cos(yaw) * std::cos(pitch) * ahead,
                           at.z + (fwd > 0.05f ? std::sin(pitch) * ahead : 0.f) + up * 10.f);
    float gz = 0.f;
    if (game::groundZ(to, &gz) && to.z < gz + 2.f) to.z = gz + 2.f;  // never into the ground while flying
    TASK::TASK_FLY_TO_COORD(me, fast ? 3.f : 2.f, to, FALSE, FALSE);
    // A bird that hasn't left the ground a second after taking off: the game won't fly it.
    if (now - g_flyFrom > 1.2 && now - g_flyFrom < 1.6 && !ENTITY::IS_ENTITY_IN_AIR(me)) {
        util::log("animal: %s didn't take off (TASK_FLY_TO_COORD ignored)", g_name.c_str());
        util::notify(i18n::tr("The game won't fly this bird: Player > Noclip moves it through the air instead").c_str());
        g_flying = false;
        TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
    }
}
}  // namespace

bool controlling() {
    const Ped me = game::me();
    if (!game::exists(me)) return false;
    look(me);
    return g_animal;
}

// The bite itself, in reach: the animal's own attack clip (the game's charge task, kept short) and the hit.
void bite(const Ped& me, double now) {
    g_pounceUntil = 0;
    g_pounceFrames = 0;
    g_biteAt = game::coords(me);
    g_attackFrom = now;
    g_attackUntil = now + 0.7;
    ENTITY::SET_ENTITY_HEADING(me, headingTo(g_biteAt, game::coords(g_target)));
    TASK::TASK_COMBAT_ANIMAL_CHARGE_PED(me, g_target, 0, TRUE);
    hit(me);
}

void attack() {
    const Ped me = game::me();
    if (!controlling()) return;
    if (g_flying || g_attackUntil > 0 || g_pounceUntil > 0) return;
    if (g_callUntil > 0) { g_callUntil = 0; TASK::CLEAR_PED_TASKS(me, FALSE, FALSE); }
    Ped t = pickTarget(me, pounceOf());
    if (!game::exists(t)) {
        AUDIO::PLAY_PAIN(me, 2, 0.f, FALSE, FALSE);  // a snap at the air
        util::log("animal: %s attacks: nobody within %.1f m in front", g_name.c_str(), pounceOf());
        return;
    }
    g_target = t;
    g_hit = false;
    const double now = util::now();
    const Vector3 at = game::coords(me), to = game::coords(t);
    const float d = flatDist(at, to);
    util::log("animal: %s attacks %s at %.1f m (%s)", g_name.c_str(), peds::nameOf(game::modelOf(t)).c_str(), d,
              d <= reachOf() ? "bite" : "pounce");
    if (d <= reachOf()) return bite(me, now);
    // A pounce: up 3 m/s (about 0.6 s in the air) and across fast enough to land just short of the ped.
    ENTITY::SET_ENTITY_HEADING(me, headingTo(at, to));
    g_pounceSpeed = std::max(3.f, std::min(13.f, (d - reachOf() * 0.6f) / 0.6f));
    g_pounceFrames = 3;
    g_attackFrom = now;
    g_pounceUntil = now + 0.85;
}

void jump() {
    const Ped me = game::me();
    if (!controlling() || g_flying) return;
    if (g_bird) return takeOff();
    if (ENTITY::IS_ENTITY_IN_AIR(me) || PED::IS_PED_SWIMMING(me)) return;
    TASK::TASK_JUMP(me, TRUE);
    g_jumpCheck = util::now() + 0.2;
}

void sound() {
    const Ped me = game::me();
    if (!controlling()) return;
    if (g_attackUntil > 0 || g_pounceUntil > 0) return;
    Ped t = pickTarget(me, 25.f);
    g_callAt = game::coords(me);
    if (g_dog) TASK::TASK_BARK(me, game::exists(t) ? t : me, FALSE), g_callUntil = util::now() + 1.2;
    else if (game::exists(t)) TASK::TASK_COMBAT_ANIMAL_WARN(me, t, 1500), g_callUntil = util::now() + 1.6;
    else AUDIO::PLAY_PAIN(me, 1, 0.f, FALSE, FALSE);
    util::log("animal: %s calls (%s)", g_name.c_str(), g_dog ? "bark" : game::exists(t) ? "warn" : "cry");
}

void takeOff() {
    const Ped me = game::me();
    if (!controlling()) return;
    if (!g_bird) return util::notify(i18n::tr("Only birds fly").c_str());
    if (g_flying) {  // in the air: land
        g_landing = true;
        g_nextFly = 0;
        return;
    }
    g_flying = true;
    g_landing = false;
    g_flyFrom = util::now();
    g_nextFly = 0;
    const Vector3 at = game::coords(me);
    const float h = game::heading(me);
    TASK::TASK_FLY_TO_COORD(me, 2.f, game::vec(at.x - std::sin(h) * 8.f, at.y + std::cos(h) * 8.f, at.z + 12.f), FALSE, FALSE);
    util::log("animal: %s takes off", g_name.c_str());
}

// Worker fiber, right after the model change: its animal weapon, and a word about water.
void becameAnimal(const Ped& me) {
    loadPrefs();
    g_ped = Ped{};
    if (!controlling()) return;
    const uint32_t w = weaponOf(g_name);
    alignas(16) uint64_t cur[2] = {};
    vh::invoke<uint64_t>(0x465FE2ABC5781BB4ull, me, cur, 0, FALSE);  // GET_CURRENT_PED_WEAPON(ped, Hash*, int, bool)
    bool got = WEAPON::HAS_PED_GOT_WEAPON(me, w, 0, FALSE) != FALSE;
    std::string why;
    if (!got) {
        vspawn::giveItem(me, w, 1, &why);
        for (int i = 0; i < 30 && !got; ++i) {
            WAIT(0);
            got = WEAPON::HAS_PED_GOT_WEAPON(me, w, 0, FALSE) != FALSE;
        }
    }
    if (got) WEAPON::SET_CURRENT_PED_WEAPON(me, w, TRUE, 0, FALSE, FALSE, 0);
    util::log("animal: became %s (bird %d, water %d, size %d): weapon in paws %08X, its animal weapon %08X %s%s%s", g_name.c_str(), g_bird, g_water,
              g_size, uint32_t(cur[0]), w, got ? "equipped" : "not given", why.empty() ? "" : ": ", why.c_str());
    if (g_water && !ENTITY::IS_ENTITY_IN_WATER(me))
        util::notify(i18n::tr("%s lives in the water: it can't get along on land. Become it in the water, or teleport it to the sea").c_str(),
                     g_label.c_str());
    else if (g_on)
        util::notify(i18n::tr(g_bird ? "Animal controls: R attack, Space take off / land, E call. Pad: B, A, X. In the air: W forward, Space / Ctrl up and down"
                                     : "Animal controls: R attack, Space jump, E call. Pad: B attack, A jump, X call").c_str());
}

void tick(double now) {
    loadPrefs();
    const Ped me = game::me();
    if (!g_on || !game::exists(me)) return;
    if (now >= g_nextLook) {
        g_nextLook = now + 0.5;
        look(me);
    } else if (me != g_ped) {
        look(me);
    }
    if (!g_animal) {
        g_padPrev = 0;
        if (g_blocked == me) PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(me, FALSE);  // a human model on the same ped
        g_blocked = Ped{};
        return;
    }
    // keys and pad, on their press (not with the menu open)
    bool att = false, jmp = false, snd = false;
    if (!ui::isOpen() && !ui::textInputActive()) {
        att = ui::keyPressed('R');
        jmp = ui::keyPressed(VK_SPACE);
        snd = ui::keyPressed('E');
        if (g_flying && ui::keyPressed('X')) takeOff();
    }
    util::Pad pad;
    if (util::padState(&pad)) {
        const WORD down = WORD(pad.buttons & ~g_padPrev);
        g_padPrev = pad.buttons;
        if (!ui::isOpen()) {
            if (g_flying && (down & kPadB)) takeOff();  // B lands in the air
            else att = att || (down & kPadB);
            jmp = jmp || (down & kPadA);
            snd = snd || (down & kPadX);
        }
    }
    const bool input = moving();
    const bool busy = g_attackUntil > 0 || g_pounceUntil > 0 || g_callUntil > 0 || g_hopFrames > 0 || g_jumpCheck > 0 || g_flying;
    if (input || busy) g_lastInput = now;
    if (now >= g_nextBlock) {  // its own reactions (fleeing a shot, a car) don't move it: as for any player
        g_nextBlock = now + 1.0;
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(me, TRUE);
        g_blocked = me;
    }
    if (att) attack();
    if (jmp && !g_flying && g_pounceUntil == 0 && g_attackUntil == 0) jump();
    if (snd) sound();
    // the pounce: three frames to leave the ground toward the ped, then the bite when it's in reach
    if (g_pounceUntil > 0) {
        const Vector3 at = game::coords(me);
        if (!game::exists(g_target)) {
            g_pounceUntil = 0;
            g_pounceFrames = 0;
        } else if (g_pounceFrames > 0) {
            const bool first = g_pounceFrames == 3;
            --g_pounceFrames;
            const float h = headingTo(at, game::coords(g_target));
            const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);  // GET_ENTITY_SPEED_VECTOR
            ENTITY::SET_ENTITY_HEADING(me, h);
            ENTITY::SET_ENTITY_VELOCITY(me, game::vec(-std::sin(h) * g_pounceSpeed, std::cos(h) * g_pounceSpeed, first || v.z < 0.5f ? 3.f : v.z));
        } else {
            const float d = flatDist(at, game::coords(g_target));
            if (d <= reachOf() || (now >= g_pounceUntil && d <= reachOf() + 0.8f)) {
                bite(me, now);
            } else if (now >= g_pounceUntil) {
                g_pounceUntil = 0;
                util::log("animal: %s missed (%.1f m short)", g_name.c_str(), d - reachOf());
            }
        }
    }
    // the bite: the game's attack task, only for its clip; ended when it's done, when you move, or when it starts
    // chasing the ped (the AI would run after it)
    if (g_attackUntil > 0) {
        hit(me);
        const float moved = flatDist(game::coords(me), g_biteAt);
        if (now >= g_attackUntil || !game::exists(g_target) || (input && now - g_attackFrom > 0.15) || moved > 1.2f) {
            if (moved > 1.2f && !input) util::log("animal: %s started chasing after the bite: attack ended", g_name.c_str());
            g_attackUntil = 0;
            TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
        }
    }
    // a call: the bark / warn task ends on time, when you move, or when it walks the animal toward the ped
    if (g_callUntil > 0 && (now >= g_callUntil || input || flatDist(game::coords(me), g_callAt) > 0.8f)) {
        g_callUntil = 0;
        TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
    }
    // held still: moving on the ground with no key or stick held (and nothing of Kerosene's running) for 0.6 s
    const float sp = hspeed(me);
    if (input || sp < 0.6f) {
        g_stage = 0;
    } else if (!busy && now - g_lastInput > 0.6 && sp > 1.0f && !ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_RAGDOLL(me) &&
               !PED::IS_PED_JUMPING(me)) {
        if (g_stage == 0) {
            TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
            g_stage = 1;
            g_stageAt = now;
            if (!(g_driftLogged & 1)) util::log("animal: %s moved on its own (%.1f m/s, no input): tasks cleared", g_name.c_str(), sp);
            g_driftLogged |= 1;
        } else if (now - g_stageAt > 0.6 && !(g_water && PED::IS_PED_SWIMMING(me))) {
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
            g_stage = 2;
            g_stageAt = now;
            if (!(g_driftLogged & 2)) util::log("animal: %s kept moving (%.1f m/s): tasks cleared at once", g_name.c_str(), sp);
            g_driftLogged |= 2;
        }
    }
    // a jump the game didn't do: a hop
    if (g_jumpCheck > 0 && now >= g_jumpCheck) {
        g_jumpCheck = 0;
        if (!ENTITY::IS_ENTITY_IN_AIR(me) && !PED::IS_PED_JUMPING(me)) {
            g_hopFrames = 3;
            if (!g_hopLogged) util::log("animal: %s has no jump of its own: a hop instead", g_name.c_str());
            g_hopLogged = true;
        }
    }
    if (g_hopFrames > 0) {
        --g_hopFrames;
        const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, me, FALSE);  // GET_ENTITY_SPEED_VECTOR
        const float upV = g_size == 2 ? 4.5f : g_size == 1 ? 5.0f : 3.5f;
        ENTITY::SET_ENTITY_VELOCITY(me, game::vec(v.x * 1.1f, v.y * 1.1f, upV));
    }
    if (g_flying) flyStep(me, now);
}

bool on() { loadPrefs(); return g_on; }

void rows(ui::Menu& m) {
    loadPrefs();
    m.toggle(i18n::tr("Animal Controls"), &g_on,
             i18n::tr("When you're an animal from Peds: R / pad B attacks the ped in front of you, Space / pad A jumps (a bird takes off "
                      "and lands), E / pad X calls (barks, growls, hisses). In the air: W / left stick forward, Space and Ctrl or the "
                      "triggers climb and dive, Shift faster. Not while the menu is open."),
             [] { savePrefs(); })
        .saveAs("Animal Controls")
        .exp()
        .info(i18n::tr("You Are"), i18n::tr("The animal you're playing as, and what it can do."), [] {
            if (!controlling()) return i18n::tr("not an animal");
            return g_label + (g_bird ? " (" + i18n::tr("flies") + ")" : g_water ? " (" + i18n::tr("swims") + ")" : "");
        })
        .action(i18n::tr("Attack"), i18n::tr("Lunge at the ped in front of you and bite, claw or ram it (R / pad B)."), [] {
            if (!controlling()) return util::notify(i18n::tr("Become an animal in Model Changer first").c_str());
            attack();
        })
        .exp()
        .action(i18n::tr("Jump"), i18n::tr("Jump, or hop for an animal that has no jump of its own (Space / pad A). A bird takes off."), [] {
            if (!controlling()) return util::notify(i18n::tr("Become an animal in Model Changer first").c_str());
            jump();
        })
        .exp()
        .action(i18n::tr("Call"), i18n::tr("Bark, growl, hiss or cry at the nearest ped (E / pad X)."), [] {
            if (!controlling()) return util::notify(i18n::tr("Become an animal in Model Changer first").c_str());
            sound();
        })
        .exp()
        .action(i18n::tr("Take Off / Land"), i18n::tr("Birds: into the air, or back down to the ground (Space / pad A; X / pad B lands)."), [] {
            if (!controlling()) return util::notify(i18n::tr("Become an animal in Model Changer first").c_str());
            takeOff();
        })
        .exp();
}
}  // namespace animals
