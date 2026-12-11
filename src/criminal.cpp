// Kerosene - Criminal Profile (0.10.1): Jason's and Lucia's criminal profile, from Professional to Irredeemable, with a lock.
//
// GTA VI rates how each character commits crimes (the pause menu and the check-in screen show it). Internally it's the
// "temperament": a score per character, keyed by joaat("jason") / joaat("lucia"), from -100 to +10, whose band gives the
// profile, and a separate condition. Two pull requests found it, and this page is both:
//   lixiangwuxian, #35 (research/temperament): the score and its bands, read and set through the game's own natives, at
//     once (the pause menu followed immediately):
//       0xDBC5FD94E329B1B7 (character) -> float score       0x4FA3A918D3A62600 (character, float score)
//       0x6FD083FFCF8D1155 (character) -> profile: 7 Professional (score > -11), 5 Hardened (> -41), 4 Violent (> -71),
//                                         2 Psycho (the rest)
//   Gamen0ut, #55 (research/criminal): Irredeemable is the condition, not a score: 0x8E7E5529D775CC9F (character) reads it,
//     0xB99BA0E3611EFFBB (character, condition) sets it; 3 is Irredeemable, shown over the profile, and 0 takes it away
//     (checked in game: the check-in icon followed both ways, and a save / reload kept it). Lock, checked in game too:
//     during a rampage the game moved a locked Professional, and it was put back.
// #55 moved the profile a step at a time through the game's crime-event native; the score setter (#35) does it at once,
// so that's what's used. The scores picked for each profile are oakboat/gta6master's (MIT): 0, -26, -56, -85.
// UI fiber (criminal::tick from the main loop, menu callbacks).
#include "kerosene.h"

#include <cmath>

namespace criminal {
namespace {
constexpr uint64_t kGetScore = 0xDBC5FD94E329B1B7ull;
constexpr uint64_t kSetScore = 0x4FA3A918D3A62600ull;
constexpr uint64_t kGetProfile = 0x6FD083FFCF8D1155ull;
constexpr uint64_t kGetCondition = 0x8E7E5529D775CC9Full;
constexpr uint64_t kSetCondition = 0xB99BA0E3611EFFBBull;

constexpr uint32_t kKey[2] = {0x257E5BACu, 0x2FE5AF54u};  // joaat("jason"), joaat("lucia")
const char* const kWho[2] = {"Jason", "Lucia"};
// The menu's order, best first; Irredeemable (last) is the condition, not a score.
const char* const kNames[5] = {"Professional", "Hardened", "Violent", "Psycho", "Irredeemable"};
constexpr float kScoreOf[4] = {0.f, -26.f, -56.f, -85.f};
constexpr int kProfileValue[4] = {7, 5, 4, 2};
constexpr int kIrredeemable = 4;          // its place in kNames
constexpr int kIrredeemableCondition = 3;
constexpr float kMinScore = -100.f, kMaxScore = 10.f;
constexpr double kLockEvery = 1.0;

struct Character {
    int pick = 0;          // the Profile list's position (Enter applies it)
    float score = 0;       // the Score row
    bool lock = false;
    float lockScore = 0;   // what Lock keeps
    int lockCondition = 0;
};
Character g[2];
double g_nextLock = 0;

float clampScore(float v) { return v < kMinScore ? kMinScore : v > kMaxScore ? kMaxScore : v; }
float score(int who) { return vh::invoke<float>(kGetScore, kKey[who]); }
int condition(int who) { return vh::invoke<int>(kGetCondition, kKey[who]); }
void setScore(int who, float v) { vh::invoke<void>(kSetScore, kKey[who], clampScore(v)); }
void setCondition(int who, int c) { vh::invoke<void>(kSetCondition, kKey[who], c); }
std::string nameOf(int index) { return i18n::tr(kNames[index]); }
std::string whoName(int who) { return i18n::tr(kWho[who]); }  // shown: translated (Jason -> 杰森); the log keeps English

// The profile as the menu lists it (0-4): from the game's own profile, else from the score's band.
int pickOf(int who) {
    if (condition(who) == kIrredeemableCondition) return kIrredeemable;
    const int v = vh::invoke<int>(kGetProfile, kKey[who]);
    for (int i = 0; i < 4; ++i)
        if (kProfileValue[i] == v) return i;
    const float s = score(who);
    return s > -11.f ? 0 : s > -41.f ? 1 : s > -71.f ? 2 : 3;
}

// Lock keeps what the character has now (after a change from here, that change).
void relock(int who) {
    if (!g[who].lock) return;
    g[who].lockScore = score(who);
    g[who].lockCondition = condition(who);
}

void applyProfile(int who, int index) {
    if (!supported()) return util::notify("Criminal Profile needs natives this game build doesn't have");
    if (index == kIrredeemable) {
        setCondition(who, kIrredeemableCondition);
    } else {
        if (condition(who) != 0) setCondition(who, 0);  // Irredeemable (or a cracked Psycho) first goes
        setScore(who, kScoreOf[index]);
    }
    relock(who);
    const int now = pickOf(who);
    g[who].score = score(who);
    util::log("criminal: %s -> %s: reads %s, score %.1f, condition %d", kWho[who], kNames[index], kNames[now], g[who].score, condition(who));
    if (now == index) util::notify("%s is now %s", whoName(who).c_str(), nameOf(index).c_str());
    else util::notify("%s's profile didn't change (the game reports %s)", whoName(who).c_str(), nameOf(now).c_str());
}

void applyScore(int who) {
    if (!supported()) return;
    if (condition(who) == kIrredeemableCondition) setCondition(who, 0);  // a score is a profile: Irredeemable goes
    setScore(who, g[who].score);
    relock(who);
    g[who].pick = pickOf(who);
}

std::string nowText(int who) {
    static double next[2] = {0, 0};
    static std::string text[2];
    const double t = util::now();
    if (t < next[who]) return text[who];
    next[who] = t + 0.5;
    if (!supported()) return text[who] = "";
    const float s = score(who);
    if (!std::isfinite(s)) return text[who] = "?";
    return text[who] = util::fmt("%s (%.0f)", nameOf(pickOf(who)).c_str(), s);
}
}  // namespace

bool supported() {
    static const bool ok = game::nativeOk(kGetScore) && game::nativeOk(kSetScore) && game::nativeOk(kGetProfile) &&
                           game::nativeOk(kGetCondition) && game::nativeOk(kSetCondition);
    return ok;
}

std::string current(int who) { return who == 0 || who == 1 ? nowText(who) : std::string(); }

void tick(double now) {
    if (now < g_nextLock || (!g[0].lock && !g[1].lock)) return;
    g_nextLock = now + kLockEvery;
    if (!supported()) return;
    // Lock: the game moves the score as you play (violence toward Psycho, clean jobs toward Professional), and its own
    // scripts can set the condition; a locked character is put back within a second when either moves.
    for (int who = 0; who < 2; ++who) {
        if (!g[who].lock) continue;
        const int c = condition(who);
        if (c != g[who].lockCondition) {
            util::log("criminal: %s's condition went %d while locked: back to %d", kWho[who], c, g[who].lockCondition);
            setCondition(who, g[who].lockCondition);
        }
        const float s = score(who);
        if (std::isfinite(s) && std::fabs(s - g[who].lockScore) >= 0.5f) {
            util::log("criminal: %s's score went %.1f while locked: back to %.1f", kWho[who], s, g[who].lockScore);
            setScore(who, g[who].lockScore);
        }
    }
}

int buildMenu() {
    const int id = ui::create("Criminal Profile", "criminal_profile");
    ui::get(id).rebuild = [](ui::Menu& m) {
        const bool ok = supported();
        const std::vector<std::string> names(std::begin(kNames), std::end(kNames));
        for (int who = 0; who < 2; ++who) {
            if (ok) {  // the rows start on what the game has now
                g[who].pick = pickOf(who);
                const float s = score(who);
                if (std::isfinite(s)) g[who].score = clampScore(std::round(s));
            }
            const std::string wn = whoName(who);
            const char* w = wn.c_str();
            m.info(util::fmt(i18n::tr("%s Now").c_str(), w), i18n::tr("The profile the game has for this character right now, and its "
                   "score (from -100, Psycho, to +10, Professional)."), [who] { return nowText(who); });
            if (!ok) m.na();
            m.list(util::fmt(i18n::tr("%s's Profile").c_str(), w), &g[who].pick, names,
                   util::fmt(i18n::tr("Pick a profile and press Enter (A): %s has it at once, in the pause menu and the check-in "
                             "screen too. Irredeemable, the profile the game never takes back, is set the same way, and picking "
                             "another profile takes it away again.").c_str(), w))
                .noWrap()
                .onEnter([who] { applyProfile(who, g[who].pick); })
                .noSave();  // the game's own progress: never set back at a start (Remember Options)
            if (!ok) m.na();
            m.real(util::fmt(i18n::tr("%s's Score").c_str(), w), &g[who].score, kMinScore, kMaxScore, 1.f, "%.0f",
                   i18n::tr("The exact score behind the profile, set as you change it: above -11 Professional, -41 to -11 Hardened, "
                            "-71 to -41 Violent, -100 to -71 Psycho."), [who] { applyScore(who); })
                .noSave();
            if (!ok) m.na();
            m.toggle(util::fmt(i18n::tr("Lock %s's Profile").c_str(), w), &g[who].lock,
                     util::fmt(i18n::tr("Keeps %s's profile and score where they are now (or where you set them here) whatever you "
                               "do in game: the game's changes are undone within a second. Off: the game moves it again as you play.").c_str(), w),
                     [who] {
                         if (!g[who].lock) return;
                         if (!supported()) { g[who].lock = false; return; }
                         g[who].lockScore = score(who);
                         g[who].lockCondition = condition(who);
                         util::notify("%s's profile locked on %s", whoName(who).c_str(), nameOf(pickOf(who)).c_str());
                     })
                .saveAs(std::string("Lock ") + kWho[who] + "'s Profile");  // English, whatever the menu's language
            if (!ok) m.na();
        }
    };
    return id;
}

}  // namespace criminal
