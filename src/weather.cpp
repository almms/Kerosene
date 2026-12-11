// Kerosene - Weather (0.9.2 rewrite): every weather type of the game, set at once and kept; rain, wind, snow (EXP),
// lightning.
//
// How the game takes SET_WEATHER_TYPE (0x01F6A4A5A6E8B0E5, 7 cells), read from its handler in 1.0.2.1
// (research/weather/NOTES.md):
//   (hash, now, persist, overTime, seconds, flags, p6)
//   - the hash goes through the remap table (OVERCAST -> CLOUDS, HAIL -> AM_HAIL, which doesn't exist...), then the
//     list of weather types; a name that isn't a weather type does nothing at all;
//   - overTime && seconds > 0: an override transition to it over that time;
//   - now && persist: forced now and persistent: the previous and next weather are both set to it and the weather
//     cycle stops while it's persistent; flags bit 1 also switches the clouds over at once;
//   - now && !persist: a jump to where that weather sits in the current weather cycle, which then carries on. A
//     weather that isn't in the cycle (every AM_ weather of the main list) is ignored. This is what Kerosene passed
//     up to 0.9.1 (TRUE, FALSE, TRUE, 0): why the weather "didn't apply", or changed back soon after;
//   - !now && persist: kept for the next change only.
// CLEAR_WEATHER_TYPE_PERSIST hands it back to the cycle. _SET_WEATHER_TYPE_FROZEN(TRUE) makes the game skip its
// weather update: no cycle and no script transitions. SET_WIND_SPEED stores an override (negative: the weather's).
//
// Falling rain in this game comes only from the timecycle: each weather's precipitation module (W_MOD_precip_*) sets
// the rain probability and the GPU drops. SET_RAIN stores a value nothing visible reads (tested: rain 1.0 drew no rain),
// so Rain applies those modules as the script timecycle modifier (SET_TRANSITION_TIMECYCLE_MODIFIER(hash, seconds)).
// The same GPU drops can be hail (W_MOD_misc_Hail), white pellets: Snow is that on a precipitating weather, plus the
// game's snow level (below). One script modifier at a time, so Rain and Snow take turns.
//
// Translations (0.10.0): weather names in the selected language, by xuanwoa (github.com/xuanwoa, pull request #15).
#include "kerosene.h"
#include "version.h"

namespace weather {
namespace {

struct Type { const char* id; const char* label; int group; };
#include "weather_types.inc"   // kTypes: every weather type of the game

const int kTypeCount = int(sizeof(kTypes) / sizeof(kTypes[0]));
const char* const kGroupNames[] = {"", "Classic", "Winter", "Spring", "Summer", "Autumn", "Mission Weather"};
const char* const kGroupDesc[] = {
    "",
    "The older weather types the game still has (GTA V style), Sandstorm among them.",
    "The winter versions of the weathers, as the game uses them in winter.",
    "The spring versions of the weathers.",
    "The summer versions of the weathers.",
    "The autumn versions of the weathers.",
    "Weathers made for single story missions.",
};

const char* const kRainNames[] = {"Weather Decides", "None", "Drizzle", "Light Rain", "Rain", "Heavy Rain"};
const char* const kRainMods[] = {nullptr, "w_mod_precip_0", "w_mod_precip_100_drizzle", "w_mod_precip_40_rain",
                                 "w_mod_precip_100_rain", "w_mod_precip_100_heavyrain"};
const char* const kWindNames[] = {"Weather Decides", "Calm", "Breeze", "Windy", "Strong", "Gale"};
const float kWind[] = {-1.0f, 0.0f, 3.0f, 6.0f, 9.0f, 12.0f};

// Snow: the weather it sits on (it needs one that precipitates), the hail module's strength, the snow level.
struct SnowLevel { const char* name; const char* weather; float hail; float level; float wind; };
const SnowLevel kSnowLevels[] = {
    {"Off", nullptr, 0.f, -0.01f, -1.f},
    {"Flurries", "am_drizzle", 0.6f, 0.4f, -1.f},
    {"Light", "am_drizzle", 1.0f, 0.6f, -1.f},
    {"Medium", "am_rain", 1.0f, 0.8f, -1.f},
    {"Heavy", "am_heavyrain", 1.0f, 1.0f, -1.f},
    {"Blizzard", "am_heavyrain", 1.0f, 1.0f, 12.f},
};
const int kSnowCount = int(sizeof kSnowLevels / sizeof kSnowLevels[0]);

std::vector<int> g_main;  // kTypes index of each row of the Weather list
int g_sel = 0;            // the Weather list's position
int g_cur = -1;           // kTypes index in force (any group), -1: the game's own
int g_rain = 0, g_wind = 0, g_snow = 0;  // g_snow: the snow level in force (0 off)
int g_snowSel = 0;        // the Snow list's position
int g_beforeSnow = -1;    // the weather before Snow took over
bool g_keep = false;      // Keep This Weather
uint32_t g_hash = 0;      // what we asked for
uint32_t g_seen = 0;      // the type the game reports for it
uint32_t g_gameHash = 0;  // the game's own weather when Kerosene first took over (it's in the cycle)
double g_check = 0;
int g_reapplied = 0;

// Our script timecycle modifier: its hash, strength and the index the game gave it.
uint32_t g_tcHash = 0;
float g_tcStrength = 1.f;
int g_tcIndex = -1;
double g_tcCheck = 0;
int g_tcReapplied = 0;

constexpr uint64_t kSetWeather = 0x01F6A4A5A6E8B0E5ull;
constexpr uint64_t kFrozen = 0x247EEB5028B53208ull;
constexpr uint64_t kForced = 0x0A2C87B322A9F541ull;
constexpr uint64_t kTcTransition = 0x0B7E27F3006D85F6ull;  // SET_TRANSITION_TIMECYCLE_MODIFIER(hash, seconds)

uint32_t forcedPersist() {
    if (!game::nativeOk(kForced)) return 0;
    uint32_t persist = 0, other = 0;
    vh::invoke<void>(kForced, &persist, &other);
    return persist;
}

void force(bool clouds) {
    if (!game::nativeOk(kSetWeather)) return;
    vh::invoke<void>(kSetWeather, g_hash, 1, 1, 0, 0.0f, clouds ? 2 : 0, 0);  // now, persistent; 2: clouds too
}

void setFrozen(bool on) {
    if (game::nativeOk(kFrozen)) vh::invoke<void>(kFrozen, on ? 1 : 0);
}

// ---- the script timecycle modifier (Rain, Snow) ----
void tcApply(float seconds) {
    if (!g_tcHash || !game::nativeOk(kTcTransition)) return;
    vh::invoke<void>(kTcTransition, g_tcHash, seconds);
    GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH(g_tcStrength);
    g_tcIndex = GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX();
}

void tcSet(const char* name, float strength) {
    g_tcHash = util::joaat(name);
    g_tcStrength = strength;
    g_tcReapplied = 0;
    tcApply(1.0f);
    g_tcCheck = util::now() + 2.0;
    util::log("weather: timecycle module %s (0x%08X) at %.2f, index %d", name, g_tcHash, strength, g_tcIndex);
}

void tcClear() {
    if (!g_tcHash) return;
    // Only ours: another script's modifier (a mission's) is left alone.
    if (GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX() == g_tcIndex) GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
    g_tcHash = 0;
    g_tcIndex = -1;
}

// ---- the snow level ----
// Worked out every frame in 0x1F6D020 as `override >= 0 ? override : blend(prev.Snow, next.Snow)`, the override being
// a float at 0xAB46408 that the game starts at -0.01 and never changes, and no native sets. It puts snow on cars and
// specks on grass. Kerosene writes it only on 1.0.2.1, after checking the code that reads it.
constexpr uint32_t kSnowReaderRva = 0x01F6D020;   // sub rsp,28h; vmovss xmm0,[rip+08BD93DCh] (-> 0xAB46408)
constexpr uint32_t kSnowOverrideRva = 0x0AB46408;
const uint8_t kSnowReader[] = {0x48, 0x83, 0xEC, 0x28, 0xC5, 0xFA, 0x10, 0x05, 0xDC, 0x93, 0xBD, 0x08};
int g_snowState = 0;  // 0 unchecked, 1 ok, -1 not this build
float* g_snowLevel = nullptr;

// The game's weather type table (read by the hash lookup at 0x1CD5210), for the lab's `wdump`: count at 0xAB45E80,
// array at 0xAB45EB8, 0x38 bytes each: +0x00 name hash, +0x28 the type's data. Remap table: count 0xAB45ED4, pairs
// {from, to} at 0xAB45ED8.
constexpr uint32_t kTypeCountRva = 0x0AB45E80, kTypeArrayRva = 0x0AB45EB8;
constexpr uint32_t kRemapCountRva = 0x0AB45ED4, kRemapArrayRva = 0x0AB45ED8;

bool snowOk() {
    if (g_snowState) return g_snowState > 0;
    g_snowState = -1;
    const uint8_t* base = static_cast<const uint8_t*>(getGameBase());
    if (!base) return false;
    MEMORY_BASIC_INFORMATION mi;
    uint32_t pe = 0, stamp = 0;
    if (!VirtualQuery(base, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
    memcpy(&pe, base + 0x3C, 4);
    if (pe < 0x40 || pe > 0x1000) return false;
    memcpy(&stamp, base + pe + 8, 4);
    if (stamp != KEROSENE_GAME_BUILD) { util::log("weather: snow level off: game build %u isn't 1.0.2.1", stamp); return false; }
    if (!VirtualQuery(base + kSnowReaderRva, &mi, sizeof mi) || mi.State != MEM_COMMIT ||
        memcmp(base + kSnowReaderRva, kSnowReader, sizeof kSnowReader) != 0) {
        util::log("weather: snow level off: the snow code isn't where 1.0.2.1 has it");
        return false;
    }
    if (!VirtualQuery(base + kSnowOverrideRva, &mi, sizeof mi) || mi.State != MEM_COMMIT ||
        !(mi.Protect & 0xCC)) {  // PAGE_READWRITE, _WRITECOPY, _EXECUTE_READWRITE, _EXECUTE_WRITECOPY
        util::log("weather: snow level off: its value isn't writable (protect 0x%X)", unsigned(mi.Protect));
        return false;
    }
    g_snowLevel = reinterpret_cast<float*>(const_cast<uint8_t*>(base) + kSnowOverrideRva);
    g_snowState = 1;
    util::log("weather: snow level ready (override now %.2f)", *g_snowLevel);
    return true;
}

bool readMem(uint64_t p, void* out, size_t n) {
    if (p < 0x10000) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof mi) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    memcpy(out, reinterpret_cast<const void*>(p), n);
    return true;
}

bool setSnowLevel(float v) {
    if (!snowOk()) return false;
    *g_snowLevel = v;
    util::log("weather: snow level %.2f (game snow level %.2f)", v, MISC::GET_SNOW_LEVEL());
    return true;
}

std::string nameOf(uint32_t h) {
    if (!h) return "-";
    for (const Type& t : kTypes)
        if (util::joaat(t.id) == h) return t.group >= 2 ? std::string(t.label) + " (" + kGroupNames[t.group] + ")" : t.label;
    char buf[16];
    snprintf(buf, sizeof buf, "0x%08X", h);
    return buf;
}

std::string displayNameOf(uint32_t h) {
    if (!h) return "-";
    for (const Type& t : kTypes)
        if (util::joaat(t.id) == h) {
            std::string out = i18n::tr(t.label);
            if (t.group >= 2) out += " (" + i18n::tr(kGroupNames[t.group]) + ")";
            return out;
        }
    char buf[16];
    snprintf(buf, sizeof buf, "0x%08X", h);
    return buf;
}

int indexOf(const char* id) {
    for (int i = 0; i < kTypeCount; ++i)
        if (!strcmp(kTypes[i].id, id)) return i;
    return -1;
}
}  // namespace

void apply(int i) {
    if (i < 0 || i >= kTypeCount) return;
    const uint32_t before = MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME();
    if (g_cur < 0) g_gameHash = before;  // the game's own weather, to hand back to later
    g_cur = i;
    g_hash = util::joaat(kTypes[i].id);
    g_seen = 0;
    g_reapplied = 0;
    force(true);
    if (g_keep) setFrozen(true);
    const uint32_t prev = MISC::GET_PREV_WEATHER_TYPE_HASH_NAME(), next = MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME();
    if (prev == next && next) g_seen = next;
    const bool refused = next != g_hash && next == before && prev == before;
    util::log("weather: %s (%s 0x%08X): game now 0x%08X -> 0x%08X%s", kTypes[i].label, kTypes[i].id, g_hash, prev, next,
              next == g_hash ? "" : refused ? " (NOT TAKEN: not a loaded weather type)" : " (remapped)");
    if (refused) {
        const std::string msg = util::fmt(i18n::tr("%s isn't a weather this game has loaded").c_str(), displayNameOf(g_hash).c_str());
        util::notify("%s", msg.c_str());
    }
    for (size_t r = 0; r < g_main.size(); ++r)
        if (g_main[r] == i) g_sel = int(r);
    g_check = util::now() + 0.5;
    if (g_tcHash) tcApply(0.5f);  // a weather change can drop the script modifier
}

// The weather back to the game's (not rain, wind or snow).
void releaseWeather() {
    g_keep = false;
    g_cur = -1;
    setFrozen(false);
    MISC::CLEAR_OVERRIDE_WEATHER();
    MISC::CLEAR_WEATHER_TYPE_PERSIST();
    // A forced weather that isn't in the cycle stays persistent after the clear (the cycle stays stopped). Setting a
    // weather that is in the cycle the cycle's way (now, not persistent) ends it: the game's own weather from before
    // Kerosene took over, or else the one the clear moved to.
    for (uint32_t h : {g_gameHash, MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME()}) {
        if (!forcedPersist()) break;
        if (h && game::nativeOk(kSetWeather)) vh::invoke<void>(kSetWeather, h, 1, 0, 0, 0.0f, 0, 0);
    }
    if (forcedPersist()) {  // still: a random weather of the cycle, then that one the cycle's way
        MISC::SET_RANDOM_WEATHER_TYPE(FALSE, FALSE);
        const uint32_t h = MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME();
        if (h && game::nativeOk(kSetWeather)) vh::invoke<void>(kSetWeather, h, 1, 0, 0, 0.0f, 0, 0);
    }
    g_gameHash = 0;
}

void snowOff() {
    g_snowSel = 0;
    if (!g_snow) return;
    g_snow = 0;
    setSnowLevel(-0.01f);
    tcClear();
    if (g_wind) { g_wind = 0; MISC::SET_WIND_SPEED(-1.0f); }
    if (g_beforeSnow >= 0) apply(g_beforeSnow);
    else releaseWeather();
    g_beforeSnow = -1;
}

void snowOn(int level) {
    if (level <= 0 || level >= kSnowCount) return snowOff();
    const SnowLevel& s = kSnowLevels[level];
    if (!g_snow) g_beforeSnow = g_cur;
    if (g_rain) g_rain = 0;  // one script modifier: the snow's
    g_snow = g_snowSel = level;
    const int w = indexOf(s.weather);
    if (w >= 0 && g_cur != w) apply(w);
    tcSet("w_mod_misc_hail", s.hail);
    if (!setSnowLevel(s.level)) util::log("weather: snow without the snow level (not 1.0.2.1)");
    if (s.wind >= 0.f) { g_wind = 5; MISC::SET_WIND_SPEED(s.wind); }
    else if (g_wind == 5) { g_wind = 0; MISC::SET_WIND_SPEED(-1.0f); }
}

void setRain(int i) {
    if (i < 0 || i >= int(sizeof kRainMods / sizeof kRainMods[0])) return;
    if (g_snow) snowOff();
    g_rain = i;
    if (kRainMods[i]) tcSet(kRainMods[i], 1.f);
    else tcClear();
}

void backToNormal() {
    if (g_snow) snowOff();
    tcClear();
    releaseWeather();
    g_rain = g_wind = 0;
    MISC::SET_RAIN(-1.0f);  // up to 0.9.1 the Rain list set this; hand it back too
    MISC::SET_WIND_SPEED(-1.0f);
    util::log("weather: back to the game's (persistent now 0x%08X, next 0x%08X)", forcedPersist(),
              MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME());
}

bool applyName(const std::string& name) {
    for (int i = 0; i < kTypeCount; ++i)
        if (util::lower(name) == kTypes[i].id || util::lower(name) == util::lower(kTypes[i].label)) { apply(i); return true; }
    util::log("weather: no weather type \"%s\"", name.c_str());
    return false;
}

void logState(const char* tag) {
    uint32_t persist = 0, other = 0;
    if (game::nativeOk(kForced)) vh::invoke<void>(kForced, &persist, &other);
    util::log("weather %s: 0x%08X -> 0x%08X (%s), persistent 0x%08X, other 0x%08X, wind %.1f, snow %.2f (override %.2f), "
              "timecycle modifier %d (ours %d)", tag,
              MISC::GET_PREV_WEATHER_TYPE_HASH_NAME(), MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME(),
              nameOf(MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME()).c_str(), persist, other, MISC::GET_WIND_SPEED(),
              MISC::GET_SNOW_LEVEL(), snowOk() ? *g_snowLevel : -99.f, GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX(), g_tcIndex);
}

void snowLevelLab(float v) { setSnowLevel(v); }

void snowLab(float v) {
    if (v < 0.f) return snowOff();
    int best = 1;
    for (int i = 1; i < kSnowCount; ++i)
        if (std::fabs(kSnowLevels[i].level - v) < std::fabs(kSnowLevels[best].level - v)) best = i;
    snowOn(best);
}

// Lab `wdump`: the weather types the running game has loaded, the remap table, and the data of the weather now
// shown as floats, to match against weather.xml's <WeatherTypeDatas>.
void dumpTypes() {
    if (!snowOk()) return util::log("weather dump: not on 1.0.2.1");
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    uint32_t count = 0, rcount = 0;
    uint64_t arr = 0, rarr = 0;
    if (!readMem(base + kTypeCountRva, &count, 4) || !readMem(base + kTypeArrayRva, &arr, 8) || count > 1000)
        return util::log("weather dump: type table unreadable (count %u)", count);
    readMem(base + kRemapCountRva, &rcount, 4);
    readMem(base + kRemapArrayRva, &rarr, 8);
    util::log("weather dump: %u types at 0x%llX, %u remaps", count, (unsigned long long)arr, rcount);
    for (uint32_t i = 0; i < rcount && i < 64; ++i) {
        uint32_t pair[2] = {};
        if (readMem(rarr + i * 8ull, pair, 8)) util::log("weather dump: remap %s -> %s", nameOf(pair[0]).c_str(), nameOf(pair[1]).c_str());
    }
    const uint32_t shown = MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME();
    std::string line;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t e[0x38] = {};
        if (!readMem(arr + i * 0x38ull, e, sizeof e)) break;
        uint32_t h;
        uint64_t dat;
        memcpy(&h, e, 4);
        memcpy(&dat, e + 0x28, 8);
        line += util::fmt("%u:%s ", i, nameOf(h).c_str());
        if (line.size() > 400) { util::log("weather dump: types %s", line.c_str()); line.clear(); }
        if (h == shown) {
            float f[128] = {};
            if (!readMem(dat, f, sizeof f)) { util::log("weather dump: %s data unreadable", nameOf(h).c_str()); continue; }
            for (int k = 0; k < 128; k += 16) {
                std::string row;
                for (int j = k; j < k + 16; ++j) row += util::fmt(" %g", f[j]);
                util::log("weather dump: %s data +0x%03X:%s", nameOf(h).c_str(), k * 4, row.c_str());
            }
        }
    }
    if (!line.empty()) util::log("weather dump: types %s", line.c_str());
}

void reset() {
    if (g_cur >= 0 || g_keep || g_rain || g_wind || g_snow || g_tcHash) backToNormal();
}

void addItems(int menu) {
    // The other groups' submenus first (ui::create can move the menus).
    int sub[7] = {};
    for (int g = 1; g <= 6; ++g) {
        sub[g] = ui::create(kGroupNames[g]);
        for (int i = 0; i < kTypeCount; ++i) {
            if (kTypes[i].group != g) continue;
            const std::string desc = util::fmt(i18n::tr("%s weather (%s).").c_str(), i18n::tr(kGroupNames[g]).c_str(), kTypes[i].id);
            ui::get(sub[g]).action(kTypes[i].label, desc,
                                   [i] { apply(i); })
                .val([i] { return g_cur == i ? std::string("On") : std::string(); });
        }
    }
    const int more = ui::create("More Weather Types");
    for (int g = 1; g <= 6; ++g) ui::get(more).link(kGroupNames[g], sub[g], kGroupDesc[g]);

    std::vector<std::string> names, snowNames;
    g_main.clear();
    for (int i = 0; i < kTypeCount; ++i)
        if (kTypes[i].group == 0) { g_main.push_back(i); names.push_back(kTypes[i].label); }
    for (const SnowLevel& s : kSnowLevels) snowNames.push_back(s.name);
    ui::get(menu)
        .list("Weather", &g_sel, names, "Sets the weather at once, clouds and all, and it stays: the weather cycle waits.",
              [] { if (g_sel >= 0 && g_sel < int(g_main.size())) apply(g_main[size_t(g_sel)]); })
        .quietRestore()  // the pick comes back; Keep This Weather (if it was on) puts it on again (Remember Options)
        .link("More Weather Types", more, "Every other weather type of the game: classic, seasonal and mission weathers.")
        .toggle("Keep This Weather", &g_keep,
                "Also stops the game's weather updates, and puts the weather back at once if a mission or script "
                "changes it.",
                [] {
                    setFrozen(g_keep);
                    if (g_keep && g_cur < 0) apply(g_main.empty() ? 0 : g_main[size_t(g_sel)]);
                })
        .list("Rain", &g_rain, std::vector<std::string>(std::begin(kRainNames), std::end(kRainNames)),
              "Rain on top of any weather, through the game's own rain modules. Weather Decides hands it back. Rain "
              "and Snow take turns.",
              [] { setRain(g_rain); })
        .exp()
        .list("Wind", &g_wind, std::vector<std::string>(std::begin(kWindNames), std::end(kWindNames)),
              "Wind speed: trees, flags, waves. Weather Decides hands it back.",
              [] { MISC::SET_WIND_SPEED(kWind[g_wind]); })
        .list("Snow", &g_snowSel, snowNames,
              "GTA VI has no falling snow of its own: this is its hail effect (white flakes falling) on a rainy sky, "
              "with the game's snow level for snow on cars and specks on the grass. Off goes back to the weather before.",
              [] { if (g_snowSel) snowOn(g_snowSel); else snowOff(); })
        .exp()
        .action("Snow Day", "Heavy snow, straight away.", [] { snowOn(4); })
        .exp()
        .action("Lightning Strike", "A lightning flash and thunder, now.", [] { MISC::FORCE_LIGHTNING_FLASH(); })
        .action("Back to Normal Weather", "Hands the weather, rain, wind and snow back to the game.", [] { backToNormal(); })
        .info("Current Weather", "What the game shows now (previous -> next while it changes).", [] {
            const uint32_t prev = MISC::GET_PREV_WEATHER_TYPE_HASH_NAME(), next = MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME();
            return prev == next ? displayNameOf(next) : displayNameOf(prev) + " -> " + displayNameOf(next);
        });
}

// World tick, every frame. Twice a second while Keep This Weather is on (two native reads), and every 2 s while a
// Rain or Snow module is ours (one read): each puts back what the game or a script took away.
void tick(double now) {
    if (g_tcHash && now >= g_tcCheck) {
        g_tcCheck = now + 2.0;
        const int idx = GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX();
        if (idx != g_tcIndex) {
            tcApply(0.5f);
            if (++g_tcReapplied <= 10 || g_tcReapplied % 100 == 0)
                util::log("weather: timecycle module 0x%08X put back (was index %d, now %d)", g_tcHash, idx, g_tcIndex);
        }
    }
    if (g_cur < 0 || !g_keep || now < g_check) return;
    g_check = now + 0.5;
    const uint32_t prev = MISC::GET_PREV_WEATHER_TYPE_HASH_NAME(), next = MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME();
    if (!g_seen && prev == next && next) g_seen = next;
    const uint32_t want = g_seen ? g_seen : g_hash;
    if (prev == want && next == want) return;
    force(false);
    setFrozen(true);
    if (++g_reapplied <= 20 || g_reapplied % 100 == 0)
        util::log("weather: kept %s: the game had 0x%08X -> 0x%08X, put back (%d)", kTypes[g_cur].label, prev, next, g_reapplied);
}
}  // namespace weather
