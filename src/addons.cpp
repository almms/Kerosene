// Kerosene - addons: other plugins that add pages and items to the menu (include\kerosene_addon.h, docs\ADDONS.md).
//
// An addon page is an ordinary ui::Menu whose items are rebuilt from the addon's own item list each time the page
// is entered, so a page can change while it is open and no raw pointer into the addon's memory is ever kept.
//
// The addon API is by NaVAWU (github.com/NaVAWU), pull request #30, ported to 0.10.0 on merge: translated labels,
// %% in number formats, the fault and data-reload fixes listed in CHANGELOG.md.
#include "kerosene.h"

extern bool g_unloaded;  // main.cpp: Unload Kerosene was used (nothing new is started after that)

#include <algorithm>
#include <cctype>
#include <cstring>
#include <deque>
#include <memory>
#include <type_traits>

namespace addons {
namespace {
// Settings kept in settings.ini (the Addon Settings page).
struct Config {
    bool enabled = true;
    int jobCap = 8;                 // pending jobs per addon
    int faultLimit = 3;             // faults inside faultWindow seconds that switch an addon off
    int faultWindow = 30;
    int slowMs = 5;                 // a callback slower than this is logged (0: never)
    int maxItems = 128;             // items shown at once on one page
    int maxPages = 32;              // pages per addon
    int maxSubs = 32;               // event subscriptions per addon
    int notifyMs = 400;             // least time between two notifications of one addon
    int logLines = 40;              // log lines per 10 s per addon
    int maxEvents = 64;             // events waiting for the UI fiber
    int maxData = 2000;             // vehicles, peds and scenarios one addon may add, each
    bool saveValues = true;         // remember the values of items an addon asked to be saved
    std::vector<std::string> off;   // ids the user switched off
} g_cfg;

bool contains(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

// Active: running. Disabled: switched off (by the user, or all addons are). Gone: its module was unloaded.
// Rejected: init failed. Faulted: switched off after repeated faults. Replaced: switched off and on again, a newer record took its place.
enum class State { Active, Gone, Rejected, Disabled, Replaced, Faulted };
enum class Kind { Action, Toggle, Int, Float, List, Link, Info, Header, Text };

struct AItem {
    Kind kind = Kind::Action;
    std::string label, desc, fmt;
    std::vector<std::string> opts;
    bool b = false;
    int i = 0, imin = 0, imax = 0, istep = 1;
    float f = 0, fmin = 0, fmax = 0, fstep = 0.1f;
    int badge = KEROSENE_BADGE_NONE;
    bool removed = false;
    bool hidden = false;
    KeroMenu target = 0;
    KeroActionFn onAction = nullptr;
    KeroToggleFn onToggle = nullptr;
    KeroIntFn onInt = nullptr;
    KeroFloatFn onFloat = nullptr;
    KeroTextFn onText = nullptr;
    KeroStringFn onString = nullptr;
    std::string text, prompt;  // Text items: the value and what the prompt asks
    bool saved = false;        // item_set_saved: the value is kept in the addon's values.ini
    std::string saveKey;
    void* user = nullptr;
};

constexpr size_t kMaxSlots = 4096;  // items added to one page since it was last cleared (removed ones keep their slot)

struct AMenu {
    int ui = -1;  // id in ui::
    std::string title;
    std::deque<std::unique_ptr<AItem>> items;     // a slot number is the position + 1
    std::deque<std::unique_ptr<AItem>> graveyard; // cleared items, kept until the end of the frame (the ui may still point at them)
    uint8_t gen = 0;                              // bumped by menu_clear: older handles stop working
    int live = 0;                                 // items not removed (what the Max Items Per Page limit counts)
    bool visible = true;
};

// A KeroItem: page (7 bits), generation (8 bits), slot (17 bits).
KeroItem makeHandle(KeroMenu menu, uint8_t gen, uint32_t slot) { return (menu << 25) | (uint32_t(gen) << 17) | slot; }

struct Subscription {
    int32_t handle;
    uint32_t type;
    KeroEventFn fn;
    void* user;
};

struct Addon {
    Addon(const Module& m, const KeroseneAddonInfoV1& i) : mod(m), info(i), on(!contains(g_cfg.off, i.id)) {}
    Module mod;
    KeroseneAddonInfoV1 info;
    KeroseneApiV1 api{};
    State state = State::Active;
    bool on = true;  // the user's switch for this addon
    std::deque<AMenu> menus;  // KeroMenu is the index + 1
    KeroTickFn tick = nullptr;
    void* tickUser = nullptr;
    int pendingJobs = 0;
    std::vector<int> dirty;   // menus to rebuild at the end of the frame
    std::vector<double> faults;  // times of the latest faults
    std::string lastError;
    double lastSlowLog = -1e9;
    std::vector<Subscription> subs;
    int32_t nextSub = 0;
    double notifyAt = -1e9;               // last notification, for the rate limit
    double logWindow = -1e9;              // start of the current 10 s window of log lines
    int logCount = 0, logDropped = 0;
    std::vector<std::string> limitsSaid;  // limits already logged for this addon (once each)
    std::vector<std::string> data[4];     // lines added by add_data / add_location: vehicles, peds, scenarios, locations
    bool feeds = false;                   // it adds to Kerosene's lists (files or add_data): they are reloaded when it comes or goes
    int nextLoc = 1;
    util::Ini values;                     // saved values (values.ini in the addon's data folder)
    bool valuesLoaded = false, valuesDirty = false;
    double valuesAt = -1e9;               // last write
    std::vector<KeroItem> restore;        // items whose saved value is to be handed to the addon on the next tick
};

// An event waiting to be delivered on the UI fiber (spawns and model changes happen on the worker fiber).
struct Pending {
    uint32_t type;
    double time;
    std::vector<uint8_t> data;
};
std::vector<Pending> g_pending;
bool g_menuWasOpen = false;
bool g_cleanWas = false;
bool g_dataDirty = false;  // an addon came or went: its vehicles, peds and scenarios are reloaded at the end of the frame

std::deque<std::unique_ptr<Addon>> g_addons;
int g_pageId = -1;
bool g_pageDirty = false;  // the Addons page lists something that changed

void fault(Addon& a, const char* what, unsigned code);
void slow(Addon& a, const char* what, double seconds);

#ifdef _WIN32
unsigned sehCall(void (*fn)(void*), void* arg) {
    unsigned code = 0;
    __try {
        fn(arg);
    } __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return code ? code : 1;
    }
    return 0;
}
#endif
template <class F> void thunk(void* p) { (*static_cast<F*>(p))(); }

// Every call into an addon goes through here: a fault (access violation, thrown exception...) is caught and counted,
// and a slow call is logged. Returns false after a fault.
template <class F> bool guarded(Addon* a, const char* what, F&& f) {
    using Fn = std::remove_reference_t<F>;
    const double t0 = util::now();
    unsigned code = 0;
#ifdef _WIN32
    code = sehCall(thunk<Fn>, &f);
#else
    try { f(); } catch (...) { code = 1; }
#endif
    if (a) {
        if (code) fault(*a, what, code);
        else slow(*a, what, util::now() - t0);
    }
    return code == 0;
}

Addon* byContext(void* ctx) {
    for (auto& a : g_addons)
        if (a.get() == ctx && a->state == State::Active) return a.get();
    return nullptr;
}

std::string clip(const char* s, size_t chars) {
    std::string out;
    for (; s && *s; ++s)
        if (static_cast<unsigned char>(*s) >= 0x20 && *s != 0x7F) out += *s;
    return util::utf8Prefix(out, chars);
}

// A printf format for one number: exactly one conversion from `allowed` (flags, then a width and a precision of at
// most two digits each), with any text and %% around it; otherwise the default. Kept short: it is printed every frame
// (and passed through the translation lookup of util::fmt, whose translations are checked against the English).
std::string safeFmt(const char* f, const char* allowed, const char* def) {
    if (!f) return def;
    const std::string s = f;
    if (s.size() > 32) return def;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    int conversions = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (static_cast<unsigned char>(s[i]) < 0x20) return def;
        if (s[i] != '%') continue;
        if (i + 1 < s.size() && s[i + 1] == '%') { ++i; continue; }  // a literal percent sign
        size_t q = i + 1;
        while (q < s.size() && strchr("-+ 0#", s[q])) ++q;
        size_t d = q;
        while (q < s.size() && digit(s[q])) ++q;
        if (q - d > 2) return def;
        if (q < s.size() && s[q] == '.') {
            d = ++q;
            while (q < s.size() && digit(s[q])) ++q;
            if (q - d > 2) return def;
        }
        if (q >= s.size() || !strchr(allowed, s[q]) || ++conversions > 1) return def;
        i = q;
    }
    return conversions == 1 ? s : def;
}

bool validId(const char* id) {
    if (!id || !*id) return false;
    for (const char* p = id; *p; ++p)
        if (!isalnum(static_cast<unsigned char>(*p)) && *p != '.' && *p != '_' && *p != '-') return false;
    // The id names a folder: no "..", and no leading or trailing dot.
    return id[0] != '.' && id[strlen(id) - 1] != '.' && !strstr(id, "..");
}

// An addon hit one of the user's limits: said once in the log, so the author can find out why.
void limitReached(Addon& a, const char* what) {
    if (contains(a.limitsSaid, what)) return;
    a.limitsSaid.push_back(what);
    util::log("addon %s: the limit for %s is reached (Settings > Advanced > Addon Settings > Limits)", a.info.id, what);
}

AMenu* menuOf(Addon& a, KeroMenu m) { return m >= 1 && m <= a.menus.size() ? &a.menus[m - 1] : nullptr; }

AItem* itemOf(Addon& a, KeroItem h, int* menuIndex = nullptr) {
    const uint32_t mi = (h >> 25), gen = (h >> 17) & 0xFF, ii = (h & 0x1FFFF);
    if (!mi || !ii || mi > a.menus.size() || gen != a.menus[mi - 1].gen || ii > a.menus[mi - 1].items.size()) return nullptr;
    AItem& it = *a.menus[mi - 1].items[ii - 1];
    if (it.removed) return nullptr;
    if (menuIndex) *menuIndex = int(mi - 1);
    return &it;
}

// ---- saved values ----------------------------------------------------------------------------------------
std::wstring addonDirW(const Addon& a) {
    std::wstring d = util::dataDir() + L"addons\\";
    for (const char* c = a.info.id; *c; ++c) d += wchar_t(*c);  // ids are plain ASCII (validId)
    return d + L"\\";
}

std::string valueText(const AItem& it) {
    switch (it.kind) {
    case Kind::Toggle: return it.b ? "1" : "0";
    case Kind::Int: case Kind::List: return std::to_string(it.i);
    case Kind::Float: return util::fmt("%.6g", double(it.f));
    case Kind::Text: return it.text;
    default: return "";
    }
}

// Sets the item to a saved value (clamped like any value). False if it can't be read.
bool applyValue(AItem& it, const std::string& v) {
    switch (it.kind) {
    case Kind::Toggle: it.b = v == "1"; return true;
    case Kind::Int: it.i = std::min(std::max(int(strtol(v.c_str(), nullptr, 10)), it.imin), it.imax); return true;
    case Kind::List: it.i = std::min(std::max(int(strtol(v.c_str(), nullptr, 10)), 0), int(it.opts.size()) - 1); return true;
    case Kind::Float: {
        const float f = strtof(v.c_str(), nullptr);
        if (!std::isfinite(f)) return false;
        it.f = std::min(std::max(f, it.fmin), it.fmax);
        return true;
    }
    case Kind::Text: it.text = clip(v.c_str(), KEROSENE_MAX_TEXT); return true;
    default: return false;
    }
}

// A saved item changed: remember it (written a moment later, in addons::tick).
void noteChange(Addon& a, const AItem& it) {
    if (!it.saved || !g_cfg.saveValues) return;
    a.values.set(it.saveKey, valueText(it));
    a.valuesDirty = true;
}

void flushValues(Addon& a) {
    if (!a.valuesDirty) return;
    a.valuesDirty = false;
    a.valuesAt = util::now();
    CreateDirectoryW((util::dataDir() + L"addons\\").c_str(), nullptr);
    CreateDirectoryW(addonDirW(a).c_str(), nullptr);
    if (!a.values.save(addonDirW(a) + L"values.ini", "# Kerosene: values this addon asked to keep (page/label = value)\n"))
        util::log("addon %s: could not write values.ini", a.info.id);
}

void markDirty(Addon& a, int menuIndex) {
    if (std::find(a.dirty.begin(), a.dirty.end(), menuIndex) == a.dirty.end()) a.dirty.push_back(menuIndex);
}

// Does the addon's data folder hold lists or themes for Kerosene? (Only then are the lists reloaded when it starts.)
bool hasDataFiles(const Addon& a) {
    static const wchar_t* const kFiles[] = {L"vehicles.txt", L"peds.txt", L"scenarios.txt", L"locations.txt"};
    const std::wstring dir = addonDirW(a);
    for (const wchar_t* f : kFiles)
        if (util::fileExists(dir + f)) return true;
#ifdef _WIN32
    const DWORD at = GetFileAttributesW((dir + L"themes").c_str());
    return at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY);
#else
    return false;
#endif
}

// The addon stops being called; its pages say so the next time they are drawn.
void retire(Addon& a, State to) {
    flushValues(a);
    a.state = to;
    // Its vehicles, peds, scenarios, places and themes go: a full reload, so only when it had some.
    if (a.feeds || hasDataFiles(a)) g_dataDirty = true;
    a.tick = nullptr;
    a.subs.clear();
    for (size_t i = 0; i < a.menus.size(); ++i) markDirty(a, int(i));
    g_pageDirty = true;
}

std::string faultText(unsigned code) {
#ifdef _WIN32
    return code == 0xC0000005u ? "access violation" : util::fmt("exception 0x%08X", code);
#else
    return util::fmt("exception %u", code);
#endif
}

void fault(Addon& a, const char* what, unsigned code) {
    const double now = util::now();
    a.faults.erase(std::remove_if(a.faults.begin(), a.faults.end(), [&](double t) { return now - t > g_cfg.faultWindow; }), a.faults.end());
    a.faults.push_back(now);
    a.lastError = util::fmt("%s: %s", what, faultText(code).c_str());
    util::log("addon %s faulted in %s (%s), %d in the last %d s", a.info.id, what, faultText(code).c_str(), int(a.faults.size()), g_cfg.faultWindow);
    if (a.state != State::Active || int(a.faults.size()) < g_cfg.faultLimit) return;
    // Off and saved as off, so it stays off until the user switches it back on.
    a.on = false;
    if (!contains(g_cfg.off, a.info.id)) g_cfg.off.push_back(a.info.id);
    retire(a, State::Faulted);
    settingsm::save();
    util::notify("Addon %s switched off after %d faults (Settings > Advanced > Addon Settings)", a.info.name, int(a.faults.size()));
}

void slow(Addon& a, const char* what, double seconds) {
    if (g_cfg.slowMs <= 0 || seconds * 1000.0 < g_cfg.slowMs) return;
    const double now = util::now();
    if (now - a.lastSlowLog < 10.0) return;  // not more than a line per 10 s
    a.lastSlowLog = now;
    util::log("addon %s: %s took %.1f ms (limit %d ms)", a.info.id, what, seconds * 1000.0, g_cfg.slowMs);
}

void rebuild(Addon* a, int mi, ui::Menu& m) {
    if (a->state != State::Active) {
        m.info(a->state == State::Disabled ? "This addon is switched off" : a->state == State::Faulted ? "This addon was switched off after repeated faults" : a->state == State::Rejected ? "This addon failed to start" : "This addon is no longer loaded",
               "Switch it on in Settings > Advanced > Addon Settings.");
        return;
    }
    // An item's function runs only while the addon does: a row may still be on screen for the rest of the frame in
    // which the addon was switched off, faulted or found unloaded.
    auto live = [a] { return a->state == State::Active; };
    const auto& items = a->menus[mi].items;
    for (size_t slot = 0; slot < items.size(); ++slot) {
        AItem& it = *items[slot];
        if (it.removed || it.hidden) continue;
        AItem* p = &it;  // owned by a unique_ptr: stays put until the page is cleared (and then until the frame ends)
        switch (it.kind) {
        case Kind::Action:
            m.action(it.label, it.desc, [a, p, live] { if (live()) guarded(a, "action", [&] { if (p->onAction) p->onAction(p->user); }); });
            break;
        case Kind::Toggle:
            m.toggle(it.label, &p->b, it.desc, [a, p, live] {
                if (!live()) return;
                noteChange(*a, *p);
                guarded(a, "toggle", [&] { if (p->onToggle) p->onToggle(p->user, p->b ? 1 : 0); });
            });
            break;
        case Kind::Int:
            m.integer(it.label, &p->i, it.imin, it.imax, it.istep, p->fmt.c_str(), it.desc, [a, p, live] {
                if (!live()) return;
                noteChange(*a, *p);
                guarded(a, "int", [&] { if (p->onInt) p->onInt(p->user, p->i); });
            });
            break;
        case Kind::Float:
            m.real(it.label, &p->f, it.fmin, it.fmax, it.fstep, p->fmt.c_str(), it.desc, [a, p, live] {
                if (!live()) return;
                noteChange(*a, *p);
                guarded(a, "float", [&] { if (p->onFloat) p->onFloat(p->user, p->f); });
            });
            break;
        case Kind::List:
            m.list(it.label, &p->i, it.opts, it.desc, [a, p, live] {
                if (!live()) return;
                noteChange(*a, *p);
                guarded(a, "list", [&] { if (p->onInt) p->onInt(p->user, p->i); });
            });
            break;
        case Kind::Link: {
            AMenu* t = menuOf(*a, it.target);
            if (t && t->visible) m.link(it.label, t->ui, it.desc);
            break;
        }
        case Kind::Text: {
            // By slot number (a deque's elements aren't contiguous, so no pointer arithmetic on them).
            const KeroItem h = makeHandle(KeroMenu(mi + 1), a->menus[mi].gen, uint32_t(slot) + 1);
            m.action(it.label, it.desc, [a, h, live] {
                AItem* q = live() ? itemOf(*a, h) : nullptr;
                if (!q) return;
                ui::textInput(q->prompt.empty() ? q->label : q->prompt, q->text, [a, h](const std::string& v) {
                    AItem* r = a->state == State::Active ? itemOf(*a, h) : nullptr;
                    if (!r) return;
                    r->text = clip(v.c_str(), KEROSENE_MAX_TEXT);
                    noteChange(*a, *r);
                    markDirty(*a, int((h >> 25) - 1));
                    guarded(a, "text", [&] { if (r->onString) r->onString(r->user, r->text.c_str()); });
                });
            }).val([p] { return p->text.empty() ? i18n::tr("(empty)") : p->text; });
            break;
        }
        case Kind::Header:  // a heading, or a plain line when the label is empty
            m.info(it.label.empty() ? std::string("--------") : "---- " + it.label + " ----", it.desc, [] { return std::string(); });
            break;
        case Kind::Info:
            m.info(it.label, it.desc, [a, p, live] {
                char buf[KEROSENE_MAX_TEXT + 1] = {};
                if (!p->onText || !live()) return std::string();
                guarded(a, "info", [&] { p->onText(p->user, buf, KEROSENE_MAX_TEXT); });
                buf[KEROSENE_MAX_TEXT] = 0;
                return clip(buf, KEROSENE_MAX_TEXT);
            });
            break;
        }
        if (it.badge == KEROSENE_BADGE_EXP) m.exp();
        else if (it.badge == KEROSENE_BADGE_NA) m.na();
    }
}

KeroItem addItem(void* ctx, KeroMenu menu, Kind kind, const char* label, const char* desc, AItem** out) {
    Addon* a = byContext(ctx);
    AMenu* m = a ? menuOf(*a, menu) : nullptr;
    if (!m || !label || m->items.size() >= kMaxSlots) return 0;  // label may be empty (a separator)
    if (m->live >= g_cfg.maxItems) {
        limitReached(*a, "items per page");
        return 0;
    }
    m->items.push_back(std::make_unique<AItem>());
    ++m->live;
    AItem& it = *m->items.back();
    it.kind = kind;
    it.label = clip(label, KEROSENE_MAX_LABEL);
    it.desc = clip(desc, KEROSENE_MAX_DESCRIPTION);
    *out = &it;
    markDirty(*a, int(menu - 1));
    return makeHandle(menu, m->gen, uint32_t(m->items.size()));
}

// ---- the API table ---------------------------------------------------------------------------------------
int32_t KEROSENE_CALL api_register_tick(void* ctx, KeroTickFn fn, void* user) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    a->tick = fn;
    a->tickUser = user;
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_unregister_addon(void* ctx) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    retire(*a, State::Gone);
    util::log("addon %s: unregistered", a->info.id);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_post_job(void* ctx, const char* label, KeroJobFn fn, void* user) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    if (!fn) return KEROSENE_BAD_ARG;
    // Addons together leave 8 of the worker's 32 places to Kerosene, so a busy addon never makes a spawn say "Busy".
    if (a->pendingJobs >= g_cfg.jobCap || jobs::queued() >= 24) return KEROSENE_QUEUE_FULL;
    ++a->pendingJobs;
    const std::string name = clip(label, 40);
    const bool queued = jobs::post(name.empty() ? a->info.name : name.c_str(), [a, fn, user] {
        --a->pendingJobs;
        if (a->state == State::Active) guarded(a, "job", [&] { fn(user); });
    });
    if (!queued) --a->pendingJobs;
    return queued ? KEROSENE_OK : KEROSENE_QUEUE_FULL;
}

KeroMenu KEROSENE_CALL api_menu_create(void* ctx, const char* title) {
    Addon* a = byContext(ctx);
    if (!a || !title) return 0;
    if (a->menus.size() >= size_t(g_cfg.maxPages)) {
        limitReached(*a, "pages");
        return 0;
    }
    const int mi = int(a->menus.size());
    a->menus.emplace_back();
    a->menus.back().title = clip(title, KEROSENE_MAX_LABEL);
    a->menus.back().ui = ui::create(a->menus.back().title.c_str());
    ui::get(a->menus.back().ui).rebuild = [a, mi](ui::Menu& m) { rebuild(a, mi, m); };
    ui::get(a->menus.back().ui).remember = false;  // an addon keeps its own values (Save Addon Values)
    return KeroMenu(mi + 1);
}

int32_t KEROSENE_CALL api_menu_set_visible(void* ctx, KeroMenu menu, int32_t visible) {
    Addon* a = byContext(ctx);
    AMenu* m = a ? menuOf(*a, menu) : nullptr;
    if (!m) return KEROSENE_BAD_HANDLE;
    m->visible = visible != 0;
    for (size_t i = 0; i < a->menus.size(); ++i) markDirty(*a, int(i));
    return KEROSENE_OK;
}

KeroItem KEROSENE_CALL api_add_action(void* ctx, KeroMenu menu, const char* label, const char* desc, KeroActionFn fn, void* user) {
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Action, label, desc, &it);
    if (h) { it->onAction = fn; it->user = user; }
    return h;
}

KeroItem KEROSENE_CALL api_add_toggle(void* ctx, KeroMenu menu, const char* label, const char* desc, int32_t initial,
                                      KeroToggleFn fn, void* user) {
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Toggle, label, desc, &it);
    if (h) { it->b = initial != 0; it->onToggle = fn; it->user = user; }
    return h;
}

KeroItem KEROSENE_CALL api_add_int(void* ctx, KeroMenu menu, const char* label, const char* desc, int32_t initial, int32_t mn,
                                   int32_t mx, int32_t step, const char* fmt, KeroIntFn fn, void* user) {
    if (mn > mx) return 0;
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Int, label, desc, &it);
    if (!h) return 0;
    it->imin = mn; it->imax = mx; it->istep = step > 0 ? step : 1;
    it->i = std::min(std::max(initial, mn), mx);
    it->fmt = safeFmt(fmt, "di", "%d");
    it->onInt = fn; it->user = user;
    return h;
}

KeroItem KEROSENE_CALL api_add_float(void* ctx, KeroMenu menu, const char* label, const char* desc, float initial, float mn,
                                     float mx, float step, const char* fmt, KeroFloatFn fn, void* user) {
    if (!(mn <= mx)) return 0;
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Float, label, desc, &it);
    if (!h) return 0;
    it->fmin = mn; it->fmax = mx; it->fstep = step > 0 ? step : 0.1f;
    it->f = std::min(std::max(initial, mn), mx);
    it->fmt = safeFmt(fmt, "fFgGeE", "%.2f");
    it->onFloat = fn; it->user = user;
    return h;
}

KeroItem KEROSENE_CALL api_add_list(void* ctx, KeroMenu menu, const char* label, const char* desc, const char* const* options,
                                    uint32_t count, int32_t initial, KeroIntFn fn, void* user) {
    if (!options || !count || count > uint32_t(KEROSENE_MAX_OPTIONS)) return 0;
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::List, label, desc, &it);
    if (!h) return 0;
    for (uint32_t k = 0; k < count; ++k) it->opts.push_back(clip(options[k], KEROSENE_MAX_OPTION));
    it->i = std::min(std::max(initial, 0), int(count) - 1);
    it->onInt = fn; it->user = user;
    return h;
}

KeroItem KEROSENE_CALL api_add_link(void* ctx, KeroMenu menu, const char* label, const char* desc, KeroMenu target) {
    Addon* a = byContext(ctx);
    if (!a || !menuOf(*a, target)) return 0;
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Link, label, desc, &it);
    if (h) it->target = target;
    return h;
}

KeroItem KEROSENE_CALL api_add_text_input(void* ctx, KeroMenu menu, const char* label, const char* desc, const char* prompt,
                                          const char* initial, KeroStringFn fn, void* user) {
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Text, label, desc, &it);
    if (!h) return 0;
    it->prompt = clip(prompt, KEROSENE_MAX_LABEL);
    it->text = clip(initial, KEROSENE_MAX_TEXT);
    it->onString = fn; it->user = user;
    return h;
}

int32_t KEROSENE_CALL api_item_set_text(void* ctx, KeroItem h, const char* text) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a && text ? itemOf(*a, h, &mi) : nullptr;
    if (!it || it->kind != Kind::Text) return KEROSENE_BAD_HANDLE;
    it->text = clip(text, KEROSENE_MAX_TEXT);
    noteChange(*a, *it);
    markDirty(*a, mi);
    return KEROSENE_OK;
}

// Keep this item's value between sessions (see the header). The saved value, if any, replaces the one it was created with
// and is handed to the addon's callback on the next tick.
int32_t KEROSENE_CALL api_item_set_saved(void* ctx, KeroItem h, int32_t saved) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a ? itemOf(*a, h, &mi) : nullptr;
    if (!it || it->kind == Kind::Action || it->kind == Kind::Link || it->kind == Kind::Info || it->kind == Kind::Header) return KEROSENE_BAD_HANDLE;
    if (!saved || !g_cfg.saveValues) {
        it->saved = false;
        return KEROSENE_OK;
    }
    std::string key = a->menus[mi].title + "/" + it->label;
    for (char& c : key)
        if (c == '=' || c == '\n' || c == '\r') c = '_';
    if (key[0] == '#' || key[0] == ';' || key[0] == '[') key[0] = '_';
    it->saved = true;
    it->saveKey = key;
    if (!a->valuesLoaded) {
        a->valuesLoaded = true;
        a->values.load(addonDirW(*a) + L"values.ini");
    }
    for (const auto& kv : a->values.kv) {
        if (kv.first != key) continue;
        const std::string before = valueText(*it);
        if (applyValue(*it, kv.second) && valueText(*it) != before) {
            a->restore.push_back(h);
            markDirty(*a, mi);
        }
        break;
    }
    return KEROSENE_OK;
}

KeroItem KEROSENE_CALL api_add_header(void* ctx, KeroMenu menu, const char* label) {
    AItem* it;
    return addItem(ctx, menu, Kind::Header, label ? label : "", "", &it);
}

KeroItem KEROSENE_CALL api_add_info(void* ctx, KeroMenu menu, const char* label, const char* desc, KeroTextFn fn, void* user) {
    AItem* it;
    const KeroItem h = addItem(ctx, menu, Kind::Info, label, desc, &it);
    if (h) { it->onText = fn; it->user = user; }
    return h;
}

int32_t KEROSENE_CALL api_item_set_label(void* ctx, KeroItem h, const char* label) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a && label ? itemOf(*a, h, &mi) : nullptr;
    if (!it) return KEROSENE_BAD_HANDLE;
    it->label = clip(label, KEROSENE_MAX_LABEL);
    markDirty(*a, mi);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_badge(void* ctx, KeroItem h, int32_t badge) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a ? itemOf(*a, h, &mi) : nullptr;
    if (!it || badge < KEROSENE_BADGE_NONE || badge > KEROSENE_BADGE_NA) return KEROSENE_BAD_HANDLE;
    it->badge = badge;
    markDirty(*a, mi);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_toggle(void* ctx, KeroItem h, int32_t v) {
    Addon* a = byContext(ctx);
    AItem* it = a ? itemOf(*a, h) : nullptr;
    if (!it || it->kind != Kind::Toggle) return KEROSENE_BAD_HANDLE;
    it->b = v != 0;
    noteChange(*a, *it);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_int(void* ctx, KeroItem h, int32_t v) {
    Addon* a = byContext(ctx);
    AItem* it = a ? itemOf(*a, h) : nullptr;
    if (!it || it->kind != Kind::Int) return KEROSENE_BAD_HANDLE;
    it->i = std::min(std::max(v, it->imin), it->imax);
    noteChange(*a, *it);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_float(void* ctx, KeroItem h, float v) {
    Addon* a = byContext(ctx);
    AItem* it = a ? itemOf(*a, h) : nullptr;
    if (!it || it->kind != Kind::Float) return KEROSENE_BAD_HANDLE;
    it->f = std::min(std::max(v, it->fmin), it->fmax);
    noteChange(*a, *it);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_list(void* ctx, KeroItem h, int32_t index) {
    Addon* a = byContext(ctx);
    AItem* it = a ? itemOf(*a, h) : nullptr;
    if (!it || it->kind != Kind::List) return KEROSENE_BAD_HANDLE;
    it->i = std::min(std::max(index, 0), int(it->opts.size()) - 1);
    noteChange(*a, *it);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_remove(void* ctx, KeroItem h) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a ? itemOf(*a, h, &mi) : nullptr;
    if (!it) return KEROSENE_BAD_HANDLE;
    it->removed = true;
    --a->menus[size_t(mi)].live;
    markDirty(*a, mi);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_visible(void* ctx, KeroItem h, int32_t visible) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a ? itemOf(*a, h, &mi) : nullptr;
    if (!it) return KEROSENE_BAD_HANDLE;
    it->hidden = visible == 0;
    markDirty(*a, mi);
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_item_set_description(void* ctx, KeroItem h, const char* text) {
    Addon* a = byContext(ctx);
    int mi;
    AItem* it = a && text ? itemOf(*a, h, &mi) : nullptr;
    if (!it) return KEROSENE_BAD_HANDLE;
    it->desc = clip(text, KEROSENE_MAX_DESCRIPTION);
    markDirty(*a, mi);
    return KEROSENE_OK;
}

// Removes every item of a page at once (the handles of the old items stop working). The items are freed at the end of the frame.
int32_t KEROSENE_CALL api_menu_clear(void* ctx, KeroMenu menu) {
    Addon* a = byContext(ctx);
    AMenu* m = a ? menuOf(*a, menu) : nullptr;
    if (!m) return KEROSENE_BAD_HANDLE;
    for (auto& it : m->items) m->graveyard.push_back(std::move(it));
    m->items.clear();
    m->live = 0;
    ++m->gen;
    markDirty(*a, int(menu - 1));
    return KEROSENE_OK;
}

// <mods>\Kerosene\addons\<id>\ (made if missing), UTF-8, with the closing backslash.
int32_t KEROSENE_CALL api_get_data_dir(void* ctx, char* out, uint32_t capacity) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    if (!out || !capacity) return KEROSENE_BAD_ARG;
    std::wstring dir = util::dataDir() + L"addons\\";
    CreateDirectoryW(dir.c_str(), nullptr);
    for (const char* c = a->info.id; *c; ++c) dir += wchar_t(*c);  // ids are plain ASCII (validId)
    dir += L"\\";
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::string path = util::toUtf8(dir);
    if (path.size() + 1 > capacity) {
        out[0] = 0;
        return KEROSENE_LIMIT;
    }
    memcpy(out, path.c_str(), path.size() + 1);
    return KEROSENE_OK;
}

bool plainText(const char* s, size_t max) {
    if (!s || !*s || strlen(s) > max) return false;
    for (const unsigned char* c = reinterpret_cast<const unsigned char*>(s); *c; ++c)
        if (*c < 32 || *c == '|' || *c == 127) return false;
    return true;
}

int32_t KEROSENE_CALL api_add_data(void* ctx, int32_t kind, const char* category, const char* name, uint64_t key) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    if (kind < 0 || kind > 2 || !plainText(name, 64) || (category && *category && !plainText(category, 48))) return KEROSENE_BAD_ARG;
    auto& v = a->data[kind];
    if (int(v.size()) >= g_cfg.maxData) {
        limitReached(*a, "vehicles, peds or scenarios added");
        return KEROSENE_LIMIT;
    }
    std::string line;
    if (kind == 2) line = util::fmt("%s|0x%X", name, unsigned(key ? key : util::joaat(name)));
    else line = util::fmt("%s|%s|0x%016llX", category && *category ? category : "Other", name, (unsigned long long)(key ? key : util::modelKey(name)));
    v.push_back(line);
    a->feeds = true;
    g_dataDirty = true;
    return KEROSENE_OK;
}

int32_t KEROSENE_CALL api_add_location(void* ctx, const char* name, float x, float y, float z, const char* region, const char* district, const char* category) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    auto optional = [](const char* s) { return !s || !*s || plainText(s, 48); };
    if (!plainText(name, 64) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !optional(region) || !optional(district) || !optional(category)) return KEROSENE_BAD_ARG;
    if (int(a->data[3].size()) >= g_cfg.maxData) {
        limitReached(*a, "locations added");
        return KEROSENE_LIMIT;
    }
    a->data[3].push_back(util::fmt("%d|%.2f|%.2f|%.2f|%s|%s|%s||%s|", a->nextLoc++, x, y, z, region ? region : "", district ? district : "", category ? category : "", name));
    a->feeds = true;
    g_dataDirty = true;
    return KEROSENE_OK;
}

uint32_t KEROSENE_CALL api_get_state(void* ctx) {
    if (!byContext(ctx)) return 0;
    return (ui::isOpen() ? KEROSENE_STATE_MENU_OPEN : 0) | (ui::settings.cleanMode ? KEROSENE_STATE_CLEAN_MODE : 0) |
           (ui::captureState() == 1 ? KEROSENE_STATE_HIDDEN_FROM_CAPTURE : 0);
}

void KEROSENE_CALL api_notify(void* ctx, const char* text) {
    Addon* a = byContext(ctx);
    if (!a || !text) return;
    const double now = util::now();
    if (now - a->notifyAt < g_cfg.notifyMs / 1000.0) return;  // a message at most every notifyMs per addon
    a->notifyAt = now;
    util::notify("%s", clip(text, 120).c_str());
}

void KEROSENE_CALL api_log(void* ctx, int32_t level, const char* text) {
    Addon* a = byContext(ctx);
    static const char* const tag[] = {"", " warning", " error"};
    if (!a || !text) return;
    const double now = util::now();
    if (now - a->logWindow >= 10.0) {  // at most logLines lines per 10 s per addon
        if (a->logDropped) util::log("addon %s: %d log lines dropped", a->info.id, a->logDropped);
        a->logWindow = now;
        a->logCount = a->logDropped = 0;
    }
    if (a->logCount >= g_cfg.logLines) { ++a->logDropped; return; }
    ++a->logCount;
    util::log("addon %s%s: %s", a->info.id, tag[std::min(std::max(level, 0), 2)], clip(text, 400).c_str());
}

int32_t KEROSENE_CALL api_subscribe(void* ctx, uint32_t type, KeroEventFn fn, void* user) {
    Addon* a = byContext(ctx);
    if (!a || !fn || type < KEROSENE_EVENT_MENU_OPENED || type > KEROSENE_EVENT_CLEAN_MODE_CHANGED) return 0;
    if (a->subs.size() >= size_t(g_cfg.maxSubs)) {
        limitReached(*a, "event subscriptions");
        return 0;
    }
    a->subs.push_back({++a->nextSub, type, fn, user});
    return a->nextSub;
}

int32_t KEROSENE_CALL api_unsubscribe(void* ctx, int32_t handle) {
    Addon* a = byContext(ctx);
    if (!a) return KEROSENE_NOT_ACTIVE;
    for (size_t i = 0; i < a->subs.size(); ++i)
        if (a->subs[i].handle == handle) {
            a->subs.erase(a->subs.begin() + long(i));
            return KEROSENE_OK;
        }
    return KEROSENE_BAD_HANDLE;
}

void fillApi(Addon& a) {
    KeroseneApiV1& t = a.api;
    t = KeroseneApiV1{};
    t.size = sizeof(t);
    t.abi_major = KEROSENE_ADDON_ABI_MAJOR;
    t.abi_minor = KEROSENE_ADDON_ABI_MINOR;
    t.init_reason = KEROSENE_INIT_FIRST_START;
    t.kerosene_major = KEROSENE_VERSION_MAJOR;
    t.kerosene_minor = KEROSENE_VERSION_MINOR;
    t.kerosene_patch = KEROSENE_VERSION_PATCH;
    t.game_build = getGameVersion();
    t.kerosene_version = KEROSENE_VERSION_STRING;
    t.context = &a;
    t.register_tick = api_register_tick;
    t.unregister_addon = api_unregister_addon;
    t.post_job = api_post_job;
    t.menu_create = api_menu_create;
    t.menu_set_visible = api_menu_set_visible;
    t.add_action = api_add_action;
    t.add_toggle = api_add_toggle;
    t.add_int = api_add_int;
    t.add_float = api_add_float;
    t.add_list = api_add_list;
    t.add_link = api_add_link;
    t.add_info = api_add_info;
    t.item_set_label = api_item_set_label;
    t.item_set_badge = api_item_set_badge;
    t.item_set_toggle = api_item_set_toggle;
    t.item_set_int = api_item_set_int;
    t.item_set_float = api_item_set_float;
    t.item_set_list = api_item_set_list;
    t.item_remove = api_item_remove;
    t.notify = api_notify;
    t.log = api_log;
    t.subscribe = api_subscribe;
    t.unsubscribe = api_unsubscribe;
    t.menu_clear = api_menu_clear;
    t.item_set_visible = api_item_set_visible;
    t.item_set_description = api_item_set_description;
    t.get_data_dir = api_get_data_dir;
    t.get_state = api_get_state;
    t.add_data = api_add_data;
    t.add_location = api_add_location;
    t.add_header = api_add_header;
    t.add_text_input = api_add_text_input;
    t.item_set_text = api_item_set_text;
    t.item_set_saved = api_item_set_saved;
}

bool lowerLess(const std::string& x, const std::string& y) {
    return std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(),
                                        [](char p, char q) { return tolower(static_cast<unsigned char>(p)) < tolower(static_cast<unsigned char>(q)); });
}

// The addons to list: alphabetical, the ones that are not running last.
std::vector<Addon*> listed() {
    std::vector<Addon*> list;
    for (auto& a : g_addons)
        if (a->state != State::Replaced) list.push_back(a.get());
    std::sort(list.begin(), list.end(), [](Addon* x, Addon* y) {
        if ((x->state == State::Active) != (y->state == State::Active)) return x->state == State::Active;
        return lowerLess(x->info.name, y->info.name);
    });
    return list;
}

const char* stateText(const Addon& a) {
    switch (a.state) {
    case State::Active: return "Active";
    case State::Disabled: return "Off";
    case State::Faulted: return "Faulted";
    case State::Rejected: return "Failed";
    default: return "Gone";
    }
}

// An addon record whose module could still be loaded (everything but Gone and Replaced).
bool notRunningButKnown(const Addon& a) { return a.state != State::Gone && a.state != State::Replaced; }

// ---- starting and stopping one addon -------------------------------------------------------------------------
bool activate(Addon& a, uint32_t reason) {
    a.state = State::Active;
    a.api.init_reason = reason;
    int32_t r = KEROSENE_ERROR;
    const bool ok = guarded(&a, "init", [&] { r = a.mod.init(&a.api); });
    if (!ok || r != KEROSENE_OK) {
        if (ok) a.lastError = util::fmt("init returned %d", int(r));
        if (a.state == State::Active) retire(a, State::Rejected);
        util::log("addon %s: kerosene_addon_init %s, so it is switched off", a.info.id, ok ? util::fmt("returned %d", int(r)).c_str() : "faulted");
        return false;
    }
    util::log("addon %s %s (%s): loaded, %d page(s)", a.info.id, a.info.version, a.mod.file.c_str(), int(a.menus.size()));
    g_pageDirty = true;
    if (!a.feeds && hasDataFiles(a)) a.feeds = true;
    if (a.feeds) g_dataDirty = true;  // its lists are read now; an addon without any doesn't restart the model checks
    return true;
}

void deactivate(Addon& a) {
    if (a.mod.shutdown) guarded(&a, "shutdown", [&] { a.mod.shutdown(); });
    retire(a, State::Disabled);
    util::log("addon %s: switched off", a.info.id);
}

// Switched on again: a fresh record runs init again, so pages from the earlier run can never come back.
void reactivate(Addon& old) {
    auto n = std::make_unique<Addon>(old.mod, old.info);
    fillApi(*n);
    Addon* p = n.get();
    g_addons.push_back(std::move(n));
    old.state = State::Replaced;
    g_pageDirty = true;
    activate(*p, KEROSENE_INIT_REENABLED);
}

void setOn(Addon& a, bool on) {
    a.on = on;
    const auto it = std::find(g_cfg.off.begin(), g_cfg.off.end(), a.info.id);
    if (on && it != g_cfg.off.end()) g_cfg.off.erase(it);
    if (!on && it == g_cfg.off.end()) g_cfg.off.push_back(a.info.id);
    if (!on && a.state == State::Active) deactivate(a);
    else if (on && (a.state == State::Disabled || a.state == State::Faulted || a.state == State::Rejected) && g_cfg.enabled) reactivate(a);
    settingsm::save();
}

void setMaster() {
    for (size_t i = 0; i < g_addons.size(); ++i) {
        Addon& a = *g_addons[i];
        if (!g_cfg.enabled && a.state == State::Active) deactivate(a);
        else if (g_cfg.enabled && a.state == State::Disabled && a.on) reactivate(a);
    }
    settingsm::save();
    g_pageDirty = true;
}

// ---- the pages -----------------------------------------------------------------------------------------------
int g_settingsId = -1, g_limitsId = -1;

// 0.11.0: the Addons page lists the addons' own pages; their settings are in Settings > Advanced > Addon Settings, and
// the main menu shows Addons only while there's an addon (known()), so it fits on one screen for everyone else.
void rebuildPage(ui::Menu& m) {
    const std::vector<Addon*> list = listed();
    if (list.empty()) {
        m.info("No addons loaded", "An addon is a plugin in the mods folder that uses Kerosene's addon API. It is found within a "
               "couple of minutes of the game starting. Settings > Advanced > Addon Settings rescans for it.");
        return;
    }
    for (Addon* a : list) {
        if (a->state != State::Active || a->menus.empty() || !a->menus[0].visible) {
            m.info(a->info.name, a->state == State::Active ? "This addon has no pages to show."
                                                           : "This addon is not running: Settings > Advanced > Addon Settings switches it on and says why.")
                .val([a] { return a->state == State::Active ? std::string(a->info.version) : i18n::tr(a->state == State::Disabled ? "off" : a->state == State::Faulted ? "faulted" : a->state == State::Rejected ? "failed" : "gone"); });
            continue;
        }
        m.link(a->info.name, a->menus[0].ui, util::fmt("%s %s (%s)", a->info.name, a->info.version, a->info.id))
            .val([a] { return std::string(a->info.version); });
    }
}

void rebuildLimits(ui::Menu& m) {
    auto save = [] { settingsm::save(); };
    m.integer("Max Pending Jobs", &g_cfg.jobCap, 1, 16, 1, "%d", "Jobs one addon may have waiting for the worker. Above that it is told the queue is full.", save);
    m.integer("Max Items Per Page", &g_cfg.maxItems, 8, 512, 8, "%d", "Items one addon page shows at once. Removed items don't count.", save);
    m.integer("Max Pages Per Addon", &g_cfg.maxPages, 1, 64, 1, "%d", "Pages (menus) one addon may create.", save);
    m.integer("Max Event Subscriptions", &g_cfg.maxSubs, 1, 128, 1, "%d", "Events one addon may subscribe to at once.", save);
    m.integer("Max Queued Events", &g_cfg.maxEvents, 16, 512, 16, "%d", "Events waiting to be delivered on the next frame; more are dropped.", save);
    m.integer("Notification Interval", &g_cfg.notifyMs, 0, 5000, 50, "%d ms", "The least time between two notifications of one addon (0: no limit).", save);
    m.integer("Max Data Entries", &g_cfg.maxData, 100, 10000, 100, "%d", "Vehicles, peds and scenarios one addon may add, each.", save);
    m.integer("Log Lines Per 10 s", &g_cfg.logLines, 5, 500, 5, "%d", "How many log lines one addon may write in 10 seconds.", save);
}

void rebuildSettings(ui::Menu& m) {
    m.toggle("Addons Enabled", &g_cfg.enabled, "Master switch. Off: every addon is stopped and none is started.", [] { setMaster(); });
    m.toggle("Save Addon Values", &g_cfg.saveValues, "Remember the values an addon asked to keep (in its folder under mods\\Kerosene\\addons), and give them back next time. Off: they start from the addon's own defaults.", [] { settingsm::save(); });
    m.action("Rescan Addons", "Look for newly loaded addons now (otherwise Kerosene looks a few times after the game starts, then every 2 minutes).", [] {
        const size_t before = g_addons.size();
        instance::rescan();
        util::notify("Rescan done: %d new addon(s)", int(g_addons.size() - before));
    });
    m.link("Limits", g_limitsId, "How much one addon may use: items, pages, jobs, events, messages.");
    m.integer("Fault Limit", &g_cfg.faultLimit, 1, 10, 1, "%d", "Faults (crashes) inside the window that switch an addon off.", [] { settingsm::save(); });
    m.integer("Fault Window", &g_cfg.faultWindow, 5, 120, 5, "%d s", "How many seconds the faults are counted over.", [] { settingsm::save(); });
    m.integer("Slow Callback Warning", &g_cfg.slowMs, 0, 50, 1, "%d ms", "Log an addon call that takes longer than this (0 is off). It is never stopped.", [] { settingsm::save(); });
    for (Addon* a : listed()) {
        m.toggle(a->info.name, &a->on, util::fmt("%s %s (%s)", a->info.version, a->info.id, a->mod.file.c_str()), [a] { setOn(*a, a->on); });
        m.info("    Status", "", [a] { return i18n::tr(stateText(*a)); });
        if (!a->lastError.empty()) m.info("    Last error", "The latest fault of this addon.", [a] { return a->lastError; });
    }
}
}  // namespace

int settingsMenu() { return g_settingsId; }
int known() { return int(listed().size()); }

int buildMenu() {
    g_pageId = ui::create("Addons", "addons");
    g_settingsId = ui::create("Addon Settings", "addon_settings");
    g_limitsId = ui::create("Addon Limits", "addon_limits");
    ui::get(g_pageId).remember = false;      // each addon's switch is saved by the addon code (settings.ini)
    ui::get(g_settingsId).remember = false;  // saved in settings.ini by the addon code itself
    ui::get(g_limitsId).remember = false;
    ui::get(g_pageId).rebuild = rebuildPage;
    ui::get(g_settingsId).rebuild = rebuildSettings;
    ui::get(g_limitsId).rebuild = rebuildLimits;
    return g_pageId;
}

void readSettings(const util::Ini& ini) {
    g_cfg.enabled = ini.geti("addons_enabled", 1) != 0;
    g_cfg.jobCap = std::min(16, std::max(1, ini.geti("addon_job_cap", 8)));
    g_cfg.faultLimit = std::min(10, std::max(1, ini.geti("addon_fault_limit", 3)));
    g_cfg.faultWindow = std::min(120, std::max(5, ini.geti("addon_fault_window", 30)));
    g_cfg.slowMs = std::min(50, std::max(0, ini.geti("addon_slow_ms", 5)));
    g_cfg.maxItems = std::min(512, std::max(8, ini.geti("addon_max_items", 128)));
    g_cfg.maxPages = std::min(64, std::max(1, ini.geti("addon_max_pages", 32)));
    g_cfg.maxSubs = std::min(128, std::max(1, ini.geti("addon_max_subscriptions", 32)));
    g_cfg.maxEvents = std::min(512, std::max(16, ini.geti("addon_max_events", 64)));
    g_cfg.notifyMs = std::min(5000, std::max(0, ini.geti("addon_notify_ms", 400)));
    g_cfg.logLines = std::min(500, std::max(5, ini.geti("addon_log_lines", 40)));
    g_cfg.maxData = std::min(10000, std::max(100, ini.geti("addon_max_data", 2000)));
    g_cfg.saveValues = ini.geti("addon_save_values", 1) != 0;
    g_cfg.off.clear();
    const std::string list = ini.get("addon_disabled", "");
    for (size_t i = 0; i < list.size();) {
        size_t j = list.find(',', i);
        if (j == std::string::npos) j = list.size();
        const std::string id = util::trim(list.substr(i, j - i));
        if (!id.empty()) g_cfg.off.push_back(id);
        i = j + 1;
    }
}

void writeSettings(util::Ini& ini) {
    ini.seti("addons_enabled", g_cfg.enabled);
    ini.seti("addon_job_cap", g_cfg.jobCap);
    ini.seti("addon_fault_limit", g_cfg.faultLimit);
    ini.seti("addon_fault_window", g_cfg.faultWindow);
    ini.seti("addon_slow_ms", g_cfg.slowMs);
    ini.seti("addon_max_items", g_cfg.maxItems);
    ini.seti("addon_max_pages", g_cfg.maxPages);
    ini.seti("addon_max_subscriptions", g_cfg.maxSubs);
    ini.seti("addon_max_events", g_cfg.maxEvents);
    ini.seti("addon_notify_ms", g_cfg.notifyMs);
    ini.seti("addon_log_lines", g_cfg.logLines);
    ini.seti("addon_max_data", g_cfg.maxData);
    ini.seti("addon_save_values", g_cfg.saveValues ? 1 : 0);
    std::string list;
    for (const std::string& id : g_cfg.off) list += (list.empty() ? "" : ",") + id;
    ini.set("addon_disabled", list);
}

bool load(const Module& mod) {
    if (g_unloaded) return false;  // Unload Kerosene: nothing new starts
    KeroseneAddonInfoV1 info{};
    info.size = sizeof(info);
    int32_t r = KEROSENE_ERROR;
    guarded(nullptr, "info", [&] { r = mod.info ? mod.info(&info) : KEROSENE_ERROR; });
    info.id[KEROSENE_MAX_ID] = 0;
    info.name[KEROSENE_MAX_LABEL] = 0;
    info.version[32] = 0;
    if (r != KEROSENE_OK || !validId(info.id)) {
        util::log("addon %s: rejected (kerosene_addon_info failed or gave no valid id)", mod.file.c_str());
        return false;
    }
    if (info.abi_major != KEROSENE_ADDON_ABI_MAJOR || info.abi_minor > KEROSENE_ADDON_ABI_MINOR) {
        util::log("addon %s: rejected (built for addon API %u.%u, this Kerosene has %u.%u)", info.id, info.abi_major, info.abi_minor,
                  KEROSENE_ADDON_ABI_MAJOR, KEROSENE_ADDON_ABI_MINOR);
        return false;
    }
    for (auto& o : g_addons)
        if (notRunningButKnown(*o) && strcmp(o->info.id, info.id) == 0) {  // a faulted or failed one too: switching it on would run both
            util::log("addon %s (%s): rejected, another loaded addon already uses this id", info.id, mod.file.c_str());
            return false;
        }
    snprintf(info.name, sizeof info.name, "%s", clip(info.name, KEROSENE_MAX_LABEL).empty() ? info.id : clip(info.name, KEROSENE_MAX_LABEL).c_str());
    auto a = std::make_unique<Addon>(mod, info);
    fillApi(*a);
    Addon* p = a.get();
    g_addons.push_back(std::move(a));
    g_pageDirty = true;
    if (!g_cfg.enabled || !p->on) {
        p->state = State::Disabled;
        util::log("addon %s %s (%s): found, switched off", p->info.id, p->info.version, mod.file.c_str());
        return true;
    }
    const bool ok = activate(*p, KEROSENE_INIT_FIRST_START);
    if (ok) util::toast("Addon loaded: %s", p->info.name);
    return ok;
}

// Does any running addon want events of this type? (Most spawns and teleports have no listener: nothing is queued.)
static bool wanted(uint32_t type) {
    for (const auto& a : g_addons)
        if (a->state == State::Active)
            for (const Subscription& s : a->subs)
                if (s.type == type) return true;
    return false;
}

static void emit(uint32_t type, const void* data, size_t size) {
    if (!wanted(type)) return;
    if (g_pending.size() >= size_t(g_cfg.maxEvents)) return;  // nobody is listening fast enough: drop rather than grow
    Pending e{type, util::now(), {}};
    if (data) e.data.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    g_pending.push_back(std::move(e));
}

void entitySpawned(int kind, uint64_t model, const Entity& e) {
    KeroEntitySpawnedV1 d{};
    d.kind = uint32_t(kind);
    d.model = model;
    d.entity[0] = e.a;
    d.entity[1] = e.b;
    emit(KEROSENE_EVENT_ENTITY_SPAWNED, &d, sizeof d);
}

// The lines an addon adds to the vehicle, ped, scenario or location list (kind 0 to 3): its files, then its add_data calls.
std::vector<std::string> dataLines(int kind) {
    static const wchar_t* const files[4] = {L"vehicles.txt", L"peds.txt", L"scenarios.txt", L"locations.txt"};
    std::vector<std::string> out;
    if (kind < 0 || kind > 3) return out;
    for (const auto& a : g_addons) {
        if (a->state != State::Active) continue;
        std::wstring dir = util::dataDir() + L"addons\\";
        for (const char* c = a->info.id; *c; ++c) dir += wchar_t(*c);
        std::vector<std::string> mine = util::readLines(dir + L"\\" + files[kind]);
        for (const std::string& l : a->data[kind]) mine.push_back(l);
        int n = 0;
        for (const std::string& raw : mine) {
            std::string l = util::trim(raw);
            if (l.empty() || l[0] == '#') continue;
            if (++n > g_cfg.maxData) { util::log("addon %s: more than %d lines of %ls, the rest is ignored", a->info.id, g_cfg.maxData, files[kind]); break; }
            if (kind == 2) { out.push_back(l); continue; }
            std::vector<std::string> p = util::split(l, '|');
            if (kind == 3) {  // id | x | y | z | region | district | category | flags | name | area
                if (p.size() < 9 || util::trim(p[0]).empty()) continue;
                p[0] = std::string(a->info.id) + ":" + util::trim(p[0]);
                p[6] = std::string(a->info.name) + ": " + (util::trim(p[6]).empty() ? "Other" : util::trim(p[6]));
                std::string joined;
                for (size_t i = 0; i < p.size(); ++i) joined += (i ? "|" : "") + p[i];
                out.push_back(joined);
                continue;
            }
            std::string cat = p.size() > 1 ? util::trim(p[0]) : "Other", rest = p.size() > 1 ? p[1] : p[0];
            if (p.size() > 2) rest += "|" + p[2];  // the optional 0xKEY; a 4th column (a vehicle setup) is not taken from addons
            if (cat.empty()) cat = "Other";
            out.push_back(std::string(a->info.name) + ": " + cat + "|" + rest);
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> themeSources() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& a : g_addons)
        if (a->state == State::Active) out.emplace_back(a->info.id, a->info.name);
    return out;
}

void event(uint32_t type) { emit(type, nullptr, 0); }

void teleported(Vector3 at, bool water) {
    KeroTeleportedV1 d{at.x, at.y, at.z, water ? 1u : 0u};
    emit(KEROSENE_EVENT_TELEPORTED, &d, sizeof d);
}

void playerModelChanged(uint64_t from, uint64_t to) {
    KeroModelChangedV1 d{from, to};
    emit(KEROSENE_EVENT_PLAYER_MODEL_CHANGED, &d, sizeof d);
}

namespace {
// Delivered in the order of the Addons page, each addon only what it subscribed to.
void deliver() {
    if (g_pending.empty()) return;
    std::vector<Pending> events;
    events.swap(g_pending);
    const std::vector<Addon*> order = listed();  // once per frame, not once per event
    for (const Pending& p : events) {
        KeroEventV1 ev{sizeof(KeroEventV1), p.type, p.time, p.data.empty() ? nullptr : p.data.data(), uint32_t(p.data.size())};
        for (Addon* a : order) {
            if (a->state != State::Active) continue;
            const std::vector<Subscription> subs = a->subs;  // an addon may unsubscribe from inside its callback
            for (const Subscription& s : subs)
                if (s.type == p.type && a->state == State::Active) guarded(a, "event", [&] { s.fn(s.user, &ev); });
        }
    }
}
}  // namespace

#ifdef _WIN32
// Is the addon's DLL still loaded? (Checked once a second, so a call into freed memory is rare.)
static bool moduleLoaded(const Addon& a) {
    HMODULE h = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(reinterpret_cast<uintptr_t>(a.mod.init)), &h) &&
           reinterpret_cast<uint64_t>(h) == a.mod.base;
}
#endif

void tick(double now, float dt) {
#ifdef _WIN32
    static double nextLoadedCheck = 0;
    if (now >= nextLoadedCheck) {
        nextLoadedCheck = now + 1.0;
        for (auto& a : g_addons)
            if (notRunningButKnown(*a) && !moduleLoaded(*a)) {
                retire(*a, State::Gone);
                util::log("addon %s: its module was unloaded", a->info.id);
            }
    }
#else
    (void)now;
#endif
    const bool open = ui::isOpen();
    if (open != g_menuWasOpen) {
        g_menuWasOpen = open;
        emit(open ? KEROSENE_EVENT_MENU_OPENED : KEROSENE_EVENT_MENU_CLOSED, nullptr, 0);
    }
    if (ui::settings.cleanMode != g_cleanWas) {
        g_cleanWas = ui::settings.cleanMode;
        KeroCleanModeV1 d{g_cleanWas ? 1u : 0u};
        emit(KEROSENE_EVENT_CLEAN_MODE_CHANGED, &d, sizeof d);
    }
    deliver();
    for (size_t i = 0; i < g_addons.size(); ++i) {
        Addon& a = *g_addons[i];
        if (a.state == State::Active && !a.restore.empty()) {  // saved values go back to the addon, outside its init
            std::vector<KeroItem> todo;
            todo.swap(a.restore);
            for (KeroItem h : todo) {
                AItem* it = itemOf(a, h);
                if (!it) continue;
                guarded(&a, "restore", [&] {
                    if (it->kind == Kind::Toggle && it->onToggle) it->onToggle(it->user, it->b ? 1 : 0);
                    else if ((it->kind == Kind::Int || it->kind == Kind::List) && it->onInt) it->onInt(it->user, it->i);
                    else if (it->kind == Kind::Float && it->onFloat) it->onFloat(it->user, it->f);
                    else if (it->kind == Kind::Text && it->onString) it->onString(it->user, it->text.c_str());
                });
            }
        }
        if (a.valuesDirty && now - a.valuesAt >= 2.0) flushValues(a);
        if (a.state == State::Active && a.tick) guarded(&a, "tick", [&] { a.tick(a.tickUser, double(dt)); });
        // Menus changed this frame are rebuilt here, never from inside the item that changed them.
        for (int mi : a.dirty)
            if (mi < int(a.menus.size()) && ui::currentMenu() == a.menus[mi].ui) ui::refresh();
        a.dirty.clear();
    }
    if (g_pageDirty && (ui::currentMenu() == g_pageId || ui::currentMenu() == g_settingsId)) ui::refresh();
    g_pageDirty = false;
    if (g_dataDirty) {
        g_dataDirty = false;
        models::load();
        locations::load();
        ui::reloadThemes();
        npc::reloadScenarios();
        ui::refresh();
    }
    // Cleared items go now: the menu that showed them has been rebuilt, and a page further back is rebuilt when it is entered again.
    for (auto& a : g_addons)
        for (AMenu& m : a->menus) m.graveyard.clear();
}

void reap(const std::vector<uint64_t>& present) {
    for (auto& a : g_addons) {
        if (!notRunningButKnown(*a)) continue;
        if (std::find(present.begin(), present.end(), a->mod.base) != present.end()) continue;
        retire(*a, State::Gone);
        util::log("addon %s: its module is gone", a->info.id);
    }
}

void shutdown() {
    for (auto& a : g_addons) {
        if (a->state != State::Active) continue;
        if (a->mod.shutdown) guarded(a.get(), "shutdown", [&] { a->mod.shutdown(); });
        retire(*a, State::Gone);
    }
}

#ifdef _WIN32
void found(HMODULE m, const std::wstring& path) {
    auto init = reinterpret_cast<KeroseneAddonInitFn>(GetProcAddress(m, "kerosene_addon_init"));
    if (!init) return;
    const size_t s = path.find_last_of(L"\\/");
    Module mod;
    mod.file = util::toUtf8(s == std::wstring::npos ? path : path.substr(s + 1));
    mod.info = reinterpret_cast<KeroseneAddonInfoFn>(GetProcAddress(m, "kerosene_addon_info"));
    mod.init = init;
    mod.shutdown = reinterpret_cast<KeroseneAddonShutdownFn>(GetProcAddress(m, "kerosene_addon_shutdown"));
    mod.base = reinterpret_cast<uint64_t>(m);
    if (!mod.info) {
        util::log("addon %s: exports kerosene_addon_init but not kerosene_addon_info, so it is ignored", mod.file.c_str());
        return;
    }
    load(mod);
}
#endif
}  // namespace addons
