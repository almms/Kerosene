// Kerosene - Player.
//
// Every option here uses the natives and the re-apply rhythm ViceMenu ships with (tried in game on
// 2026-11-30): the game's own scripts set these states back, so toggles are re-applied every 500 ms
// (move rate and No Ragdoll every frame) and switching one off applies the "off" value once.
//
// No Ragdoll (0.10.0): held every frame, every ragdoll cause blocked, and the high-fall recovery, by lemonteaau
// (github.com/lemonteaau, pull request #16).
#include "kerosene.h"

namespace player {
namespace {
State S;
double g_nextSlow = 0;
double g_lastTick = 0;  // Run Speed frame time
int g_savedMaxWanted = -1;

void fillVitals(const Ped& p) {
    for (int i = 0; i < 6; ++i) {  // the six per-ped vitals {current, max}; 1 is the armour (a max only with a vest on)
        float mx = PED::VI_GET_PED_VITAL_MAX(p, i);
        if (mx > 0) PED::VI_SET_PED_VITAL(p, mx, i);
    }
}

void heal() {
    Ped p = game::me();
    ENTITY::SET_ENTITY_HEALTH(p, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), Entity{}, FALSE, FALSE);
    fillVitals(p);
}

// ---- Fast Health Regeneration and Armour Vest (0.11.0, from SixEyedVixen's pull request #68) ------------------------
// Regeneration: Kerosene tops the health up itself, 1.5 s after the last hit (as the game's own regeneration waits),
// then 4% of max health every half second: empty to full in about 13 s, never while dead or dying. Only natives Heal
// and the rest of Kerosene already use. #68 also set the game's health recharge multipliers (the GTA V-era player one
// and a per-ped one) to 8x every half second: the player one did nothing in game (2026-12-09) and the per-ped one is a
// third-party name nobody has checked, so they're left out.
constexpr double kRegenDelay = 1.5, kRegenStep = 0.5;
constexpr int kRegenParts = 25;  // 1/25 of max health a step
Ped g_regenPed;                  // whose health was read last (a switch of character starts over)
int g_regenHp = 0;
double g_regenAt = 0, g_nextRegen = 0;

void regenTick(const Ped& p, double now) {
    if (now < g_nextRegen) return;
    g_nextRegen = now + kRegenStep;
    const int hp = ENTITY::GET_ENTITY_HEALTH(p), max = ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE);
    if (p != g_regenPed) { g_regenPed = p; g_regenHp = hp; }
    if (hp < g_regenHp) g_regenAt = now + kRegenDelay;  // hit since the last step: wait first
    g_regenHp = hp;
    if (hp <= 0 || max <= 0 || hp >= max || now < g_regenAt || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) return;
    const int next = std::min(max, hp + std::max(1, max / kRegenParts));
    ENTITY::SET_ENTITY_HEALTH(p, next, Entity{}, FALSE, FALSE);  // as Heal does
    g_regenHp = next;
}

// Armour Vest: the armour is vital 1, which has a max only once the game gives the ped armour. Checked in game (Vodka,
// 2026-12-10, as Jason): no vitals at all before, the profile alone changed nothing, the vest gave vital 1 150 / 150.
// In three steps, so it works for whoever you are:
//   1. The player's armour profile, set on you (an unnamed native with joaat("standard_player_armour"), as worldsmith by
//      worldsmithh does it; #68): if that alone gives vital 1 a max, any ped has armour at once.
//   2. Otherwise a vest: the Wardrobe's Body Armor (Black: male 63EEBFA8, female AA9DECEF). Jason or Lucia (the
//      Wardrobe's own test, by the character's name) get it through their wardrobe; anyone else (a model you became)
//      on their live look, the way the NPC pages dress a ped.
//   3. Once vital 1 has a max: the profile again, and the vitals filled.
// Each step logs the six vitals, so a vest that goes on without armour shows which vital moved. 0.11.0's first build
// asked the inventory of the player ped itself, which isn't the ped the Wardrobe dresses (Jason's persistent
// character): it said "no wardrobe" to Jason. #68 reported the armour with 0x6FC6758E4241EB7C, which the NativeDB names
// GET_PED_TO_PLAYER_WEAPON_DAMAGE_MODIFIER: the vital is read instead.
constexpr int kArmourVital = 1;
constexpr uint32_t kVestMale = 0x63EEBFA8u, kVestFemale = 0xAA9DECEFu;
constexpr double kProfileWait = 0.75;  // after the profile alone
constexpr double kVestWait = 15.0;     // the Wardrobe dresses in a queued job that can take a while
enum class Vest { Idle, Profile, Wearing };
Vest g_vest = Vest::Idle;
double g_vestUntil = 0, g_vestNext = 0;
Ped g_vestPed;

float armourMax(const Ped& p) { return PED::VI_GET_PED_VITAL_MAX(p, kArmourVital); }
void armourProfile(const Ped& p) { PED::_0x3A50383585BB93AA(p, int(util::joaat("standard_player_armour"))); }
void logVitals(const char* when, const Ped& p) {
    std::string v;
    for (int i = 0; i < 6; ++i) v += util::fmt(" %d:%.0f/%.0f", i, PED::VI_GET_PED_VITAL(p, i), PED::VI_GET_PED_VITAL_MAX(p, i));
    util::log("armour: %s, vitals%s", when, v.c_str());
}
void armourOn(const Ped& p, const char* how) {
    armourProfile(p);
    fillVitals(p);
    logVitals(how, p);
    util::notify("Armour on: %.0f / %.0f", PED::VI_GET_PED_VITAL(p, kArmourVital), armourMax(p));
}
std::string armourText() {
    const Ped p = game::me();
    if (!p.valid() || !game::exists(p)) return "-";
    if (g_vest != Vest::Idle) return "...";
    const float mx = armourMax(p);
    if (!(mx > 0)) return i18n::tr("none");
    return util::fmt("%.0f / %.0f", PED::VI_GET_PED_VITAL(p, kArmourVital), mx);
}
void armourVest() {
    const Ped p = game::me();
    if (!p.valid() || !game::exists(p) || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) return util::notify("No player character right now");
    if (g_vest != Vest::Idle) return util::notify("The vest is on its way, a moment");
    if (armourMax(p) > 0) {  // armour already: a refill
        armourProfile(p);
        fillVitals(p);
        return util::notify("Armour refilled: %.0f / %.0f", PED::VI_GET_PED_VITAL(p, kArmourVital), armourMax(p));
    }
    logVitals("before", p);
    armourProfile(p);  // step 1
    g_vestPed = p;
    g_vest = Vest::Profile;
    g_vestUntil = util::now() + kProfileWait;
    g_vestNext = 0;
}
void vestTick(const Ped& p, double now) {
    if (g_vest == Vest::Idle || now < g_vestNext) return;
    g_vestNext = now + 0.25;
    if (p != g_vestPed || !game::exists(p)) { g_vest = Vest::Idle; return; }  // switched character: that request is over
    if (armourMax(p) > 0) {
        armourOn(p, g_vest == Vest::Profile ? "the profile gave armour" : "the vest gave armour");
        g_vest = Vest::Idle;
        return;
    }
    if (now < g_vestUntil) return;
    if (g_vest == Vest::Profile) {  // step 2: a vest
        logVitals("after the profile", p);
        const uint32_t vest = PED::IS_PED_MALE(p) ? kVestMale : kVestFemale;
        if (wardrobe::isStoryCharacter(p)) wardrobe::testWear(vest);  // Jason or Lucia: their wardrobe
        else wardrobe::wearOn(p, vest);                               // anyone else: their live look
        g_vest = Vest::Wearing;
        g_vestUntil = now + kVestWait;
        return;
    }
    g_vest = Vest::Idle;
    logVitals("no armour after the vest", p);
    util::notify("No armour: the vest didn't give any within 15 s (ViceHook.log has the vitals: please send it)");
}

// Wanted (0.10.1, Gamen0ut, pull request #58). Six stars: the game's cap is 5, and the wanted score is capped too, one point
// under the 6-star threshold (17011), so a raise to 6 stopped at 5. When the game gives the 6th star itself, a script calls
// SET_MAX_WANTED_LEVEL(6) and _SET_MAX_WANTED_LEVEL_2(20000) (traced in game: the "_2" native sets the score cap, not a
// level), so level 6 makes the same two calls; any lower level puts the 5-star cap back. Checked in game (larp): from 0
// stars, 6 stars on the HUD. research/wanted/NOTES.md.
constexpr int kSixStarScoreCap = 20000;
bool g_sixCap = false;          // the cap is at 6 (Set Wanted Level 6)
bool g_lockWanted = false;      // Lock Wanted Level
int g_lockedWanted = 0;
double g_nextWantedLock = 0;

void sixCapOff() {
    if (!g_sixCap) return;
    g_sixCap = false;
    if (!S.neverWanted) PLAYER::SET_MAX_WANTED_LEVEL(5);
}
void setWanted(int level) {
    Ped p = game::me();
    level = std::max(0, std::min(6, level));
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    if (level == 6) {
        PLAYER::SET_MAX_WANTED_LEVEL(6);
        PLAYER::_SET_MAX_WANTED_LEVEL_2(kSixStarScoreCap);
        g_sixCap = true;
    } else {
        sixCapOff();
    }
    if (level > 0) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(p, level);  // only raises, hence the clear first
}

void neverWantedChanged() {
    Ped p = game::me();
    if (S.neverWanted) {
        g_sixCap = false;
        g_savedMaxWanted = PLAYER::GET_MAX_WANTED_LEVEL();
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    } else {
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
        PLAYER::SET_MAX_WANTED_LEVEL(g_savedMaxWanted > 0 ? std::min(g_savedMaxWanted, 5) : 5);  // a 6 left by a 6-star chase: back to 5
    }
}

// Lock Wanted Level: the level is set back within a second when it moves. Never Wanted wins over it.
void wantedLockTick(const Ped& p, double now) {
    if (!g_lockWanted || S.neverWanted || now < g_nextWantedLock) return;
    g_nextWantedLock = now + 1.0;
    const int lv = PLAYER::GET_PLAYER_WANTED_LEVEL(p);
    if (lv != g_lockedWanted) {
        util::log("player: wanted level %d while locked: back to %d", lv, g_lockedWanted);
        setWanted(g_lockedWanted);
    }
}
std::string wantedText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 0.5;
    if (S.neverWanted) return s_text = i18n::tr("never");
    const int lv = PLAYER::GET_PLAYER_WANTED_LEVEL(game::me());
    return s_text = util::fmt(i18n::tr(lv == 1 ? "%d star" : "%d stars").c_str(), lv) + (g_lockWanted ? " " + i18n::tr("(locked)") : std::string());
}
}  // namespace

// Run Speed. GTA VI moves a ped on foot by its animation (root motion), so the speed can't simply be set:
//   - SET_PED_MOVE_RATE_OVERRIDE plays the legs faster, but its handler drops any rate above 1.15;
//   - SET_ENTITY_VELOCITY is overwritten by the animation the next frame, and warping the ped every frame stops it.
// What does move a ped on the ground is a relative force of type 1, every frame (measured in game 2026-12-02: sprint
// 7.0 m/s -> 7.5 at 0.6, 7.8 at 1.0, 8.0-8.4 at 1.5). The animation resets the velocity every frame, so on the ground
// the push doesn't build up: it adds about 0.8 m/s per unit of force for as long as it lasts. Up to 0.9.2 the force
// was capped at 1.5, which is why Run Speed only gave +15-20%. Now a controller finds the force that holds mult x the
// normal speed, up to 5x:
//   - feed-forward from the measured 0.8 m/s per unit, plus an integral term that corrects for slopes, surfaces, the
//     frame rate and whatever the measurement got wrong; it ramps in over 0.3 s, so you speed up instead of jumping;
//   - the push follows the way you're actually moving (strafing while aiming too), not just where you face;
//   - only on foot, on the ground, walking, running or sprinting, and only while you move at least half the normal
//     speed: pushing into a wall or a car does nothing, so you can't be squeezed through it;
//   - in the air the animation stops resetting the velocity, so a push there would add up frame after frame (a type-0
//     push of 3.0 once flung the player 230 m). So there's no push in the air, and for 0.6 s after the last push any
//     speed above what you had on the ground is taken off (SET_ENTITY_VELOCITY works in the air), in case the game
//     says "in the air" a frame late. A jump off a fast run keeps your run speed (at most the target) and never gains on it.
namespace {
constexpr float kPerUnit = 0.8f;    // m/s of extra speed per unit of force, on the ground (measured)
constexpr float kMaxForce = 70.f;   // enough for 5x sprint even if the push turns out half as strong as measured
constexpr float kIntegral = 2.5f;   // integral gain: about 0.5 s to correct a steady error
constexpr float kRampTime = 0.3f;
struct Boost {
    Ped ped;
    float integ = 0.f, ramp = 0.f;
    float groundSpeed = 0.f;      // speed to keep in a jump: the last on-ground speed, never above the target
    float sincePush = 99.f;       // seconds since the last push
    bool told = false;            // logged this time in the air
};
Boost g_boost;

void boostIdle(Boost& b) { b.integ = 0.f; b.ramp = 0.f; }
}  // namespace

void runBoost(const Ped& p, float mult, float dt) {
    Boost& b = g_boost;
    if (p != b.ped) { b = Boost{}; b.ped = p; }
    dt = std::max(0.f, std::min(0.1f, dt));
    b.sincePush += dt;
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::min(mult, 1.15f));
    const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, p, FALSE);  // GET_ENTITY_SPEED_VECTOR, world space (the SDK types its first argument wrong)
    const float hs = std::sqrt(v.x * v.x + v.y * v.y);
    const bool air = ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_FALLING(p) || PED::IS_PED_JUMPING(p);
    if (air || !PED::IS_PED_ON_FOOT(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_SWIMMING(p) || PED::IS_PED_CLIMBING(p) ||
        PED::IS_PED_VAULTING(p) || PED::IS_PED_DIVING(p) || TASK::IS_PED_GETTING_UP(p) || noclip::active()) {
        boostIdle(b);
        // Just left the ground after a push: take off anything above the speed you had on the ground.
        if (air && b.sincePush < 0.6f && hs > b.groundSpeed + 0.5f && hs > 0.1f) {
            const float k = b.groundSpeed / hs;
            ENTITY::SET_ENTITY_VELOCITY(p, game::vec(v.x * k, v.y * k, v.z));
            if (!b.told) util::log("run speed: in the air at %.1f m/s, held to the %.1f m/s you had on the ground", hs, b.groundSpeed);
            b.told = true;
        }
        return;
    }
    b.told = false;
    b.groundSpeed = hs;  // not boosting: whatever you had (lowered below once a target is known)
    const float base = TASK::IS_PED_SPRINTING(p) ? 7.0f : TASK::IS_PED_RUNNING(p) ? 4.5f : TASK::IS_PED_WALKING(p) ? 1.6f : 0.f;
    if (mult <= 1.001f || base <= 0.f || hs < 0.5f * base) { boostIdle(b); return; }  // standing, stopping, or blocked
    const float target = base * mult;
    // The frame you leave the ground can still read as "on the ground" and carry a push; keeping the target here, not
    // that frame's speed, means the push it got is taken back too.
    b.groundSpeed = std::min(hs, target);
    const float ff = (target - base) / kPerUnit;
    b.integ = std::max(-ff, std::min(kMaxForce, b.integ + kIntegral * (target - hs) * dt / kPerUnit));
    b.ramp = std::min(1.f, b.ramp + dt / kRampTime);
    // Faster than asked (downhill) lowers the integral term, down to no push at all. No hard cut-off: switching the push off
    // and on whenever you pass the target makes it flip between full and none every frame.
    const float force = std::max(0.f, std::min(kMaxForce, (ff + b.integ) * b.ramp));
    if (force <= 0.f) return;
    // The push goes the way you're moving, in your own frame (x right, y forward): the force call measured above is relative.
    const Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
    const float lx = (v.x * fw.y - v.y * fw.x) / hs, ly = (v.x * fw.x + v.y * fw.y) / hs;
    ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, game::vec(lx * force, ly * force, 0.f), game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
    b.sincePush = 0.f;
}

// The story wallet is inventory item 7C407083 in slot F8248DC6 of your story character; the record's quantity (+0x30) is the
// cash on the HUD (2480 -> 2447 when 33 was spent, 2026-12). This read is for the display; wallet.cpp changes it (research\cash\NOTES.md).
bool walletRecord(uint64_t guid[2], uint32_t* qty) {
    constexpr uint32_t kWalletItem = 0x7C407083u, kWalletSlot = 0xF8248DC6u;
    const int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, game::basePed());  // _INVENTORY_GET_INVENTORY_ID_FROM_PED
    if (inv == -1) return false;
    alignas(16) uint64_t zero[8] = {}, g[8] = {}, d[16] = {};
    if (!vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, zero, kWalletItem, kWalletSlot, g)) return false;  // INVENTORY_GET_GUID_FROM_ITEMID
    if (!vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, g, d, FALSE)) return false;                        // INVENTORY_GET_INVENTORY_ITEM
    guid[0] = g[0];
    guid[1] = g[1];
    memcpy(qty, reinterpret_cast<const uint8_t*>(d) + 0x30, 4);
    return true;
}

namespace {
// Player > Cash: "$12,345", refreshed at most twice a second while the row is on screen.
std::string cashText() {
    static double s_next = 0;
    static Ped s_who;
    static std::string s_text;
    const double t = util::now();
    const Ped who = game::me();
    if (t < s_next && who == s_who) return s_text;  // at once after a character change
    s_next = t + 0.5;
    s_who = who;
    uint64_t g[2] = {};
    uint32_t q = 0;
    int64_t own = 0;
    // 0.10.1: the cash of the character you control, from its own inventory ($0 when it has none yet)
    const wallet::Result r = wallet::creditSupported() ? wallet::cashOf(who, &own) : wallet::Result::Unsupported;
    if (r == wallet::Result::Ok) q = uint32_t(own);
    else if (r == wallet::Result::NoOwnWallet) return s_text = i18n::tr("no wallet");
    else if (!walletRecord(g, &q)) return s_text = i18n::tr("n/a");
    std::string digits = std::to_string(q), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return s_text = "$" + out;
}
}  // namespace

namespace {
int g_cashIdx = 3;  // $10,000
const int64_t kCashSteps[] = {1000, 2500, 5000, 10000, 15000, 20000};
std::string money(int64_t v) {
    std::string d = std::to_string(v), out;
    for (size_t i = 0; i < d.size(); ++i) {
        if (i && (d.size() - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return "$" + out;
}
std::vector<std::string> cashLabels() {
    std::vector<std::string> v;
    for (int64_t a : kCashSteps) v.push_back(money(a));
    return v;
}
bool g_lockCash = false, g_lockBuck = false, g_refilling = false;
int64_t g_lockedCash = -1, g_lockedBuck = -1;
double g_nextMoneyLock = 0;
int64_t walletNow() {  // your story character's wallet, -1 when it can't be read (or holds no cash item)
    uint64_t g[2] = {};
    uint32_t q = 0;
    return walletRecord(g, &q) ? int64_t(q) : -1;
}
int64_t buckNow() {
    int64_t all[4] = {};
    return wallet::balances(all) == wallet::Result::Ok ? all[1] : -1;
}
// After Add / Set Cash: Lock Cash keeps the new amount.
void noteCashChanged() {
    if (!g_lockCash) return;
    const int64_t c = walletNow();
    if (c >= 1) g_lockedCash = c;
}
int g_buckIdx = 4;  // $100,000
const int64_t kBuckSteps[] = {1000, 5000, 15000, 50000, 100000, 500000, 1000000, 10000000, 100000000, 999999999};
std::vector<std::string> buckLabels() {
    std::vector<std::string> v;
    for (int64_t a : kBuckSteps) v.push_back(money(a));
    return v;
}
// Player > BuckMe: your bank balance as the game counts it (every bank account), at most once a second while on screen.
std::string buckText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 1.0;
    int64_t all[4] = {};
    return s_text = wallet::balances(all) == wallet::Result::Ok ? money(all[1]) : i18n::tr("n/a");
}
void buckChange(bool absolute) {
    const int64_t amount = kBuckSteps[std::max(0, std::min(g_buckIdx, int(sizeof kBuckSteps / sizeof *kBuckSteps) - 1))];
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after, wallet::Bucket::Bank)
                                      : wallet::add(amount, &before, &after, wallet::Bucket::Bank);
    if (r == wallet::Result::Ok) {
        if (g_lockBuck) g_lockedBuck = std::max(g_lockedBuck, after);
        util::notify("BuckMe %s -> %s. The game's bank screens show it once you open them", money(before).c_str(), money(after).c_str());
        if (after < before + amount && !absolute) util::notify("BuckMe holds at most %s here", money(wallet::kBuckMeCap).c_str());
    }
    else if (r == wallet::Result::AtLimit) util::notify("BuckMe is already at %s", money(wallet::kBuckMeCap).c_str());
    else util::notify("BuckMe not changed: %s", wallet::text(r));
}
// Add Cash (0.10.1): the game pays the character you control (a job: it waits for the game to book it). It works from $0,
// and for an NPC or model you play as that has a wallet of its own. Where that can't run, the wallet's own change.
void cashChange(bool absolute);
void addCash() {
    const int64_t amount = kCashSteps[std::max(0, std::min(g_cashIdx, int(sizeof kCashSteps / sizeof *kCashSteps) - 1))];
    if (!wallet::creditSupported()) return cashChange(false);
    const Ped who = game::me();
    jobs::post("Adding cash", [who, amount] {
        int64_t before = 0, after = 0;
        const wallet::Result r = wallet::credit(who, amount, &before, &after);
        if (r == wallet::Result::Ok) {
            noteCashChanged();
            util::notify("Cash %s -> %s. The game shows it after your next purchase or shop visit", money(before).c_str(), money(after).c_str());
            if (after < before + amount) util::notify("The wallet holds at most %s; bigger purchases come out of your BuckMe account", money(wallet::kWalletCap).c_str());
        } else if (r == wallet::Result::AtLimit) {
            util::notify("The wallet is already at %s, the most it holds", money(wallet::kWalletCap).c_str());
        } else {
            util::notify("Cash not changed: %s", wallet::text(r));
        }
    });
}
void cashChange(bool absolute) {
    const int64_t amount = kCashSteps[std::max(0, std::min(g_cashIdx, int(sizeof kCashSteps / sizeof *kCashSteps) - 1))];
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after) : wallet::add(amount, &before, &after);
    if (r == wallet::Result::Ok) {
        util::notify("Cash %s -> %s. The game shows it after your next purchase or shop visit", money(before).c_str(), money(after).c_str());
        if (after < before + amount && !absolute) util::notify("The wallet holds at most %s; bigger purchases come out of your BuckMe account", money(wallet::kWalletCap).c_str());
    }
    else util::notify("Cash not changed: %s", wallet::text(r));
    if (r == wallet::Result::Ok) noteCashChanged();
}

// Lock Cash / Lock BuckMe (0.10.1, Gamen0ut, pull request #58; checked in game: cash held through purchases, BuckMe back
// after spending). Cash: your story character's wallet is set back to the locked amount every 2 s (spending and earning are
// both undone); an emptied wallet is paid back in (Add Cash's way) while you're your story character. BuckMe: topped back up
// when it drops (a higher balance stays). Add / Set change the amounts they keep.
void moneyLockTick(double now) {
    if ((!g_lockCash && !g_lockBuck) || now < g_nextMoneyLock) return;
    g_nextMoneyLock = now + 2.0;
    if (!wallet::supported()) return;
    // Cash: only while you're your story character. Its wallet is what's read, and the wallet's set call writes to the
    // character you control, so as an NPC the lock waits (and picks up again when you're back).
    if (g_lockCash && g_lockedCash >= 1 && !game::transformed()) {
        const int64_t c = walletNow();
        if (c >= 1 && c != g_lockedCash) {
            util::log("player: cash %lld while locked: back to %lld", (long long)c, (long long)g_lockedCash);
            wallet::set(g_lockedCash);
        } else if (c < 1 && !g_refilling && wallet::creditSupported()) {
            g_refilling = true;  // spent to $0: the cash item is gone, so it's paid back in (a job: it waits for the game)
            const Ped who = game::me();
            const int64_t want = g_lockedCash;
            if (!jobs::post("Refilling locked cash", [who, want] {
                    int64_t before = 0, after = 0;
                    const wallet::Result r = wallet::credit(who, want, &before, &after);
                    util::log("player: locked cash was empty: paid %lld back in (%s)", (long long)want, wallet::text(r));
                    g_refilling = false;
                }))
                g_refilling = false;
        }
    }
    if (g_lockBuck && g_lockedBuck >= 0) {
        const int64_t b = buckNow();
        if (b >= 0 && b < g_lockedBuck) {
            util::log("player: BuckMe %lld while locked: back to %lld", (long long)b, (long long)g_lockedBuck);
            wallet::add(g_lockedBuck - b, nullptr, nullptr, wallet::Bucket::Bank);
        }
    }
}

// No Ragdoll. SET_PED_CAN_RAGDOLL alone, re-applied every half second, didn't keep you on your feet: at six stars
// explosions still knocked the player down, then the slow get-up, with God Mode and No Ragdoll both on. So it's held
// every frame, and the player's bumps and every cause the ragdoll blocking flags name are blocked too (tried in game
// on 2026-12-07 under larp: 40 bursts of explosions within 20 m at six stars, never a ragdoll or a get-up).
// The flags are GTA V's eRagdollBlockingFlags (bodyguards' resistKnockdown uses 1 | 16: bullet impacts, bumps):
// every cause but RBF_ALLOW_BLOCK_DEAD_PED (1 << 12).
constexpr int kRagdollBlock = 0x3FFFF & ~(1 << 12);

// High-fall recovery while No Ragdoll is on: RAGE's high-fall task normally exits on landing by switching to
// NM ragdoll. When ragdoll is blocked every frame, a ped landing from a high fall can stay stuck in the
// mid-air flailing loop on the ground until No Ragdoll is toggled off — and in build 1.0.2.1 IS_PED_FALLING
// and IS_PED_FALLING_OVER both read false throughout (tested in game on 2026-12-08: 30.4 m and 44.6 m drops).
// Track high airborne drops via IS_ENTITY_IN_AIR and clear the stuck fall task right after touchdown (plus a
// stationary-in-air fallback if IS_ENTITY_IN_AIR stays set after landing on a ledge or prop).
// Never while a Kerosene teleport runs (it holds you in the air while the ground loads, then drops you) or across a
// jump of more than kTeleportStep in one frame (the game's or a mission's teleport, not a fall). 1.0.2.1 has no
// cutscene or player-control native, so a mission's own scripted drop of 3.5 m or more is stood up too: this only
// runs while No Ragdoll is on. A character switch gives the ped left behind its ragdoll back (letGo).
double g_highLandAt = 0;
double g_airStuckSince = 0;
double g_fallClearUntil = 0;
float g_airPeakZ = 0.f;
float g_airAnchorZ = 0.f;
float g_prevAirZ = 0.f;
bool g_wasInAir = false;
float g_lastZ = 0.f;      // the last height seen, to tell a teleport from a fall
bool g_haveLastZ = false;
Ped g_heldPed;            // the ped No Ragdoll is held on (a character switch moves it)

// More than this between two frames is a teleport (ours, the game's or a mission's), not a fall: even at 15 fps a
// falling ped covers about 4 m a frame.
constexpr float kTeleportStep = 15.f;

void resetFallTrack() {
    g_highLandAt = 0;
    g_airStuckSince = 0;
    g_wasInAir = false;
    g_haveLastZ = false;
}

void holdUp(const Ped& p) {
    PED::SET_PED_CAN_RAGDOLL(p, FALSE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(p, FALSE);
    PED::SET_RAGDOLL_BLOCKING_FLAGS(p, kRagdollBlock);
}

// No Ragdoll off for a ped: what holdUp set, undone.
void letGo(const Ped& p) {
    PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(p, TRUE);
    PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(p, Hash(kRagdollBlock));
}

void recoverStuckFall(const Ped& p, double now) {
    if (!PED::IS_PED_ON_FOOT(p) || ENTITY::IS_ENTITY_DEAD(p) || S.freeze || noclip::active() ||
        ENTITY::IS_ENTITY_IN_WATER(p) || PED::IS_PED_SWIMMING(p) || PED::IS_PED_DIVING(p) ||
        PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) || PED::IS_PED_IN_PARACHUTE_FREE_FALL(p) || teleport::busy()) {
        resetFallTrack();  // teleport::busy: a teleport holds you in the air while the ground loads, then drops you
        return;
    }
    const bool inAir = ENTITY::IS_ENTITY_IN_AIR(p) != FALSE;
    const float z = game::coords(p).z;
    if (g_haveLastZ && std::fabs(z - g_lastZ) > kTeleportStep) resetFallTrack();  // moved, not fell: start over
    g_lastZ = z;
    g_haveLastZ = true;
    bool recover = false;

    if (inAir) {
        if (!g_wasInAir) {
            // Preserve the earlier peak if the ped bounces briefly right after a high landing.
            if (g_highLandAt == 0.0 || z > g_airPeakZ) g_airPeakZ = z;
            g_wasInAir = true;
            g_highLandAt = 0.0;
            g_airStuckSince = 0.0;
            g_prevAirZ = z;
            g_airAnchorZ = z;
        } else {
            if (z > g_airPeakZ) g_airPeakZ = z;
            const float stepDz = std::fabs(z - g_prevAirZ);
            g_prevAirZ = z;
            if (g_airPeakZ - z >= 3.5f) {
                if (g_airStuckSince == 0.0) {
                    if (stepDz < 0.03f) {
                        g_airStuckSince = now;
                        g_airAnchorZ = z;
                    }
                } else if (std::fabs(z - g_airAnchorZ) > 0.25f) {
                    g_airStuckSince = 0.0;
                } else if (now >= g_fallClearUntil && now - g_airStuckSince >= 0.25) {
                    recover = true;
                }
            }
        }
    } else if (g_wasInAir) {
        g_wasInAir = false;
        g_airStuckSince = 0.0;
        if (g_airPeakZ - z >= 3.5f) g_highLandAt = now;
    }

    if (!recover && g_highLandAt > 0.0 && !inAir && now >= g_fallClearUntil && now - g_highLandAt >= 0.10)
        recover = true;

    if (!recover) return;
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
    ENTITY::SET_ENTITY_VELOCITY(p, game::vec(0.f, 0.f, 0.f));
    resetFallTrack();
    g_fallClearUntil = now + 0.35;
}
}  // namespace

State& state() { return S; }

// Super Jump (Player; 0.11.0, from Gamen0ut's pull request #67). No super-jump native in this build (only IS_PED_JUMPING, TASK_JUMP), so the jump is the game's own
// and Kerosene shapes it (all of it found in game on 1.0.2.1 under larp, 2026-12-10, from per-frame logs):
//   - take-off: once the jump has left the ground, the upward speed is set to what reaches the height asked (v = sqrt(2 g h))
//     for the first 0.12 s in the air; Jump Forward sets as much speed forward, the way you're running or facing (45 degrees);
//   - the flight: a moment in, the game ignores SET_ENTITY_VELOCITY, pulls a jumping ped down about 3x normal gravity (a
//     "15 m" jump topped out at 6 m), cuts the climb when it switches to falling (about 1 s in) and brakes the run. A push
//     (APPLY_FORCE_TO_ENTITY, world directions) still works, so each frame Kerosene pushes what's missing from the flight it
//     wants: normal gravity up and down, and the take-off speed along the ground. Measured: a push of 1 adds about 0.2 m/s
//     in a frame; gains of 2 / 4 (cap 25) swung the speed between +24 and -26 m/s, 0.3 / 0.5 (cap 4) was steady but too
//     weak, 0.8 / 2 (4 along the ground), cap 20 holds the run (26-28 of 31 m/s at 45 degrees) and gets near the height
//     (20 m: about 17; 50 m: about 38, the cut at the top costs the rest). The game's reading flips by about 3 m/s every
//     other frame, so two frames are averaged;
//   - a wall: six frames in a row covering under a third of the distance asked, and the push along the ground stops (a
//     high enough jump lets the game climb it instead);
//   - the landing: falling faster than 15 m/s, the last few metres are slowed to 12 m/s, and on touchdown from 3.5 m or
//     more the game's high-fall tasks are cleared at once (it ragdolled from 19 m up even with ragdoll blocked), the way No
//     Ragdoll's high-fall recovery does it (lemonteaau, #16).
// From the take-off until a second after landing you can't be hurt and don't ragdoll; what God Mode / No Ragdoll keep on
// their own is left as they want it.
// Changes from #67 (its tuning, measured in game, is untouched): a jump ends at once when Noclip, Freeze Player, a
// vehicle, a teleport or death takes over mid-air (it went on pushing); after the touchdown nothing pushes again, so a
// bounce can't resume the flight's push (whose climb term, a second in, pulls hard down); and while no jump is on, one
// native a frame (IS_PED_JUMPING) instead of three.
namespace {
constexpr float kGravity = 9.81f;
constexpr float kLiftTime = 0.12f;
constexpr float kSafeFall = 15.f, kLandSpeed = 12.f;  // m/s
// The in-air push: per m/s missing (P), per m/s x s (I), its cap (see above).
constexpr float kPushP = 0.8f, kPushI = 2.0f, kPushMax = 20.f;
constexpr float kPushIGround = 4.0f;  // along the ground (2.0 kept the run at 75%)
struct Jump {
    Ped ped;
    bool active = false, lifted = false;
    float inAir = 0.f, landed = 0.f;
    float hx = 0.f, hy = 0.f;  // the speed along the ground to keep in the flight
    bool carry = false;
    int blocked = 0;           // frames in a row that covered much less than asked
    Vector3 last{};            // where the last frame was
    float topZ = 0.f;          // the highest point of the jump
    float up = 0.f, flight = 0.f;  // the take-off's upward speed, and the time since (the flight is computed from them)
    float ix = 0.f, iy = 0.f, iz = 0.f;  // the push's integral terms
    Vector3 prevV{};                     // last frame's reading (two are averaged)
    bool havePrev = false;
    float dx = 0.f, dy = 0.f;  // Jump Forward: the way you're heading at the take-off (unit)
    bool touched = false;      // back on the ground once: from then on only the landing's protection, no push
    bool readyAgain = false;   // on the ground after it and no longer jumping: the next jump is a new super jump
};
Jump g_jump;

void jumpProtect(const Ped& p, bool on) {
    if (on) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE);
        holdUp(p);
        return;
    }
    if (!S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
    if (!S.noRagdoll) letGo(p);
}

void jumpEnd() {
    if (g_jump.active && g_jump.ped.valid() && game::exists(g_jump.ped)) jumpProtect(g_jump.ped, false);
    g_jump.active = g_jump.lifted = false;
}

// Something else has the ped mid-jump: Noclip, Freeze Player, a vehicle, a teleport, or it's down.
bool jumpTakenOver(const Ped& p) {
    return noclip::active() || S.freeze || teleport::busy() || !PED::IS_PED_ON_FOOT(p) || PED::IS_PED_DEAD_OR_DYING(p, TRUE);
}

// A jump leaving the ground: the way you're heading, and the protection on.
void jumpStart(Jump& j, const Ped& p) {
    j.active = true;
    j.lifted = false;
    j.inAir = j.landed = 0.f;
    j.hx = j.hy = 0.f;
    j.carry = false;
    j.blocked = 0;
    j.touched = j.readyAgain = false;
    {  // the way you're heading: where you're moving, or where you face when standing
        const Vector3 v0 = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, p, FALSE);
        const float h0 = std::hypot(v0.x, v0.y);
        const Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
        const float hf = std::max(0.001f, std::hypot(fw.x, fw.y));
        j.dx = h0 > 1.f ? v0.x / h0 : fw.x / hf;
        j.dy = h0 > 1.f ? v0.y / h0 : fw.y / hf;
    }
    j.last = game::coords(p);
    j.topZ = j.last.z;
    jumpProtect(p, true);
}

void superJump(const Ped& p, float height, float dt) {
    Jump& j = g_jump;
    if (p != j.ped) { jumpEnd(); j = Jump{}; j.ped = p; }
    dt = std::max(0.f, std::min(0.1f, dt));
    if (!j.active) {  // one native a frame until a jump starts
        if (!PED::IS_PED_JUMPING(p) || !PED::IS_PED_ON_FOOT(p) || PED::IS_PED_SWIMMING(p) || PED::IS_PED_CLIMBING(p) ||
            PED::IS_PED_RAGDOLL(p) || noclip::active() || S.freeze || teleport::busy())
            return;
        jumpStart(j, p);
    }
    if (jumpTakenOver(p)) { jumpEnd(); return; }
    const bool air = ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_FALLING(p);
    holdUp(p);  // every frame of the jump: the landing mustn't knock you down
    if (!j.lifted) {
        if (!air) {
            if (!PED::IS_PED_JUMPING(p)) jumpEnd();  // the jump never left the ground (blocked, cancelled)
            return;
        }
        j.inAir += dt;
        const Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, p, FALSE);  // GET_ENTITY_SPEED_VECTOR, world space
        const float up = std::sqrt(2.f * kGravity * std::max(1.f, height));
        if (S.jumpForward) {  // 45 degrees: as fast forward as up, the way you were heading
            j.hx = j.dx * up;
            j.hy = j.dy * up;
            ENTITY::SET_ENTITY_VELOCITY(p, game::vec(j.hx, j.hy, std::max(v.z, up)));
        } else {
            if (v.z < up) ENTITY::SET_ENTITY_VELOCITY(p, game::vec(v.x, v.y, up));
            if (std::hypot(v.x, v.y) > std::hypot(j.hx, j.hy)) j.hx = v.x, j.hy = v.y;  // the take-off's speed along the ground
        }
        if (j.inAir >= kLiftTime) {
            j.lifted = true;
            j.carry = std::hypot(j.hx, j.hy) > 0.5f;
            j.up = up;
            j.flight = 0.f;
            j.ix = j.iy = j.iz = 0.f;
            j.havePrev = false;
        }
        return;
    }
    const Vector3 at = game::coords(p);
    if (air && !j.touched) {
        j.landed = 0.f;
        j.topZ = std::max(j.topZ, at.z);
        Vector3 v = vh::invoke<Vector3>(0x95BE623A0D24F67Eull, p, FALSE);
        j.flight += dt;
        if (j.carry) {
            const float want = std::hypot(j.hx, j.hy) * dt, moved = std::hypot(at.x - j.last.x, at.y - j.last.y);
            j.blocked = (want > 0.02f && moved < want / 3.f) ? j.blocked + 1 : 0;
            if (j.blocked >= 6) j.carry = false;  // against a wall: let it be
        }
        // The push: what's missing from the flight Kerosene wants, in world directions; the integral terms carry the steady
        // part (the game's extra gravity and braking), all capped. Up and down always, along the ground while moving freely.
        Vector3 m = v;
        if (j.havePrev) { m.x = 0.5f * (v.x + j.prevV.x); m.y = 0.5f * (v.y + j.prevV.y); m.z = 0.5f * (v.z + j.prevV.z); }
        j.prevV = v;
        j.havePrev = true;
        const float ex = j.carry ? j.hx - m.x : 0.f, ey = j.carry ? j.hy - m.y : 0.f;
        const float ez = v.z < -kSafeFall ? 0.f : (j.up - kGravity * j.flight) - m.z;
        auto clampPush = [](float x) { return std::max(-kPushMax, std::min(kPushMax, x)); };
        j.ix = j.carry ? clampPush(j.ix + ex * dt) : 0.f;
        j.iy = j.carry ? clampPush(j.iy + ey * dt) : 0.f;
        j.iz = clampPush(j.iz + ez * dt);
        const float fx = clampPush(kPushP * ex + kPushIGround * j.ix), fy = clampPush(kPushP * ey + kPushIGround * j.iy);
        const float fz = clampPush(kPushP * ez + kPushI * j.iz);
        ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, game::vec(fx, fy, fz), game::vec(0, 0, 0), 0, FALSE, TRUE, TRUE, FALSE, TRUE);
        bool set = false;
        if (v.z < -kSafeFall) {
            float gz = 0.f;
            if (game::groundZ(at, &gz) && at.z - gz < std::max(4.f, -v.z * 0.25f) && at.z > gz - 1.f) { v.z = -kLandSpeed; set = true; }
        }
        if (set) ENTITY::SET_ENTITY_VELOCITY(p, game::vec(v.x, v.y, v.z));
        j.last = at;
        return;
    }
    j.last = at;
    if (air) return;  // a bounce after the touchdown: still protected, nothing pushed
    j.touched = true;
    // Jumping again within the landing's second: a new super jump (#67 kept the old one, so it was a plain jump). Only
    // once the game has stopped calling it a jump on the ground, so one long jump can't take off twice.
    if (!PED::IS_PED_JUMPING(p)) j.readyAgain = true;
    else if (j.readyAgain) { jumpStart(j, p); return; }
    if (j.landed == 0.f && j.topZ - at.z >= 3.5f) {  // touchdown from high up: no high-fall flailing, no ragdoll
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
        ENTITY::SET_ENTITY_VELOCITY(p, game::vec(0.f, 0.f, 0.f));
        j.topZ = at.z;
    }
    j.landed += dt;
    if (j.landed >= 1.0f) jumpEnd();  // a second on the ground: the landing is over
}
}  // namespace


void applyOffs(const State& b) {
    Ped p = game::me();
    if (!p.valid()) return;
    if (b.god && !S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
    if (b.superJump && !S.superJump) jumpEnd();
    if (b.invisible && !S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    if (b.freeze && !S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
    if (b.policeIgnore && !S.policeIgnore) PLAYER::SET_POLICE_IGNORE_PLAYER(p, FALSE);
    if (b.everyoneIgnore && !S.everyoneIgnore) PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, FALSE);
    if (b.noRagdoll && !S.noRagdoll) {
        letGo(p);
        if (g_heldPed.valid() && g_heldPed != p && game::exists(g_heldPed)) letGo(g_heldPed);
        g_heldPed = Ped{};
        resetFallTrack();
    }
    if (b.neverWanted != S.neverWanted) neverWantedChanged();
    if (std::fabs(b.runSpeed - 1.f) > 0.001f && std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
    g_nextSlow = 0;  // apply the "on" side at once
}

void reset() {
    State before = S;
    S = State{};
    applyOffs(before);
}

// ---- Focus (0.10.1): the meter behind slow motion while you aim is the player's special ability, slot 0. Unlimited Focus
// is woxa99's (pull request #20); it goes through the game's named special-ability natives, as Gamen0ut's Infinite Focus
// does (pull request #56: checked in game on 1.0.2.1, the bar stayed full through 45 s of Focus), not #20's unnamed
// setter. Nothing is patched; a character whose Focus is off (locked by the story, or a ped without one) is left alone.
namespace {
constexpr int kFocusSlot = 0;
constexpr float kFocusCharge = 100.f;  // the game caps each charge (about 7 at Focus level 1, where 13 is full)
bool focusNatives() {
    static const bool ok = game::nativeOk(0xA062B76B21937A68ull) && game::nativeOk(0x8C63A2329E25363Cull) &&
                           game::nativeOk(0xCB46515410D66217ull);  // IS_SPECIAL_ABILITY_ENABLED, VI_CHARGE_..., VI_GET_..._AMOUNT
    return ok;
}
bool focusOn(const Ped& p) { return focusNatives() && game::exists(p) && PLAYER::IS_SPECIAL_ABILITY_ENABLED(p, kFocusSlot); }
float focusAmount(const Ped& p) { return PLAYER::VI_GET_PLAYER_SPECIAL_ABILITY_AMOUNT(p, kFocusSlot); }
// Full: charged until a charge adds nothing (each one is capped, and a higher Focus level holds more).
bool refillFocus() {
    const Ped p = game::me();
    if (!focusOn(p)) return false;
    float was = focusAmount(p);
    for (int i = 0; i < 12; ++i) {
        PLAYER::VI_CHARGE_SPECIAL_ABILITY(p, kFocusSlot, kFocusCharge, TRUE, FALSE);
        const float now = focusAmount(p);
        if (now <= was + 0.01f) break;
        was = now;
    }
    return true;
}
std::string focusText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 0.5;
    const Ped p = game::me();
    if (!focusNatives() || !game::exists(p)) return s_text = "";
    if (!PLAYER::IS_SPECIAL_ABILITY_ENABLED(p, kFocusSlot)) return s_text = i18n::tr("off");
    return s_text = util::fmt("%.1f", focusAmount(p));
}
double g_nextFocus = 0;
}  // namespace

int buildMenu(int wardrobeM, int modelChangerM, int animsM) {
    int id = ui::create("Player", "player");
    // Each toggle remembers the state before the change so applyOffs() can undo exactly that.
    auto changed = [](bool State::*flag) {
        return [flag] { State b = S; b.*flag = !(S.*flag); applyOffs(b); };
    };
    // 0.11.0: the Player page is one screen of the things reached for most (God Mode, Heal) and the pages behind them,
    // grouped by what they're for: the wanted level, health and abilities, movement, looks (Wardrobe, Model Changer,
    // Animations, now under Player), first person, money and the story. Pages split off this one keep their rows'
    // remembered values under "player" (Menu::rememberAs), so nothing saved before is lost.
    const int cashM = ui::create("Cash & Bank");
    const int wantedM = ui::create("Wanted Level", "wanted");
    const int heatM = ui::create("Heat", "heat");
    const int abilitiesM = ui::create("Health & Abilities", "player_abilities");
    const int movementM = ui::create("Movement", "player_movement");
    const int firstPersonM = ui::create("First Person", "player_first_person");
    const int storyM = ui::create("Jason & Lucia", "jason_lucia");
    for (int sub : {abilitiesM, movementM, firstPersonM, storyM}) ui::get(sub).rememberAs = "player";
    ui::get(heatM).newIn = "0.11.0";  // NEW on the Heat link until it's opened
    ui::get(heatM).remember = false;  // a heat doesn't outlive the session: its switches never come back (Remember Options)
    const int criminalM = criminal::buildMenu();
    const int relationM = relation::buildMenu();
    ui::get(id)
        .toggle("God Mode", &S.god, "Invincible and immune to damage. Re-applied every half second, because the game's scripts reset it.",
                changed(&State::god))
        .action("Heal & Restore Vitals", "Full health and all six vitals (armour too, while you wear a vest).", [] { heal(); util::notify("Healed"); })
        .link("Wanted Level", wantedM, "Clear it, set it from 0 to 6 stars, lock it, Never Wanted, the police ignoring you, or "
              "clear the heat.")
        .val(wantedText)
        .link("Health & Abilities", abilitiesM, "Fast health regeneration, an armour vest, No Ragdoll, unlimited stamina and "
              "Focus, invisibility, and nobody reacting to you.")
        .link("Movement", movementM, "Noclip, Run Speed up to 5x, Super Jump up to 50 m, and Freeze Player.")
        .link("Wardrobe", wardrobeM, "Your clothes, hair, tattoos and accessories from the game's whole catalog (Jason's and "
              "Lucia's wardrobe, or the model you became), and Jason's and Lucia's Body Shape.")
        .link("Model Changer", modelChangerM, "Become any ped: story characters, police, gangs, animals; the person you face; "
              "your Saved NPCs and looks.")
        .link("Animations", animsM, "Every scenario animation in the game (dance, smoke, sit, lean, phone, workout...), on you or "
              "the peds around you.")
        .link("First Person", firstPersonM, "The game's own first-person view, also in vehicles (hotkey: Settings > Hotkeys).")
        .val([] { return std::string(firstperson::on() ? "On" : "Off"); })
        .link("Cash & Bank", cashM, "Your wallet and your BuckMe bank balance: see them, add to them, set the wallet.")
        .link("Jason & Lucia", storyM, "Their Criminal Profile, their Relationship, and bringing the other one to you.");
    // ---- Health & Abilities ----
    ui::get(abilitiesM)
        .toggle("Fast Health Regeneration", &S.regen, "Your health refills by itself, fast: 1.5 s after the last hit, from empty to "
                "full in about 13 s. Never while you're down.")
        .markNew("0.11.0")
        .action("Armour Vest", "Gives you armour and fills it, whoever you are: the game's armour profile first, then if that "
                "isn't enough a Body Armor vest (Jason or Lucia through their wardrobe, anyone else on their look). Already "
                "armoured: refills it.", [] { armourVest(); })
        .markNew("0.11.0")
        .info("Armour", "Your armour now, and the most it holds: \"none\" without armour.", armourText)
        .markNew("0.11.0")
        .toggle("No Ragdoll", &S.noRagdoll, "You don't fall over when hit, explosions included.", changed(&State::noRagdoll))
        .toggle("Unlimited Stamina", &S.stamina, "Sprint forever.")
        .toggle("Unlimited Focus", &S.focus, "The Focus meter (the bar behind slow motion while you aim) never runs out: it's topped "
                "up four times a second, so slow motion lasts as long as you aim. For whoever you control, while their Focus is on "
                "(the story unlocks it).")
        .action("Refill Focus", "Fills the Focus meter now. Value: the meter as the game counts it (13 is full at Focus level 1; "
                "off: this character's Focus is off).", [] {
            util::notify(refillFocus() ? "Focus refilled" : "No Focus to refill: this character's Focus is off");
        })
        .val(focusText)
        .toggle("Invisible", &S.invisible, "Hides your character.", changed(&State::invisible))
        .toggle("Everyone Ignores You", &S.everyoneIgnore, "No ped reacts to you.", changed(&State::everyoneIgnore));
    // ---- Movement ----
    noclip::toggleRow(ui::get(movementM));
    ui::get(movementM)
        .real("Run Speed", &S.runSpeed, 1.0f, 5.0f, 0.25f, "%.2fx", "How fast you walk, run and sprint on foot, up to 5x (2x is a fast sprint, 5x keeps up with traffic). You're pushed along the way you're moving while you're on the ground; a jump keeps your speed but never adds to it.",
              [] { if (std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(game::me(), 1.0f); })
        .toggle("Super Jump", &S.superJump, "Your jumps go up to the height below, and you keep your run. You can't be hurt or "
                "knocked down from the take-off until a second after landing, and you land on your feet.", changed(&State::superJump))
        .markNew("0.11.0")
        .real("Jump Height", &S.jumpHeight, 2.0f, 50.0f, 1.0f, "%.0f m", "How high a super jump goes, in metres (a normal jump is "
              "under 1 m; 10 m clears a house). Up to about 20 m you get close to it; higher, the game cuts the climb near the "
              "top (50 m reaches about 38 m).")
        .markNew("0.11.0")
        .toggle("Jump Forward (45\xC2\xB0)", &S.jumpForward, "Super jumps leave at 45 degrees, the way you're running (or facing): "
                "as fast forward as up. You land about four times the jump height away (15 m: about 60 m).")
        .markNew("0.11.0")
        .toggle("Freeze Player", &S.freeze, "Locks your character in place.", changed(&State::freeze))
        .noSave();  // never frozen by itself at a game start (Remember Options)
    // ---- First Person ----
    firstperson::rows(ui::get(firstPersonM));
    // ---- Jason & Lucia ----
    ui::get(storyM)
        .link("Criminal Profile", criminalM, "Jason's and Lucia's criminal profile, from Professional to Irredeemable: set it, "
              "fine-tune its score, or lock it.")
        .link("Relationship", relationM, "Jason and Lucia's relationship, from 0 to 100: see it, set it past what the story "
              "allows, or lock it.")
        .val([] {
            static double s_next = 0;
            static std::string s_text;
            const double t = util::now();
            if (t >= s_next) {
                s_next = t + 1.0;
                const float v = relation::current();
                s_text = v >= 0.f && v <= 100.f ? util::fmt("%.0f", v) : std::string();
            }
            return s_text;
        })
        .action("Bring Other Protagonist", "Moves the other story character in front of you.", [] {
            Ped o = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
            if (!game::exists(o)) return util::notify("The other character is not available");
            game::teleport(o, game::offset(game::me(), 0, 2.5f, 0));
            util::notify("Brought the other character");
        });
    // ---- Cash & Bank page ----
    // ---- Wanted Level page (0.10.1, Gamen0ut, pull request #58) ----
    ui::get(wantedM)
        .info("Wanted Level", "Your wanted level now.", wantedText)
        .toggle("Never Wanted", &S.neverWanted, "Keeps your wanted level at zero and the cap at 0 stars. Wins over Lock Wanted Level.",
                changed(&State::neverWanted))
        .toggle("Police Ignore You", &S.policeIgnore, "Police won't react to you.", changed(&State::policeIgnore))
        .rememberUnder("player")  // on the Player page before 0.11.0: its remembered value comes back here
        .action("Clear Wanted Level", "Clears your current wanted level (and puts the usual 5-star cap back after 6 stars). During "
                "a chase the police may still have the crime and come back at a lower level: Never Wanted ends it for good.", [] {
            sixCapOff();
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(game::me());
            if (g_lockWanted) g_lockedWanted = 0;
            util::notify("Wanted level cleared");
        })
        .integer("Stars", &S.wanted, 0, 6, 1, "%d", "Pick a level, then Set Wanted Level. 6 is the sixth star, above the game's "
                 "usual cap of 5, the way the game allows it at its highest level.")
        .action("Set Wanted Level", "Clears, then raises your wanted level to the stars above.", [] {
            if (S.neverWanted) return util::notify("Never Wanted is on: turn it off first");
            setWanted(S.wanted);
            if (g_lockWanted) g_lockedWanted = S.wanted;
            util::notify(S.wanted == 1 ? "Wanted level %d star" : "Wanted level %d stars", S.wanted);  // the game applies it a moment later
        })
        .toggle("Lock Wanted Level", &g_lockWanted, "Keeps your wanted level where it is now (or where Set Wanted Level puts it) "
                "whatever you do: stars you'd earn or lose are set back within a second. Never Wanted wins over it.", [] {
            if (!g_lockWanted) return;
            g_lockedWanted = PLAYER::GET_PLAYER_WANTED_LEVEL(game::me());
            util::notify("Wanted level locked on %d", g_lockedWanted);
        })
        .link("Heat", heatM, "The police search after a chase (the red stars under the minimap) and what they know about you: "
              "clear it, or switch the clothing, appearance and vehicle icons off.")
        .val(heat::levelText);
    // ---- Heat page: the police records in memory (heat.cpp, 0.11.0, from Gamen0ut's #62) ----
    ui::get(heatM)
        .info("Heat Level", "The red stars in the police records Kerosene found: \"-\" before the first heat option is used, "
              "or when there's no heat; \"...\" while it looks for them.", heat::levelText)
        .action("Clear Heat", "Ends the police search that follows a chase (the red stars under the minimap) at once: the game "
                "says \"Heat cleared\". The first time takes a few seconds: Kerosene looks for the police records in memory.",
                [] { heat::clearHeat(); })
        .action("Clear Identification", "Makes the police forget what they know about you: the clothing, appearance and "
                "vehicle icons go while the search goes on (the three switches below go off). The weapon icon isn't stored: "
                "it shows while you hold a weapon in the area.", [] { heat::clearIdentification(); })
        .toggle("Clothing Icon", heat::outfitIcon(), "Off: the police forget your shirt and trousers, and the clothing icon goes. "
                "On: they're given back. For this heat only: a new heat starts with every icon on.", [] { heat::iconsChanged(); })
        .toggle("Appearance Icon", heat::faceIcon(), "Off: the police forget your hair, face, hat and glasses, and the appearance "
                "icon goes. On: they're given back. For this heat only.", [] { heat::iconsChanged(); })
        .toggle("Vehicle Icon", heat::carIcon(), "Off: the police forget the vehicle they saw you in, and the vehicle icon goes. "
                "On: it's given back. For this heat only.", [] { heat::iconsChanged(); });
    ui::get(cashM)
        .info("Cash", "The cash of the character you control, as the game's inventory reports it, refreshed twice a second ($0 when "
              "the wallet is empty, no wallet for an NPC without one of its own). Add Cash and Set Cash below change it.", cashText).exp()
        .list("Cash Amount", &g_cashIdx, cashLabels(), "The amount Add Cash adds, or Set Cash sets your wallet to. GTA VI caps pocket cash at $20,000 per character: above that, shops reject your purchases.").exp();
    {
        std::string why;
        const bool ok = wallet::supported(&why);
        const char* tail = "The Cash row above shows the new amount at once, but the game's own cash display only catches up after your next "
                           "purchase or when you open a shop. The wallet holds at most $20,000 (the game's own limit; shops take cash for purchases up to $1,000 "
                           "and charge bigger ones to your BuckMe account). Works through the game's inventory code on game build 1.0.2.1 only.";
        const bool pays = ok && wallet::creditSupported();
        ui::get(cashM)
            .action("Add Cash", !ok ? util::fmt("Not available: %s.", i18n::tr(why).c_str())
                                    : pays ? i18n::tr("Pays the Cash Amount to the character you control, the way the game pays you: it works from $0, "
                                                      "and for an NPC or model you play as that has a wallet of its own.") + " " + i18n::tr(tail)
                                           : i18n::tr("Adds the Cash Amount to your wallet (it needs at least $1 in it first).") + " " + i18n::tr(tail),
                    [] { addCash(); });
        if (ok) ui::get(cashM).exp(); else ui::get(cashM).na();
        ui::get(cashM)
            .action("Set Cash", ok ? i18n::tr("Sets your story character's wallet to exactly the Cash Amount. An empty wallet ($0) has no cash item "
                                              "to set: use Add Cash first.") + " " + i18n::tr(tail) : util::fmt("Not available: %s.", i18n::tr(why).c_str()), [] { cashChange(true); });
        if (ok) ui::get(cashM).exp(); else ui::get(cashM).na();
        ui::get(cashM).toggle("Lock Cash", &g_lockCash, "Keeps your story character's wallet at what it holds now: "
                              "money you spend comes back and money you pick up goes away, within a couple of "
                              "seconds. It waits while you play as someone else; Add Cash and Set Cash change the "
                              "amount it keeps. The game's own display catches up after a purchase.", [] {
            if (!g_lockCash) return;
            g_lockedCash = walletNow();
            if (g_lockedCash < 1) { g_lockCash = false; return util::notify("Cash can't be locked now (it can't be read, or it's empty: Add Cash first)"); }
            util::notify("Cash locked on %s", money(g_lockedCash).c_str());
        });
        if (ok) ui::get(cashM).exp(); else ui::get(cashM).na();
        const char* buckTail = "Your bank balance is BuckMe plus any savings account; Add raises BuckMe. The row above shows the new balance at once; the "
                               "game's bank screens catch up when you open them. At most $999,999,999. Works through the game's inventory code on game build 1.0.2.1 only.";
        ui::get(cashM)
            .info("BuckMe", "Your bank balance as the game counts it (BuckMe plus any savings account), refreshed once a second. n/a while it can't be read.", buckText).exp()
            .list("BuckMe Amount", &g_buckIdx, buckLabels(), "The amount Add BuckMe adds to your BuckMe balance.").exp()
            .action("Add BuckMe", ok ? i18n::tr("Adds the BuckMe Amount to your BuckMe balance.") + " " + i18n::tr(buckTail) : util::fmt("Not available: %s.", i18n::tr(why).c_str()), [] { buckChange(false); });
        if (ok) ui::get(cashM).exp(); else ui::get(cashM).na();
        ui::get(cashM).toggle("Lock BuckMe", &g_lockBuck, "Keeps your BuckMe balance from going down: what you spend from it is put "
                              "back within a couple of seconds (money you earn stays). Add BuckMe raises the amount it keeps.", [] {
            if (!g_lockBuck) return;
            g_lockedBuck = buckNow();
            if (g_lockedBuck < 0) { g_lockBuck = false; return util::notify("BuckMe can't be locked now (it can't be read)"); }
            util::notify("BuckMe locked on %s", money(g_lockedBuck).c_str());
        });
        if (ok) ui::get(cashM).exp(); else ui::get(cashM).na();
        ui::get(cashM)
            .action("Set BuckMe", "Not available yet: setting the BuckMe balance doesn't work reliably, so it's switched off. Use Add BuckMe.", [] {})
            .na();
    }
    return id;
}

void tick(double now) {
    Ped p = game::me();
    if (!p.valid()) return;
    wantedLockTick(p, now);
    moneyLockTick(now);
    S.runSpeed = std::max(1.0f, std::min(5.0f, S.runSpeed));
    const float dt = g_lastTick > 0 ? float(now - g_lastTick) : 0.f;
    g_lastTick = now;
    if (std::fabs(S.runSpeed - 1.f) > 0.001f) runBoost(p, S.runSpeed, dt);
    S.jumpHeight = std::max(2.0f, std::min(50.0f, S.jumpHeight));
    if (S.superJump) superJump(p, S.jumpHeight, dt);
    else if (g_jump.active) jumpEnd();
    if (S.neverWanted) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
    }
    if (S.noRagdoll) {
        if (p != g_heldPed) {  // switched character or became another ped: the one left behind can fall again
            if (g_heldPed.valid() && game::exists(g_heldPed)) letGo(g_heldPed);
            g_heldPed = p;
            resetFallTrack();
        }
        holdUp(p);  // every frame: see holdUp
        recoverStuckFall(p, now);
    }
    if (S.regen) regenTick(p, now);
    vestTick(p, now);
    if (S.focus && now >= g_nextFocus) {  // a quarter second: Focus drains while you aim, a capped charge keeps it topped up
        g_nextFocus = now + 0.25;
        if (focusOn(p)) PLAYER::VI_CHARGE_SPECIAL_ABILITY(p, kFocusSlot, kFocusCharge, TRUE, FALSE);
    }
    if (now < g_nextSlow) return;
    g_nextSlow = now + 0.5;
    if (S.god) { ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE); }
    if (S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, FALSE);
    if (S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
    if (S.policeIgnore) PLAYER::SET_POLICE_IGNORE_PLAYER(p, TRUE);
    if (S.everyoneIgnore) PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, TRUE);
    if (S.neverWanted) PLAYER::SET_MAX_WANTED_LEVEL(0);
    if (S.stamina) PED::_RESTORE_PED_STAMINA(p, 100.f);
}

}  // namespace player
