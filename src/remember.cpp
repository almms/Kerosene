// Kerosene - Remember Options: the menu's switches, numbers and lists keep their values between game sessions.
//
// 0.11.0, from Gamen0ut's pull request #59, reworked. Settings > Remember Options (on by default). While it's on,
// every row whose value differs from its default is kept in settings.ini as remember.<page>.<row>=<value>; at the next
// start, once the player has been in control for 5 s, each one is set back and its own change code runs, as if the
// player had changed it in the menu: God Mode, Infinite Ammo, the ESP, a lock... come back on.
//
// What's saved: any page, today's and future ones, with no code of their own.
//   - Rows are found by polling once a second, not only through the menu's change hook, so a value changed any other
//     way (a hotkey, another feature, an addon's call) is saved too.
//   - A page is named by its title image id (unique, and not translated), or its English title when it has none; a
//     second page with the same name gets #2. A row is named by its English label (Menu::saveAs() where the label is
//     built or translated); a second row of the same name on the page gets #2.
//   - 0.11.0's reorganized menu moved rows onto new pages: a page split out of another keeps that page's name
//     (Menu::rememberAs), and a single row moved to another page keeps its old page's (Menu::rememberUnder()), so what
//     was saved before comes back in the new place.
//   - Lists keep the option's text beside its index, so an option list that grows or is reordered (scenarios.txt, the
//     weather types) still comes back on the same option.
//   - Only values that differ from the row's default are stored: an untouched row follows the defaults of future
//     versions. The default is the row's value when the menus are first built (static pages) or when its page is first
//     built (dynamic pages), after every module has loaded its own settings.
// What's not:
//   - Pages that save their own values (Settings, Addons, Body Shape) set Menu::remember = false.
//   - Rows that would be odd to wake up in, or that show the game's own state (a profile, a score, the clock) rather
//     than a choice of the player's, use Menu::noSave(): Noclip, Freecam, Ghost Observer, Freeze Player, the clock and
//     game speed, Freeze Traffic, Riot Mode, Keep Area Clear, Stay Undressed, Criminal Profile and Score, the
//     Relationship value.
//   - Menu::quietRestore(): the value comes back but its change code doesn't run (the Vehicle Mods colours, which
//     would otherwise repaint whatever you're sitting in; the Weather pick, which Keep This Weather puts on).
//   - An EXP row isn't restored while Experimental Options is off (its stored value is kept for when it's on again).
// UI fiber only (main loop, the menu's change hook).
#include "kerosene.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

namespace remember {
namespace {
constexpr const char* kPrefix = "remember.";
constexpr const char* kEnabledKey = "remember_options";
constexpr double kSettle = 5.0;   // seconds in control before restoring: many options need the player ped
constexpr double kPollEvery = 1.0;

bool g_enabled = true;  // on by default (0.11.0); remember_options=0 in settings.ini turns it off
bool g_loaded = false, g_restored = false, g_snapped = false, g_soon = false;
double g_inControlSince = -1, g_nextPoll = 0, g_lastFlush = -1e9;
std::map<std::string, std::string> g_values;    // key (without the prefix) -> value: what's remembered
std::map<std::string, std::string> g_written;   // what settings.ini holds now (a write only when it differs)
std::map<std::string, std::string> g_defaults;  // key -> the row's default
std::vector<std::string> g_pageKeys;            // per page id
int g_noted = 0;                                // pages whose static rows' defaults are recorded (ids below it)

std::wstring path() { return util::dataDir() + L"settings.ini"; }

std::string clean(std::string s) {
    for (char& c : s)
        if (c == '=' || c == '\n' || c == '\r' || c == '|') c = ' ';
    return util::trim(s);
}

// Page names, by id; pages only ever get added, so earlier names never change.
const std::string& pageKey(int id) {
    if (int(g_pageKeys.size()) != ui::menuCount()) {
        g_pageKeys.clear();
        std::map<std::string, int> seen;
        for (int i = 0; i < ui::menuCount(); ++i) {
            const ui::Menu& m = ui::get(i);
            const std::string base = clean(m.image.empty() ? m.title : m.image);
            const int n = ++seen[base];
            g_pageKeys.push_back(n == 1 ? base : base + "#" + std::to_string(n));
        }
    }
    return g_pageKeys[size_t(id)];
}

// The name a page's rows are kept under: its own, or the page it was split out of.
std::string pageName(int id) {
    const ui::Menu& m = ui::get(id);
    return m.rememberAs.empty() ? pageKey(id) : clean(m.rememberAs);
}

bool saveable(const ui::Menu& m, const ui::Item& it) {
    return m.remember && it.remember && it.adjustable() && it.badge != ui::Badge::NA && !it.key.empty() &&
           (it.type == ui::Type::Toggle ? it.b != nullptr : it.type == ui::Type::Float ? it.f != nullptr : it.i != nullptr);
}

// Every saveable row of a page with its key (a repeated name gets #2, #3...).
template <class F> void forRows(int id, F&& fn) {
    ui::Menu& m = ui::get(id);
    if (!m.remember) return;
    const std::string page = pageName(id) + ".";
    std::map<std::string, int> seen;
    for (size_t k = 0; k < m.items.size(); ++k) {
        ui::Item& it = m.items[k];
        if (!saveable(m, it)) continue;
        const std::string prefix = it.rememberAs ? clean(it.rememberAs) + "." : page;
        const std::string base = prefix + clean(it.key);
        const int n = ++seen[base];
        fn(it, n == 1 ? base : base + "#" + std::to_string(n));
    }
}

std::string valueOf(const ui::Item& it) {
    switch (it.type) {
    case ui::Type::Toggle: return *it.b ? "1" : "0";
    case ui::Type::Int: return std::to_string(*it.i);
    case ui::Type::Float: return util::fmt("%.4f", *it.f);
    case ui::Type::List: {
        const int n = *it.i;
        return n >= 0 && n < int(it.opts.size()) ? std::to_string(n) + "|" + clean(it.opts[size_t(n)]) : std::to_string(n);
    }
    default: return std::string();
    }
}

// The value to set: false when it can't be used (bad number, an option that's gone) or the row already has it.
bool parse(const ui::Item& it, const std::string& v, int* outI, float* outF, bool* outB) {
    switch (it.type) {
    case ui::Type::Toggle:
        if (v != "0" && v != "1") return false;
        *outB = v == "1";
        return *outB != *it.b;
    case ui::Type::Int: {
        char* end = nullptr;
        const long n = strtol(v.c_str(), &end, 10);
        if (end == v.c_str()) return false;
        *outI = int(std::max<long>(it.imin, std::min<long>(it.imax, n)));
        return *outI != *it.i;
    }
    case ui::Type::Float: {
        char* end = nullptr;
        const float f = strtof(v.c_str(), &end);
        if (end == v.c_str() || !std::isfinite(f)) return false;
        *outF = std::max(it.fmin, std::min(it.fmax, f));
        return std::fabs(*outF - *it.f) > 1e-5f;
    }
    case ui::Type::List: {
        const size_t bar = v.find('|');
        int n = -1;
        if (bar != std::string::npos) {  // the option by its text first: lists that grow or are reordered
            const std::string text = v.substr(bar + 1);
            for (size_t k = 0; k < it.opts.size(); ++k)
                if (clean(it.opts[k]) == text) { n = int(k); break; }
        }
        if (n < 0) {
            char* end = nullptr;
            const long idx = strtol(v.c_str(), &end, 10);
            if (end == v.c_str() || idx < 0 || idx >= long(it.opts.size())) return false;
            n = int(idx);
        }
        *outI = n;
        return n != *it.i;
    }
    default: return false;
    }
}

void noteDefaults(int id) {
    forRows(id, [](ui::Item& it, const std::string& k) { g_defaults.emplace(k, valueOf(it)); });
}

// A static page made after the start (Vehicle Mods, a ped's Clothing page...): its rows' values when first seen.
void noteNewPages() {
    for (; g_noted < ui::menuCount(); ++g_noted) noteDefaults(g_noted);
}

bool expHidden(const ui::Item& it) { return it.badge == ui::Badge::Exp && !ui::settings.experimental; }

// The rows of the pages built so far, merged into g_values: a row at its default leaves it, any other is stored. Rows of
// pages not built this session, and EXP rows while Experimental Options is off, keep what they had.
void merge() {
    noteNewPages();
    for (int id = 0; id < ui::menuCount(); ++id)
        forRows(id, [](ui::Item& it, const std::string& k) {
            if (expHidden(it)) return;
            const std::string v = valueOf(it);
            auto d = g_defaults.find(k);
            if (d != g_defaults.end() && d->second == v) g_values.erase(k);
            else g_values[k] = v;
        });
}

void write() {
    util::Ini ini;
    ini.load(path());
    std::vector<std::pair<std::string, std::string>> kept;
    for (auto& kv : ini.kv)
        if (kv.first.rfind(kPrefix, 0) != 0) kept.push_back(kv);
    ini.kv = std::move(kept);
    ini.seti(kEnabledKey, g_enabled ? 1 : 0);
    for (const auto& kv : g_values) ini.set(kPrefix + kv.first, kv.second);
    ini.save(path(), "# Kerosene settings (written by the menu; safe to edit while the game is closed)\n");
    settingsm::save();  // puts its own header back; it keeps keys it doesn't own, remember.* among them
    g_written = g_values;
}

void flush(bool force) {
    merge();
    if (force || g_values != g_written) write();
}

ui::Item* findRow(int id, const std::string& key) {
    ui::Item* found = nullptr;
    forRows(id, [&](ui::Item& it, const std::string& k) { if (!found && k == key) found = &it; });
    return found;
}

void restore() {
    noteNewPages();
    int restored = 0;
    for (int id = 0; id < ui::menuCount(); ++id) {
        if (!ui::get(id).remember) continue;
        if (ui::get(id).rebuild) {  // a dynamic page: build its rows now, if anything is kept under its name
            const std::string page = pageName(id) + ".";
            auto first = g_values.lower_bound(page);
            if (first == g_values.end() || first->first.rfind(page, 0) != 0) continue;  // nothing remembered for it
            ui::rebuildMenu(id);
        }
        // The page's rows that have a value kept (a row may be kept under another page's name: it moved).
        std::vector<std::string> keys;
        forRows(id, [&](ui::Item&, const std::string& k) { if (g_values.count(k)) keys.push_back(k); });
        for (const std::string& k : keys) {
            // Found again for each row: a row's change code may rebuild the page, which replaces its items.
            ui::Item* it = findRow(id, k);
            if (!it || expHidden(*it)) continue;
            auto d = g_defaults.find(k);
            if (d != g_defaults.end() && d->second != valueOf(*it)) continue;  // changed this session already: theirs wins
            int vi = 0; float vf = 0; bool vb = false;
            if (!parse(*it, g_values[k], &vi, &vf, &vb)) continue;
            if (it->type == ui::Type::Toggle) *it->b = vb;
            else if (it->type == ui::Type::Float) *it->f = vf;
            else *it->i = vi;
            ++restored;
            util::log("remember: %s = %s", k.c_str(), g_values[k].c_str());  // what came back, for a report
            if (it->quiet || !it->fn) continue;
            auto action = it->fn;  // a copy, as in ui::adjust
            action();
        }
    }
    util::log("remember: %d option(s) restored", restored);
    // Says where to switch it off or forget it, for whoever didn't expect their options back.
    if (restored)
        util::notify(restored == 1 ? "Restored %d option from last time (Settings > Remember Options)"
                                   : "Restored %d options from last time (Settings > Remember Options)", restored);
}
}  // namespace

bool& enabled() { return g_enabled; }
int count() { return int(g_values.size()); }

void load() {
    util::Ini ini;
    ini.load(path());
    g_enabled = ini.geti(kEnabledKey, 1) != 0;
    g_values.clear();
    for (const auto& kv : ini.kv)
        if (kv.first.rfind(kPrefix, 0) == 0 && kv.first.size() > strlen(kPrefix)) g_values[kv.first.substr(strlen(kPrefix))] = kv.second;
    g_written = g_values;
    g_loaded = true;
    util::log("remember: %s, %d option(s) in settings.ini", g_enabled ? "on" : "off", int(g_values.size()));
}

void snapshotDefaults() {
    if (g_snapped) return;
    g_snapped = true;
    noteNewPages();
}

void changed() { g_soon = true; }

void eachKey(const std::function<void(const std::string&)>& fn) {
    for (int id = 0; id < ui::menuCount(); ++id) forRows(id, [&](ui::Item&, const std::string& k) { fn(k); });
}

void pageBuilt(int id) {
    if (g_snapped && id >= 0 && id < ui::menuCount()) noteDefaults(id);
}

void setEnabled(bool on) {
    g_enabled = on;
    if (on) {
        // Switched on in this session: what differs from the defaults now is remembered at once (anything kept
        // from an earlier time it was on is dropped, so it can't come back unasked).
        g_values.clear();
        g_restored = true;
    }
    flush(true);
}

void forget() {
    g_values.clear();
    // What's on now stays on until the game closes, but isn't remembered: only what changes from here is.
    for (int id = 0; id < ui::menuCount(); ++id)
        forRows(id, [](ui::Item& it, const std::string& k) { g_defaults[k] = valueOf(it); });
    write();
    util::log("remember: everything forgotten");
}

void tick(double now) {
    if (!g_loaded || !g_snapped || !g_enabled) return;
    if (!g_restored) {
        // Wait until the player has been in control for a few seconds: many options need the player ped (or a vehicle).
        // Nothing is written before that: every row is still at its default, which would drop what's remembered.
        const Ped p = game::me();
        if (!p.valid() || !game::exists(p)) { g_inControlSince = -1; return; }
        if (g_inControlSince < 0) g_inControlSince = now;
        if (now - g_inControlSince < kSettle) return;
        g_restored = true;
        restore();
        g_nextPoll = 0;  // one write now: drops stored rows that only repeat their default
    }
    // A change in the menu is written within half a second (at most twice a second while a slider is held); anything
    // else is found by the once-a-second poll.
    if ((g_soon && now - g_lastFlush >= 0.5) || now >= g_nextPoll) {
        g_soon = false;
        g_lastFlush = now;
        g_nextPoll = now + kPollEvery;
        flush(false);
    }
}

}  // namespace remember
