// Kerosene - Relationship (0.10.1, Gamen0ut, pull request #57): Jason and Lucia's relationship, set from the menu
// (0 to 100), with a Lock.
//
// The game keeps the relationship as a value from 0 to 100 (read with 0x90E741FD01D39097) and sets it with
// 0xE511D254B392363D (points, 0), but only inside the range the story allows at that moment: the relationship object
// keeps a high bound (+0x188), a low bound (+0x18C) and a "blocked" byte (+0x191), and a value outside them is ignored
// (in game, 2026-12-09: value 69, range 22..69, so 70 was refused). Method from oakboat/gta6master (MIT,
// src/player_progress.cpp): widen the range to take the new value and clear the byte, set it, put the range and the byte
// back at once (the value stays), then set the matching grade with 0x3F29BC097139E9E0 (0 under 21, 1 under 61, 2 under 86,
// else 3) the same way. The object is a pointer at image + 0x0A94B7A8 on game build 1.0.2.1 only; nothing is written
// unless the fields read sane (0 <= low <= high <= 100, the byte 0 or 1). Checked in game (Gamen0ut, larp): with the story
// allowing 22..69, 70, 24, 0 and 100 each read back exactly, with grades 2, 1, 0, 3. research/relationship/NOTES.md.
// The memory writes need the MSVC build (SEH); elsewhere (the simulator) the page shows the value and changes nothing.
// UI fiber (relation::tick from the main loop, menu callbacks).
#include "kerosene.h"

#include <cmath>
#include <cstring>

namespace relation {
namespace {
constexpr uint64_t kSet = 0xE511D254B392363Dull;
constexpr uint64_t kGrade = 0x3F29BC097139E9E0ull;
constexpr uint64_t kGet = 0x90E741FD01D39097ull;
constexpr uintptr_t kObjectPtr = 0x0A94B7A8;   // image + this: the relationship object (game build 1.0.2.1)
constexpr uintptr_t kHigh = 0x188, kLow = 0x18C, kBlocked = 0x191;
constexpr double kGradeAfter = 0.25, kLockEvery = 2.0;

int g_target = 50;          // the menu's value
bool g_lock = false;
int g_locked = -1;          // the value Lock keeps, -1 none yet
struct Pending { bool on = false; int points = 0; uintptr_t object = 0; double due = 0; bool quiet = false; } g_pending;
double g_nextLock = 0;

struct Fields { int high = 0, low = 0; uint8_t blocked = 0; };
int gradeOf(int points) { return points < 21 ? 0 : points < 61 ? 1 : points < 86 ? 2 : 3; }

#if defined(_WIN32) && defined(_MSC_VER)
bool peek(uintptr_t a, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The relationship object, or 0 when this isn't the known build or its fields don't look like the relationship's.
uintptr_t object(Fields* f = nullptr) {
    if (getGameVersion() != KEROSENE_GAME_BUILD || !getGameBase()) return 0;
    uintptr_t obj = 0;
    if (!peek(reinterpret_cast<uintptr_t>(getGameBase()) + kObjectPtr, &obj, sizeof obj) || obj < 0x10000) return 0;
    Fields v;
    if (!peek(obj + kHigh, &v.high, 4) || !peek(obj + kLow, &v.low, 4) || !peek(obj + kBlocked, &v.blocked, 1)) return 0;
    if (v.low < 0 || v.high > 100 || v.low > v.high || v.blocked > 1) return 0;
    if (f) *f = v;
    return obj;
}

// The native calls live outside the __try functions (those can't hold objects that need unwinding).
__declspec(noinline) void callSet(int points) { vh::invoke<void>(kSet, points, 0); }
__declspec(noinline) void callGrade(int grade) { vh::invoke<void>(kGrade, grade); }

bool submitPoints(uintptr_t obj, int points) {
    int* high = reinterpret_cast<int*>(obj + kHigh);
    int* low = reinterpret_cast<int*>(obj + kLow);
    uint8_t* blocked = reinterpret_cast<uint8_t*>(obj + kBlocked);
    int h = 0, l = 0;
    uint8_t b = 0;
    bool ok = false;
    __try {
        h = *high; l = *low; b = *blocked;
        __try {
            *high = points > h ? points : h;
            *low = points < l ? points : l;
            *blocked = 0;
            callSet(points);
            ok = true;
        } __finally {
            *high = h; *low = l; *blocked = b;  // the range goes back at once: the new value stays
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}

bool submitGrade(uintptr_t obj, int grade) {
    uint8_t* blocked = reinterpret_cast<uint8_t*>(obj + kBlocked);
    uint8_t b = 0;
    bool ok = false;
    __try {
        b = *blocked;
        __try {
            *blocked = 0;
            callGrade(grade);
            ok = true;
        } __finally {
            *blocked = b;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}
constexpr bool kCanWrite = true;
#else  // the simulator, and builds that aren't MSVC: no guarded writes, so nothing is changed
uintptr_t object(Fields* = nullptr) { return 0; }
bool submitPoints(uintptr_t, int) { return false; }
bool submitGrade(uintptr_t, int) { return false; }
constexpr bool kCanWrite = false;
#endif

bool readable() { return game::nativeOk(kGet); }
float value() { return readable() ? vh::invoke<float>(kGet) : -1.f; }

bool apply(int points, bool quiet) {
    points = std::max(0, std::min(100, points));
    if (!supported()) {
        if (!quiet) util::notify("Relationship can't be changed on this game build");
        return false;
    }
    const uintptr_t obj = object();
    if (!obj || !submitPoints(obj, points)) {
        if (!quiet) util::notify("Couldn't change the relationship right now");
        return false;
    }
    g_pending = {true, points, obj, util::now() + kGradeAfter, quiet};
    util::log("relationship: set %d", points);
    return true;
}
}  // namespace

bool supported() {
    static const bool ok = kCanWrite && getGameVersion() == KEROSENE_GAME_BUILD && game::nativeOk(kSet) &&
                           game::nativeOk(kGrade) && game::nativeOk(kGet);
    return ok;
}

float current() { return value(); }

std::string status() {
    static double next = 0;
    static std::string text;
    const double t = util::now();
    if (t < next) return text;
    next = t + 0.5;
    if (!readable()) return text = "";
    const float v = value();
    if (!std::isfinite(v)) return text = "?";
    Fields f;
    if (!object(&f)) return text = util::fmt("%.0f", v);
    return text = util::fmt(i18n::tr("%.0f (the story allows %d to %d)").c_str(), v, f.low, f.high);
}

void tick(double now) {
    if (g_pending.on && now >= g_pending.due) {
        g_pending.on = false;
        const int p = g_pending.points;
        const bool sameObject = object() == g_pending.object;
        const bool graded = sameObject && submitGrade(g_pending.object, gradeOf(p));
        const float actual = value();
        const bool ok = graded && std::isfinite(actual) && std::fabs(actual - p) < 0.5f;
        util::log("relationship: %d -> reads %.1f, grade %d%s", p, actual, gradeOf(p), ok ? "" : " (didn't take)");
        if (!g_pending.quiet) {
            if (ok) util::notify("Relationship set to %d", p);
            else util::notify("The relationship didn't change (it reads %.0f)", actual);
        }
    }
    if (g_lock && g_locked >= 0 && !g_pending.on && now >= g_nextLock) {
        g_nextLock = now + kLockEvery;
        const float v = value();
        if (std::isfinite(v) && std::fabs(v - g_locked) >= 0.5f) {
            util::log("relationship: moved to %.1f while locked: back to %d", v, g_locked);
            apply(g_locked, true);
        }
    }
}

int buildMenu() {
    const int id = ui::create("Relationship", "relationship");
    ui::get(id).rebuild = [](ui::Menu& m) {
        const bool ok = supported();
        if (!g_lock && readable()) {  // the number starts on the value the game has now
            const float v = value();
            if (std::isfinite(v)) g_target = int(std::lround(v));
        }
        m.info("Now", "Jason and Lucia's relationship as the game has it, from 0 to 100, and the range the story allows "
                      "at this point (the game's own changes stay inside it; Set Relationship can go past it).",
               [] { return status(); });
        m.integer("Relationship", &g_target, 0, 100, 1, "%d",
                  "The value to set, from 0 to 100: higher is closer. Pick it, then Set Relationship.")
            .noSave();  // read from the game each time the page opens (Remember Options)
        if (!ok) m.na();
        m.action("Set Relationship", "Sets Jason and Lucia's relationship to the value above, even outside the range "
                 "the story allows right now, with the matching grade. The game moves it again as you play (Lock: it "
                 "doesn't). Game build 1.0.2.1 only.", [] {
            if (apply(g_target, false) && g_lock) g_locked = g_target;
        });
        if (ok) m.exp(); else m.na();
        m.toggle("Lock Relationship", &g_lock, "Keeps the relationship on the value last set (or the one it has now) "
                 "whatever happens in the story: when the game changes it, it's set back within a couple of seconds.", [] {
            if (!g_lock) return;
            if (!supported()) { g_lock = false; return util::notify("Relationship can't be changed on this game build"); }
            const float v = value();
            g_locked = g_pending.on ? g_pending.points : std::isfinite(v) ? int(std::lround(v)) : g_target;
            util::notify("Relationship locked on %d", g_locked);
        });
        if (ok) m.exp(); else m.na();
    };
    return id;
}

}  // namespace relation
