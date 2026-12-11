// Kerosene - menu engine: theme, drawing, navigation, input, text entry.
//
// Input comes from ViceHook's keyboard handler, not GetAsyncKeyState: while a plugin blocks the game's
// input, ViceHook's GetAsyncKeyState hook answers "nothing pressed" to every caller except ViceHook
// itself (vicehook/src/input.cpp), plugins included. The handler is fed from the real key state, only
// while the game window has focus, once per game frame.
//
// Translations (0.10.0): menu text translated where items are made and drawn, wide-character widths and cuts,
// non-Latin titles in the normal font, by xuanwoa (github.com/xuanwoa, pull request #15).
#include "kerosene.h"
#include <cstring>
#include <sstream>

#include <deque>
#include <fstream>
#include <map>

namespace ui {

Settings settings;

// ---------------------------------------------------------------------------------------------
//  Theme
// ---------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t WithA(uint32_t c, uint32_t a) { return (c & 0xFFFFFF00u) | (a & 0xFFu); }

uint32_t LerpColor(uint32_t a, uint32_t b, float t) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 24; sh += 8) {
        float ca = float((a >> sh) & 0xFF), cb = float((b >> sh) & 0xFF);
        out |= uint32_t(ca + (cb - ca) * t + 0.5f) << sh;
    }
    return out;
}

struct Accent { const char* name; uint32_t primary, secondary; };
const Accent kAccents[] = {
    {"Vice Violet", 0xA66BFFFF, 0xFF5FA8FF},
    {"Neon Pink", 0xFF3EA5FF, 0x2EE6FFFF},
    {"Ocean Cyan", 0x2EE6FFFF, 0xFF3EA5FF},
    {"Sunset Drive", 0xFF8A3DFF, 0xFF3E7EFF},
    {"Miami Mint", 0x3CF5BEFF, 0x2EE6FFFF},
    {"Christmas (Limited)", 0xFF3B4EFF, 0x34D67AFF},  // holiday edition: red-green banner, snow, candy-cane title bar
};

// Everything a theme file (Kerosene\themes\*.ini) can set. X(variable, default, key in the theme file).
// The built-in themes use these defaults; a custom theme starts from them and overrides what it lists.
#define KEROSENE_THEME_COLORS(X) \
    X(BannerTop, 0x2A1450FF, "banner_top") X(BannerBottom, 0x0F0A1CFF, "banner_bottom") \
    X(TitleBar, 0x0A0713F5, "title_bar") X(CrumbBar, 0x140E22F0, "breadcrumb") X(Panel, 0x0E0A17E0, "panel") \
    X(RowStripe, 0xFFFFFF07, "row_stripe") X(DescBg, 0x0A0712F0, "description") X(FooterBg, 0x07050DF5, "footer") \
    X(Track, 0xFFFFFF16, "scrollbar") X(Text, 0xE9E4F5FF, "text") X(TextSel, 0xFFFFFFFF, "text_selected") \
    X(TextDim, 0xA59CBDFF, "text_dim") X(TextMuted, 0x6E6585FF, "text_muted") X(Shadow, 0x000000B0, "text_shadow") \
    X(On, 0x3CF5BEFF, "toggle_on") X(Off, 0x857C99FF, "toggle_off") X(TrackOff, 0x2C2639FF, "toggle_track") \
    X(Exp, 0xFFB547FF, "badge_exp") X(NA, 0x7A7290FF, "badge_na") X(Border, 0x00000000, "border_color") \
    X(Sel, 0x00000000, "selection_color") X(Glow, 0x00000000, "glow_color")
#define KEROSENE_THEME_SIZES(X) \
    X(BannerH, 0.088f, "banner_height") X(TitleH, 0.036f, "title_height") X(CrumbH, 0.024f, "breadcrumb_height") \
    X(RowH, 0.0335f, "row_height") X(PadX, 0.012f, "padding") X(FooterRowH, 0.021f, "footer_row_height") \
    X(TextTitle, 0.022f, "text_title") X(TextRow, 0.0180f, "text_row") X(TextDesc, 0.0150f, "text_description") \
    X(TextSmall, 0.0135f, "text_small") X(TextFooter, 0.0125f, "text_footer") X(BorderPx, 0.f, "border_width") \
    X(GlowPx, 0.f, "glow_size")
namespace th {
#define X(v, d, k) uint32_t v = d;
KEROSENE_THEME_COLORS(X)
#undef X
#define X(v, d, k) float v = d;
KEROSENE_THEME_SIZES(X)
#undef X
int MaxVisible = 11;
constexpr float SliderBoxW = 0.076f, ListBoxW = 0.104f;
constexpr float TitleAspect = 1024.0f / 128.0f;   // Kerosene\titles\*.png canvas
// Segoe UI (ViceHook's overlay font): baseline 1.079 em below the box top, cap height 0.70 em.
constexpr float CapCentre = 0.74f;
constexpr float CharW = 0.56f;  // average advance of Segoe UI Semibold, em
}  // namespace th
}  // namespace

const char* const kAccentNames[] = {"Vice Violet", "Neon Pink", "Ocean Cyan", "Sunset Drive", "Miami Mint", "Christmas (Limited)"};
const int kAccentCount = 6;
const int kChristmasAccent = 5;

// ---- custom themes: Kerosene\themes\*.ini (see themes\README.txt) ----
namespace {
struct CustomTheme { std::string file, name; };  // file: "x.ini" in themes\, or "<addon id>/x.ini" in the addon's own themes folder
std::vector<CustomTheme> g_custom;
int g_applied = -1;                 // settings.accent the th:: values were last built for
std::string g_appliedFile;
FILETIME g_appliedTime{};
double g_nextWatch = 0;
uint32_t g_acc = 0, g_acc2 = 0;
struct ThemeLook {
    bool snow = false, candy = false, stripes = true, bannerLines = true, site = true, version = true,
         pageTitles = true, selBar = true;
    int logo = -1, banner = -1, background = -1, selection = -1, description = -1, footer = -1;
    float logoAspect = 1.f, logoScale = 1.f, bannerAlpha = 1.f, backgroundAlpha = 1.f, selectionAlpha = 1.f;
};
ThemeLook g_look;
std::map<std::string, int> g_texCache;
std::wstring themesDir() { return util::dataDir() + L"themes\\"; }
// Where a theme file (and the images next to it) lives.
std::wstring themeDirOf(const std::string& file) {
    const size_t s = file.find('/');
    return s == std::string::npos ? themesDir() : util::dataDir() + L"addons\\" + util::toWide(file.substr(0, s)) + L"\\themes\\";
}
std::wstring themePathOf(const std::string& file) {
    const size_t s = file.find('/');
    return themeDirOf(file) + util::toWide(s == std::string::npos ? file : file.substr(s + 1));
}
std::wstring g_imageDir;  // the applied theme's folder: its images are found there

bool parseColor(std::string v, uint32_t* out) {
    v = util::trim(v);
    if (v.empty()) return false;
    if (v[0] == '#') {
        v = v.substr(1);
        if (v.size() != 6 && v.size() != 8) return false;
        for (char c : v) if (!isxdigit(uint8_t(c))) return false;
        uint32_t x = uint32_t(strtoul(v.c_str(), nullptr, 16));
        *out = v.size() == 6 ? (x << 8 | 0xFF) : x;
        return true;
    }
    int c[4] = {0, 0, 0, 255}, n = 0;  // r, g, b[, a]
    for (const std::string& part : util::split(v, ','))
        if (n < 4) c[n++] = std::max(0, std::min(255, atoi(util::trim(part).c_str())));
    if (n < 3) return false;
    *out = uint32_t(c[0]) << 24 | uint32_t(c[1]) << 16 | uint32_t(c[2]) << 8 | uint32_t(c[3]);
    return true;
}
float pngAspect(const std::wstring& path) {
    unsigned char h[24] = {};
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return 0.f;
    fread(h, 1, sizeof(h), f);
    fclose(f);
    auto be = [&](int o) { return float(uint32_t(h[o]) << 24 | uint32_t(h[o + 1]) << 16 | uint32_t(h[o + 2]) << 8 | h[o + 3]); };
    return be(20) > 0.f ? be(16) / be(20) : 0.f;
}
int themeImage(const util::Ini& ini, const char* key, float* aspect = nullptr) {
    std::string v = util::trim(ini.get(key));
    if (v.empty()) return -1;
    std::wstring path = (g_imageDir.empty() ? themesDir() : g_imageDir) + util::toWide(v);
    if (aspect) *aspect = pngAspect(path);
    auto it = g_texCache.find(util::toUtf8(path));
    if (it != g_texCache.end()) return it->second;
    int t = util::fileExists(path) ? createTexture(util::toUtf8(path).c_str()) : -1;
    if (t < 0) util::log("theme: image %s not found or not a PNG", v.c_str());
    g_texCache[util::toUtf8(path)] = t;
    return t;
}
bool fileTime(const std::wstring& p, FILETIME* t) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return false;
    *t = d.ftLastWriteTime;
    return true;
}

// Build th:: and the accents for settings.accent: a built-in theme, or a file in themes\.
void applyTheme() {
    const int idx = settings.accent;
#define X(v, d, k) th::v = d;
    KEROSENE_THEME_COLORS(X)
    KEROSENE_THEME_SIZES(X)
#undef X
    th::MaxVisible = 11;
    g_look = ThemeLook{};
    g_appliedFile.clear();
    g_applied = idx;
    if (idx < kAccentCount) {
        const Accent& a = kAccents[std::max(0, idx)];
        g_acc = a.primary;
        g_acc2 = a.secondary;
        return;
    }
    if (idx - kAccentCount >= int(g_custom.size())) {  // the file went away
        settings.accent = g_applied = 0;
        g_acc = kAccents[0].primary;
        g_acc2 = kAccents[0].secondary;
        return;
    }
    const CustomTheme& ct = g_custom[size_t(idx - kAccentCount)];
    const std::wstring path = themePathOf(ct.file);
    g_imageDir = themeDirOf(ct.file);
    util::Ini ini;
    ini.load(path);
    g_appliedFile = ct.file;
    fileTime(path, &g_appliedTime);
    // base: a built-in theme to start from (its accents; Christmas also brings snow and the candy cane)
    int base = 0;
    const std::string b = util::lower(util::trim(ini.get("base")));
    for (int i = 0; i < kAccentCount; ++i)
        if (!b.empty() && util::lower(kAccents[i].name).find(b) == 0) base = i;
    g_acc = kAccents[base].primary;
    g_acc2 = kAccents[base].secondary;
    if (base == kChristmasAccent) {
        g_look.snow = g_look.candy = true;
        th::BannerTop = 0x7A1426FF;
        th::BannerBottom = 0x0D2617FF;
    }
    parseColor(ini.get("accent"), &g_acc);
    parseColor(ini.get("accent2"), &g_acc2);
#define X(v, d, k) parseColor(ini.get(k), &th::v);
    KEROSENE_THEME_COLORS(X)
#undef X
    const float textScale = std::max(0.5f, std::min(2.f, ini.getf("text_scale", 1.f)));
    const float sizeScale = std::max(0.5f, std::min(2.f, ini.getf("size_scale", 1.f)));
#define X(v, d, k) th::v = std::max(0.f, std::min(0.3f, ini.getf(k, th::v)));
    KEROSENE_THEME_SIZES(X)
#undef X
    for (float* t : {&th::TextTitle, &th::TextRow, &th::TextDesc, &th::TextSmall, &th::TextFooter}) *t *= textScale;
    for (float* t : {&th::BannerH, &th::TitleH, &th::CrumbH, &th::RowH, &th::FooterRowH}) *t *= sizeScale;
    th::MaxVisible = std::max(4, std::min(20, ini.geti("rows_visible", th::MaxVisible)));
    auto flag = [&](const char* k, bool* v) { *v = ini.geti(k, *v ? 1 : 0) != 0; };
    flag("snow", &g_look.snow);
    flag("candy_cane", &g_look.candy);
    flag("row_stripes", &g_look.stripes);
    flag("banner_lines", &g_look.bannerLines);
    flag("show_site", &g_look.site);
    flag("show_version", &g_look.version);
    flag("page_title_images", &g_look.pageTitles);
    flag("selection_bar", &g_look.selBar);
    g_look.logo = themeImage(ini, "logo_image", &g_look.logoAspect);
    g_look.banner = themeImage(ini, "banner_image");
    g_look.background = themeImage(ini, "background_image");
    g_look.selection = themeImage(ini, "selection_image");
    g_look.description = themeImage(ini, "description_image");
    g_look.footer = themeImage(ini, "footer_image");
    g_look.logoScale = std::max(0.2f, std::min(1.5f, ini.getf("logo_scale", 1.f)));
    g_look.bannerAlpha = std::max(0.f, std::min(1.f, ini.getf("banner_image_opacity", 1.f)));
    g_look.backgroundAlpha = std::max(0.f, std::min(1.f, ini.getf("background_image_opacity", 1.f)));
    g_look.selectionAlpha = std::max(0.f, std::min(1.f, ini.getf("selection_image_opacity", 1.f)));
    // Opening the menu re-reads the theme (reloadThemes): only a different file, or the same file saved again, is news.
    static std::string s_loggedFile;
    static FILETIME s_loggedTime{};
    if (s_loggedFile != ct.file || CompareFileTime(&s_loggedTime, &g_appliedTime) != 0) {
        s_loggedFile = ct.file;
        s_loggedTime = g_appliedTime;
        util::log("theme: %s (%s) applied", ct.name.c_str(), ct.file.c_str());
    }
}
void ensureTheme() {
    if (g_applied != settings.accent) applyTheme();
}
void watchTheme() {  // drawMenu only
    // Live editing: save the theme file and it's re-read within a second.
    const double now = util::now();
    if (g_appliedFile.empty() || now < g_nextWatch) return;
    g_nextWatch = now + 1.0;
    FILETIME t;
    if (fileTime(themePathOf(g_appliedFile), &t) && CompareFileTime(&t, &g_appliedTime) != 0) {
        g_texCache.clear();  // images may have changed too (the old textures stay with ViceHook)
        applyTheme();
    }
}
}  // namespace

std::vector<std::string> themeNames() {
    std::vector<std::string> v(kAccentNames, kAccentNames + kAccentCount);
    for (const CustomTheme& t : g_custom) v.push_back(t.name);
    return v;
}
int themeCount() { return kAccentCount + int(g_custom.size()); }
std::string themeFile(int idx) { return idx >= kAccentCount && idx < themeCount() ? g_custom[size_t(idx - kAccentCount)].file : ""; }
int themeByFile(const std::string& file) {
    for (size_t i = 0; i < g_custom.size(); ++i)
        if (util::lower(g_custom[i].file) == util::lower(file)) return kAccentCount + int(i);
    return -1;
}
static void refreshThemeLists(const std::vector<std::string>& names);
int reloadThemes() {
    const std::string keep = themeFile(settings.accent);
    std::vector<CustomTheme> found;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((themesDir() + L"*.ini").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            CustomTheme t;
            t.file = util::toUtf8(fd.cFileName);
            util::Ini ini;
            ini.load(themesDir() + fd.cFileName);
            t.name = util::trim(ini.get("name"));
            if (t.name.empty()) t.name = t.file.substr(0, t.file.size() - 4);
            found.push_back(t);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    // Themes of addons: "<addon name>: <name>", and never replacing a built-in or another theme.
    for (const auto& src : addons::themeSources()) {
        const std::wstring dir = util::dataDir() + L"addons\\" + util::toWide(src.first) + L"\\themes\\";
        WIN32_FIND_DATAW ad;
        HANDLE ah = FindFirstFileW((dir + L"*.ini").c_str(), &ad);
        if (ah == INVALID_HANDLE_VALUE) continue;
        int n = 0;
        do {
            if ((ad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || ++n > 50) continue;
            CustomTheme t;
            t.file = src.first + "/" + util::toUtf8(ad.cFileName);
            util::Ini ini;
            ini.load(dir + ad.cFileName);
            std::string nm = util::trim(ini.get("name"));
            if (nm.empty()) nm = util::toUtf8(ad.cFileName).substr(0, util::toUtf8(ad.cFileName).size() - 4);
            t.name = src.second + ": " + nm;
            found.push_back(t);
        } while (FindNextFileW(ah, &ad));
        FindClose(ah);
    }
    std::sort(found.begin(), found.end(), [](const CustomTheme& a, const CustomTheme& b) { return util::lower(a.name) < util::lower(b.name); });
    g_custom = found;
    // Keep the selected custom theme selected (its index can move); a deleted one falls back to Vice Violet.
    if (!keep.empty()) {
        const int i = themeByFile(keep);
        settings.accent = i >= 0 ? i : 0;
    }
    settings.accent = std::max(0, std::min(settings.accent, themeCount() - 1));
    g_applied = -1;  // re-read the selected file (images stay cached by path: no new textures)
    // The theme pickers (every list row bound to settings.accent) get the new names.
    refreshThemeLists(themeNames());
    return int(g_custom.size());
}
uint32_t accent() { ensureTheme(); return g_acc; }
uint32_t accent2() { ensureTheme(); return g_acc2; }

// ---------------------------------------------------------------------------------------------
//  Menu model
// ---------------------------------------------------------------------------------------------
namespace {
std::deque<Menu> g_menus;  // deque: references stay valid while menus are created during building
struct Frame { int menu; int sel; int top; };
std::vector<Frame> g_nav;
bool g_open = false, g_blockLinger = false;
float g_fade = 0.f, g_hl = 0.f;
bool g_snap = true;
int g_focusMenu = -1, g_focusSel = -1;
bool g_themesLoaded = false;
FILETIME g_themesDirTime{};

void notifyFocus() {
    if (!g_open || g_nav.empty()) return;
    const Frame& f = g_nav.back();
    if (f.menu == g_focusMenu && f.sel == g_focusSel) return;
    g_focusMenu = f.menu;
    g_focusSel = f.sel;
    Menu& m = get(f.menu);
    if (m.onFocus) m.onFocus(f.sel);
}

void notifyLeave(int menuId) {
    if (menuId < 0 || menuId >= int(g_menus.size())) return;
    Menu& m = get(menuId);
    if (m.onLeave) m.onLeave();
    if (g_focusMenu == menuId) {
        g_focusMenu = -1;
        g_focusSel = -1;
    }
}

void clampScroll(Frame& f, int n) {
    int vis = std::min(n, th::MaxVisible);
    if (n <= 0) { f.sel = f.top = 0; return; }
    f.sel = std::max(0, std::min(f.sel, n - 1));
    if (f.sel < f.top) f.top = f.sel;
    if (f.sel >= f.top + vis) f.top = f.sel - vis + 1;
    f.top = std::max(0, std::min(f.top, n - vis));
}
}  // namespace

int create(const char* title, const char* image) {
    g_menus.emplace_back();
    g_menus.back().title = title ? title : "";
    g_menus.back().image = image ? image : "";
    return int(g_menus.size() - 1);
}
Menu& get(int id) { return g_menus[size_t(id)]; }
static void refreshThemeLists(const std::vector<std::string>& names) {
    for (Menu& m : g_menus)
        for (Item& it : m.items)
            if (it.i == &settings.accent) it.opts = names;
}
int currentMenu() { return g_nav.empty() ? -1 : g_nav.back().menu; }

static Item& addItem(Menu& m, Type t, std::string label, std::string desc) {
    m.items.emplace_back();
    Item& it = m.items.back();
    it.type = t;
    it.label = i18n::tr(label);
    it.desc = i18n::tr(desc);
    return it;
}
Menu& Menu::action(std::string l, std::string d, std::function<void()> fn) {
    addItem(*this, Type::Action, std::move(l), std::move(d)).fn = std::move(fn);
    return *this;
}
Menu& Menu::toggle(std::string l, bool* v, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::Toggle, std::move(l), std::move(d));
    it.b = v; it.fn = std::move(c);
    return *this;
}
Menu& Menu::integer(std::string l, int* v, int mn, int mx, int step, const char* f, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::Int, std::move(l), std::move(d));
    it.i = v; it.imin = mn; it.imax = mx; it.istep = step; it.fmt = f; it.fn = std::move(c);
    return *this;
}
Menu& Menu::real(std::string l, float* v, float mn, float mx, float step, const char* f, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::Float, std::move(l), std::move(d));
    it.f = v; it.fmin = mn; it.fmax = mx; it.fstep = step; it.fmt = f; it.fn = std::move(c);
    return *this;
}
Menu& Menu::list(std::string l, int* idx, std::vector<std::string> o, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::List, std::move(l), std::move(d));
    it.i = idx; it.opts = std::move(o); it.fn = std::move(c);
    return *this;
}
Menu& Menu::link(std::string l, int target, std::string d, std::function<void()> before) {
    Item& it = addItem(*this, Type::Link, std::move(l), std::move(d));
    it.target = target; it.fn = std::move(before);
    return *this;
}
Menu& Menu::info(std::string l, std::string d, std::function<std::string()> v) {
    addItem(*this, Type::Info, std::move(l), std::move(d)).value = std::move(v);
    return *this;
}
Menu& Menu::exp() { if (!items.empty()) items.back().badge = Badge::Exp; return *this; }
Menu& Menu::na() { if (!items.empty()) items.back().badge = Badge::NA; return *this; }
Menu& Menu::val(std::function<std::string()> v) { if (!items.empty()) items.back().value = std::move(v); return *this; }
Menu& Menu::noWrap() { if (!items.empty()) items.back().wrap = false; return *this; }
Menu& Menu::onEnter(std::function<void()> fn) { if (!items.empty()) items.back().enter = std::move(fn); return *this; }
Menu& Menu::right(std::function<void()> fn, std::string hint) {
    if (!items.empty()) items.back().onRight = std::move(fn), items.back().rightHint = std::move(hint);
    return *this;
}

static void runRebuild(int id) {
    Menu& m = get(id);
    if (m.rebuild) {
        m.items.clear();
        m.rebuild(m);
    }
}

void push(int id) {
    if (id < 0 || id >= int(g_menus.size())) return;
    if (!g_nav.empty()) notifyLeave(g_nav.back().menu);
    runRebuild(id);
    g_nav.push_back({id, 0, 0});
    g_snap = true;
    g_focusMenu = -1;
    g_focusSel = -1;
}
void pop() {
    if (g_nav.size() > 1) {
        notifyLeave(g_nav.back().menu);
        g_nav.pop_back();
        runRebuild(g_nav.back().menu);
        clampScroll(g_nav.back(), int(get(g_nav.back().menu).items.size()));
        g_snap = true;
        g_focusMenu = -1;
        g_focusSel = -1;
    } else {
        close();
    }
}
void refresh() {
    if (g_nav.empty()) return;
    runRebuild(g_nav.back().menu);
    clampScroll(g_nav.back(), int(get(g_nav.back().menu).items.size()));
    g_focusMenu = -1;
    g_focusSel = -1;
}
void open() {
    if (g_nav.empty()) push(0);
    else refresh();
    g_open = true;
    g_focusMenu = -1;
    g_focusSel = -1;
    FILETIME t{};
    if (!g_themesLoaded || (fileTime(themesDir(), &t) && CompareFileTime(&t, &g_themesDirTime) != 0)) {
        reloadThemes();
        g_themesLoaded = true;
        g_themesDirTime = t;
    }
    g_snap = true;
}
void close() {
    if (!g_nav.empty()) notifyLeave(g_nav.back().menu);
    g_open = false;
    g_blockLinger = true;
}
bool isOpen() { return g_open; }
bool hidden() { return settings.cleanMode && !g_open; }

// ---------------------------------------------------------------------------------------------
//  Input
// ---------------------------------------------------------------------------------------------
namespace {
bool g_down[256];
int g_presses[256];       // presses since last frame (a tap shorter than a frame still counts)
bool g_pressedNow[256];   // this frame's view
bool g_usingPad = false;
DWORD g_pollPressAt[256] = {};      // when the direct pad poll counted a press (GetTickCount)
DWORD g_handlerPressAt[256] = {};   // when ViceHook's keyboard handler counted one

enum Btn { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_SELECT, B_BACK, B_TOGGLE, B_COUNT };
struct BtnState { bool down = false, pressed = false, fired = false; double downAt = 0, nextAt = 0; };
BtnState g_btn[B_COUNT];
constexpr double kRepeatDelay = 0.32, kRepeatRate = 0.075, kRepeatFast = 0.030, kFastAfter = 1.2;

bool isPadKey(int vk) { return vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT; }
}  // namespace

// ---- hotkeys ----------------------------------------------------------------------------------
namespace {
struct KeyName { int vk; const char* name; };
// Keys that can be hotkeys: none the menu navigates with (arrows, Enter, Backspace, numpad 0-8), none ViceHook
// uses (` console, Insert reload), no letters or digits the game is played with.
const KeyName kKeyNames[] = {
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F3, "F3"}, {VK_F4, "F4"}, {VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"},
    {VK_F8, "F8"}, {VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"}, {VK_HOME, "Home"},
    {VK_END, "End"}, {VK_PRIOR, "Page Up"}, {VK_NEXT, "Page Down"}, {VK_DELETE, "Delete"}, {VK_MULTIPLY, "Num *"},
    {VK_DIVIDE, "Num /"}, {VK_SUBTRACT, "Num -"}, {VK_ADD, "Num +"}, {VK_SCROLL, "Scroll Lock"}, {VK_PAUSE, "Pause"},
};
const char* const kHotkeyLabels[] = {"Open / Close Menu", "Clean Recording Mode", "Ghost Observer", "Noclip", "First Person"};
const char* const kHotkeyIni[] = {"menu_key", "clean_key", "ghost_key", "noclip_key", "first_person_key"};
const int kAutoVictory[] = {VK_F7, VK_F8, VK_F9, VK_F11, VK_F5};
const int kAutoDarner[] = {VK_F6, VK_F10, VK_F9, VK_F11, VK_F5};
// larp and its forks (0.10.2, PR #49 by Marek-Codex; issues #43 and #39). larp uses F6 (lets the mouse go, in its
// mouse-and-keyboard mode), F7 (its first-person view, since 4.3), F9 (its performance panel) and F10 (its settings
// menu); GIMZZY's build F2 (lets the mouse go). Read in larp-amd's source, 2026-12-06 (crates/larp-hle/src/modules/
// gameinput.rs, gameinput/mnk.rs; issue #5). larpcity/larp added F5 (force on-foot: W and S stop being the throttle and
// brake, commit eca5641) and F8 (vehicle camera auto-center, 4494143) in gameinput/mouse.rs on 2026-12-06, and its
// forks (LarpCity, MiniXS, Vodka, bandaid) have them too: Kerosene's menu on F5 flipped force on-foot with every
// opening, so W and S stopped driving after an odd number (#43, #39). So under larp the menu is F4, clean recording F3,
// Ghost Observer F1, and F5 and F8 are larp's. Applies to larp, GIMZZY's build, larp-amd, LarpCity and bandaid.
const int kAutoLarp[] = {VK_F4, VK_F3, VK_F1, VK_F11, VK_F12};
// Nerr (larp one folder down, runtime\bin\larp.exe beside "Nerr Launcher.exe") keeps F1 to F4 (settings, FPS advisor,
// performance and pipeline panels), F7 (Menyoo) and F9 (the mouse) itself, so larp's F4 / F3 / F1 can't be its keys:
// the menu stays on F5 there (tested on Nerr 4.0 r5 in 0.10.1; its larp has no force on-foot key: no such text in its
// larp.exe, 2026-12-10), clean recording F8, Ghost Observer Home.
const int kAutoNerr[] = {VK_F5, VK_F8, VK_HOME, VK_F11, VK_F12};
// MiniXS (Androtim/MiniXS, read 2026-12-10: crates/larp-hle/src/modules/gameinput.rs, gameinput/mouse.rs) uses F1 and
// F10 (its menu), F3 (its performance panel), F5 (force on-foot), F6 (mouse capture), F7 (first person), F8 (vehicle
// camera auto-center) and F12 (screenshots); F9 it leaves to PresentMon.
const int kAutoMiniXS[] = {VK_F4, VK_F2, VK_HOME, VK_F11, VK_END};
// Vodka (skuza's fork of larp) uses F5 (force on-foot), F6 (cursor lock), F7 (first person), F8 (vehicle camera
// auto-center), F9 (performance HUD) and F10 (settings menu), plus [ and ] for aim sensitivity and Alt+Enter. Read in
// Vodka's source, 2026-12-09 (crates/larp-hle/src/modules/gameinput.rs, gameinput/mnk.rs, settings/menu.rs).
// Its default bindings.ini has no F1-F4, F11 or F12.
const int kAutoVodka[] = {VK_F4, VK_F3, VK_F2, VK_F11, VK_F12};
// Where an automatic hotkey goes when its key is taken (by a key you picked for another hotkey): the first free one.
const int kSpare[] = {VK_F5, VK_F4, VK_F12, VK_F11, VK_F8, VK_F3, VK_F6, VK_F9, VK_F7, VK_F10, VK_F1, VK_F2,
                      VK_HOME, VK_END, VK_PRIOR, VK_NEXT, VK_DELETE, VK_PAUSE, VK_SCROLL};

std::function<void(int)> g_captureDone;
bool g_capturing = false;
int g_captured = -1;        // set by the keyboard handler, handed to g_captureDone on the UI fiber
double g_captureSince = 0;
int g_swallowUp = 0;        // the captured key: its release is not a press for the menu
}  // namespace

// The program the game runs in: its file name (no folder), and the folder it is in (ending in a slash).
static void programPath(std::wstring& folder, std::wstring& name) {
    std::wstring path(32768, L'\0');  // long paths too: a cut-off path would name the wrong program
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (length == 0 || length >= path.size()) return;
    path.resize(length);
    const size_t slash = path.find_last_of(L"\\/");
    folder = slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
    name = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
}
// MiniXS: a fork of larp (MiniXS.exe, beside the game's own files; its mods in %LOCALAPPDATA%\larp\mods). Its
// settings are larp's (LARP_* variables, F7 its first-person view, F10 its menu) plus F1 for the same menu and F3 for
// its performance panel (read in its settings.ini, 2026-12-10).
bool underMiniXS() {
    static const bool detected = [] {
        std::wstring folder, name;
        programPath(folder, name);
        return _wcsnicmp(name.c_str(), L"minixs", 6) == 0;
    }();
    return detected;
}
// bandaid (dasidk/bandaid): a fork of larp built from source, bandaid.exe in its target\release folder. Its keys are
// larp's (LARP_* switches, F10 its settings menu and the mouse release, F9 its performance panel, F7 its optional
// first-person view; read in its README, 2026-12-10).
static bool underBandaid() {
    static const bool detected = [] {
        std::wstring folder, name;
        programPath(folder, name);
        return _wcsnicmp(name.c_str(), L"bandaid", 7) == 0;
    }();
    return detected;
}
// Nerr: larp.exe in Nerr-Windows-x64\runtime\bin, with "Nerr Launcher.exe" two folders up.
static bool underNerr() {
    static const bool detected = [] {
        std::wstring folder, name;
        programPath(folder, name);
        if (folder.empty() || _wcsnicmp(name.c_str(), L"larp", 4) != 0) return false;
        const DWORD a = GetFileAttributesW((folder + L"..\\..\\Nerr Launcher.exe").c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }();
    return detected;
}
// The layer, by the name of the program the game runs in: vodka*.exe (Vodka), darner*.exe, larp*.exe (listed as
// CNF), minixs*.exe (MiniXS) and bandaid*.exe (bandaid; both forks of larp: larp's keys), else VIctory. Vodka is a fork of larp, and its releases
// before the rename shipped the runtime as larp.exe: a larp*.exe with vodka-launcher.exe beside it is Vodka (it has
// Vodka's keys, not larp's).
Layer layer() {
    static const Layer detected = [] {
        std::wstring folder, nameBuf;
        programPath(folder, nameBuf);
        if (nameBuf.empty()) return Layer::Victory;
        const wchar_t* name = nameBuf.c_str();
        if (_wcsnicmp(name, L"vodka", 5) == 0) return Layer::Vodka;
        if (_wcsnicmp(name, L"darner", 6) == 0) return Layer::Darner;
        if (_wcsnicmp(name, L"minixs", 6) == 0) return Layer::Larp;
        if (_wcsnicmp(name, L"bandaid", 7) == 0) return Layer::Larp;
        if (_wcsnicmp(name, L"larp", 4) == 0) {
            const DWORD a = GetFileAttributesW((folder + L"vodka-launcher.exe").c_str());
            return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) ? Layer::Vodka : Layer::Larp;
        }
        return Layer::Victory;
    }();
    return detected;
}
bool underDarner() { return layer() == Layer::Darner; }
const char* layerName() {
    switch (layer()) {
        case Layer::Darner: return "darner";
        case Layer::Larp: return underMiniXS() ? "MiniXS (larp)" : underBandaid() ? "bandaid (larp)" : underNerr() ? "Nerr (larp)" : "larp (CNF)";
        case Layer::Vodka: return "Vodka";
        default: return "VIctory";
    }
}
std::string keyName(int vk) {
    for (const KeyName& k : kKeyNames) if (k.vk == vk) return k.name;
    return "";
}
int keyFromName(const std::string& name) {
    const std::string n = util::lower(util::trim(name));
    if (n.size() > 2 && n[0] == '0' && n[1] == 'x') {
        const int vk = int(strtol(n.c_str(), nullptr, 16));
        return keyName(vk).empty() ? 0 : vk;
    }
    for (const KeyName& k : kKeyNames) if (util::lower(k.name) == n) return k.vk;
    return 0;
}
bool reservedKey(int vk, std::string* who) {
    if (layer() == Layer::Vodka && vk >= VK_F5 && vk <= VK_F10) {
        static const char* const actions[] = {
            "Vodka's Force On-Foot toggle", "Vodka's cursor lock", "Vodka's first-person view",
            "Vodka's vehicle camera auto-center", "Vodka's performance HUD", "Vodka's settings menu",
        };
        if (who) *who = actions[vk - VK_F5];
        return true;
    }
    if (underDarner() && (vk == VK_F1 || vk == VK_F2 || vk == VK_F3 || vk == VK_F7 || vk == VK_F8)) {
        if (who) *who = vk == VK_F1 ? "darner's settings menu" : vk == VK_F2 ? "darner's what-limits-fps line"
                      : vk == VK_F3 ? "darner's stats panel" : vk == VK_F7 ? "darner's hard GPU flush" : "darner's soft GPU flush";
        return true;
    }
    if (layer() == Layer::Larp) {
        struct Taken { int vk; const char* who; };
        static const Taken kLarp[] = {
            {VK_F2, "the mouse release in GIMZZY's larp"}, {VK_F5, "larp's force on-foot toggle"},
            {VK_F6, "larp's mouse release"}, {VK_F7, "larp's first-person view"},
            {VK_F8, "larp's vehicle camera auto-center"}, {VK_F9, "larp's performance panel"},
            {VK_F10, "larp's settings menu"}, {0, nullptr}};
        static const Taken kNerr[] = {
            {VK_F1, "Nerr's settings"}, {VK_F2, "Nerr's FPS advisor"}, {VK_F3, "Nerr's performance panel"},
            {VK_F4, "Nerr's pipeline panel"}, {VK_F6, "larp's mouse release"}, {VK_F7, "Nerr's Menyoo"},
            {VK_F9, "Nerr's mouse release"}, {VK_F10, "larp's settings menu"}, {0, nullptr}};
        static const Taken kMiniXS[] = {
            {VK_F1, "MiniXS's settings menu"}, {VK_F3, "MiniXS's performance panel"},
            {VK_F5, "MiniXS's force on-foot toggle"}, {VK_F6, "MiniXS's mouse capture"},
            {VK_F7, "MiniXS's first-person view"}, {VK_F8, "MiniXS's vehicle camera auto-center"},
            {VK_F10, "MiniXS's settings menu"}, {VK_F12, "MiniXS's screenshot"}, {0, nullptr}};
        const Taken* t = underMiniXS() ? kMiniXS : underNerr() ? kNerr : kLarp;
        for (; t->vk; ++t)
            if (t->vk == vk) {
                if (who) *who = t->who;
                return true;
            }
    }
    return false;
}
// A key you picked that Kerosene keeps: one it can use, and not one the emulator has (it would do both).
static bool pickedKey(int vk) { return vk && !keyName(vk).empty() && !reservedKey(vk, nullptr); }
int autoHotkey(Hotkey h) {
    switch (layer()) {
        case Layer::Darner: return kAutoDarner[int(h)];
        case Layer::Larp: return (underMiniXS() ? kAutoMiniXS : underNerr() ? kAutoNerr : kAutoLarp)[int(h)];
        case Layer::Vodka: return kAutoVodka[int(h)];
        default: return kAutoVictory[int(h)];
    }
}
// The key in effect: the one you picked, else this emulator's automatic one, else (when a key you picked for
// another hotkey, or an automatic one before it, has that) the first spare nobody has. Two hotkeys never share a key.
int hotkey(Hotkey h) {
    const int i = int(h);
    if (pickedKey(settings.keys[i])) return settings.keys[i];
    int used[int(Hotkey::Count)] = {}, n = 0;
    for (int j = 0; j < int(Hotkey::Count); ++j)
        if (j != i && pickedKey(settings.keys[j])) used[n++] = settings.keys[j];
    for (int j = 0; j < i; ++j)
        if (!pickedKey(settings.keys[j])) used[n++] = hotkey(Hotkey(j));
    const auto free = [&](int vk) {
        for (int k = 0; k < n; ++k) if (used[k] == vk) return false;
        return !reservedKey(vk, nullptr);
    };
    const int a = autoHotkey(h);
    if (free(a)) return a;
    for (int vk : kSpare) if (free(vk)) return vk;
    return a;
}
const char* hotkeyLabel(Hotkey h) { return kHotkeyLabels[int(h)]; }
const char* hotkeyIniKey(Hotkey h) { return kHotkeyIni[int(h)]; }
void captureKey(std::function<void(int)> done) {
    g_captureDone = std::move(done);
    g_captured = -1;
    g_captureSince = util::now();
    g_capturing = true;
}
bool capturingKey() { return g_capturing; }

// Keyboard handler (script thread). While a key is being captured, key presses go to the capture, not the menu.
void onKeyboard(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDown, BOOL isUp) {
    if (key >= 256) return;
    if (g_capturing && !isUp) {
        if (wasDown || isPadKey(int(key))) return;  // auto-repeat (the Enter that started it), pad buttons
        if (key == VK_ESCAPE) g_captured = 0;
        else if (!keyName(int(key)).empty()) g_captured = int(key), g_swallowUp = int(key);
        return;  // a key that can't be a hotkey: keep waiting, and don't let it move the menu
    }
    if (isUp && int(key) == g_swallowUp) {
        g_swallowUp = 0;
        g_down[key] = false;
        return;
    }
    g_down[key] = !isUp;
    if (!isUp) {
        if (isPadKey(int(key))) {
            const DWORD t = GetTickCount();
            if (t - g_pollPressAt[key] < 300) return;  // the poll already counted this press
            g_handlerPressAt[key] = t;
        }
        ++g_presses[key];
        g_usingPad = isPadKey(int(key));
    }
}

// UI fiber, each frame: finish a capture.
static void captureTick(double now) {
    if (!g_capturing) return;
    int got = g_captured;
    if (got < 0 && now - g_captureSince > 10.0) got = 0;  // nothing pressed: give up
    if (got < 0) return;
    g_capturing = false;
    g_captured = -1;
    auto done = std::move(g_captureDone);
    g_captureDone = nullptr;
    if (done) done(got);
}

bool keyDown(int vk) { return vk > 0 && vk < 256 && g_down[vk]; }
bool keyPressed(int vk) { return vk > 0 && vk < 256 && g_pressedNow[vk]; }

// The pad, read directly every frame as well (0.9.2). ViceHook only passes pad buttons to the keyboard handler while
// the window it picked as the game's has focus; under some larp builds in full screen that check fails (reported:
// the pad wouldn't open the menu), so the buttons the menu uses are also taken from getPadState / XInput here.
// Both routes set the same keys, so a press seen by both is still one press. Only while a window of this process
// is in front, so a pad never works the menu from behind another program.
static bool gameInFront() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return fg && pid == GetCurrentProcessId();
}

static void pollPad() {
    static const struct { WORD bit; int vk; } kMap[] = {
        {0x0001, VK_GAMEPAD_DPAD_UP}, {0x0002, VK_GAMEPAD_DPAD_DOWN}, {0x0004, VK_GAMEPAD_DPAD_LEFT},
        {0x0008, VK_GAMEPAD_DPAD_RIGHT}, {0x0200, VK_GAMEPAD_RIGHT_SHOULDER}, {0x1000, VK_GAMEPAD_A},
        {0x2000, VK_GAMEPAD_B},
    };
    static WORD s_last = 0;
    util::Pad pad{};
    const WORD now = (util::padState(&pad) && gameInFront() && !g_capturing) ? pad.buttons : 0;
    for (const auto& m : kMap) {
        const bool was = (s_last & m.bit) != 0, is = (now & m.bit) != 0;
        if (is && !was) {
            g_down[m.vk] = true;
            const DWORD t = GetTickCount();
            if (t - g_handlerPressAt[m.vk] >= 300) {  // not already counted by the handler: one press, one step
                ++g_presses[m.vk];
                g_usingPad = true;
                g_pollPressAt[m.vk] = t;
            }
        } else if (!is && was) g_down[m.vk] = false;
    }
    s_last = now;
}

// Full-screen check (0.9.2). ViceHook draws the menu in its own see-through window ("ViceHookOverlay") laid over the
// game window. Before the ViceHook build shipped with 0.10.0 it picked that window once at start and showed the menu
// only while it was in front, so under larp's full screen (a borderless window) the menu could stay hidden; the new
// build covers whichever game window is in front and logs it ("overlay: ..." lines). If the menu is open, the game is
// in front, and the overlay still isn't showing, say why in the log (once per open): which window was in front,
// whether it fills the screen, and which window the overlay covers.
static void overlayWatch(double now, bool open) {
    static double s_hiddenSince = 0, s_nextCheck = 0;
    static bool s_logged = false;
    static HWND s_cachedOverlay = nullptr;
    if (!open) { s_hiddenSince = 0; s_logged = false; return; }
    if (now < s_nextCheck) return;
    s_nextCheck = now + 0.5;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (!fg || pid != GetCurrentProcessId()) { s_hiddenSince = 0; return; }
    if (!s_cachedOverlay || !IsWindow(s_cachedOverlay)) {
        s_cachedOverlay = nullptr;
        struct Find { HWND hwnd; } f{nullptr};
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            DWORD wp = 0;
            GetWindowThreadProcessId(h, &wp);
            wchar_t cls[32] = {};
            if (wp == GetCurrentProcessId() && GetClassNameW(h, cls, 32) && wcscmp(cls, L"ViceHookOverlay") == 0) {
                reinterpret_cast<Find*>(p)->hwnd = h;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&f));
        s_cachedOverlay = f.hwnd;
    }
    if (s_cachedOverlay && IsWindowVisible(s_cachedOverlay)) { s_hiddenSince = 0; return; }
    if (!s_hiddenSince) s_hiddenSince = now;
    if (s_logged || now - s_hiddenSince < 2.0) return;
    s_logged = true;
    RECT wr{}, mr{};
    GetWindowRect(fg, &wr);
    MONITORINFO mi{sizeof mi};
    if (GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)) mr = mi.rcMonitor;
    wchar_t cls[64] = {};
    GetClassNameW(fg, cls, 64);
    const bool fills = wr.left <= mr.left && wr.top <= mr.top && wr.right >= mr.right && wr.bottom >= mr.bottom;
    HWND owner = s_cachedOverlay ? GetWindow(s_cachedOverlay, GW_OWNER) : nullptr;
    util::log("menu open but ViceHook's overlay isn't showing: game window %p (class %ls, %ldx%ld%s, style 0x%08lX), "
              "overlay %s, drawn over window %p%s. Use the ViceHook.dll from the latest Kerosene download (its log has "
              "an \"overlay: ready\" line); with it, the overlay: lines above say why the menu is hidden.",
              (void*)fg, cls, wr.right - wr.left, wr.bottom - wr.top, fills ? ", fills the screen" : "",
              (unsigned long)GetWindowLongW(fg, GWL_STYLE), s_cachedOverlay ? "exists" : "not created", (void*)owner,
              owner && owner != fg ? " (not the window in front: ViceHook picked another window)" : "");
}

static void updateInput(double now) {
    overlayWatch(now, isOpen());
    pollPad();
    for (int k = 0; k < 256; ++k) {
        g_pressedNow[k] = g_presses[k] > 0;
        g_presses[k] = 0;
    }
    const bool rb = g_down[VK_GAMEPAD_RIGHT_SHOULDER];
    auto raw = [&](int b) -> std::pair<bool, bool> {  // {held, pressed this frame}
        auto any = [&](std::initializer_list<int> vks) {
            bool h = false, p = false;
            for (int vk : vks) { h = h || g_down[vk]; p = p || g_pressedNow[vk]; }
            return std::make_pair(h, p);
        };
        switch (b) {
        case B_UP:     return any({VK_UP, VK_NUMPAD8, VK_GAMEPAD_DPAD_UP});
        case B_DOWN:   return any({VK_DOWN, VK_NUMPAD2, VK_GAMEPAD_DPAD_DOWN});
        case B_LEFT: {
            auto r = any({VK_LEFT, VK_NUMPAD4});
            if (!rb) { r.first = r.first || g_down[VK_GAMEPAD_DPAD_LEFT]; r.second = r.second || g_pressedNow[VK_GAMEPAD_DPAD_LEFT]; }
            return r;
        }
        case B_RIGHT:  return any({VK_RIGHT, VK_NUMPAD6, VK_GAMEPAD_DPAD_RIGHT});
        case B_SELECT: return any({VK_RETURN, VK_NUMPAD5, VK_GAMEPAD_A});
        case B_BACK:   return any({VK_BACK, VK_NUMPAD0, VK_GAMEPAD_B});
        case B_TOGGLE: {
            // The menu hotkey, or RB + d-pad LEFT on a pad (ViceMenu already uses RB + d-pad right).
            bool pad = rb && g_down[VK_GAMEPAD_DPAD_LEFT];
            bool padP = rb && g_pressedNow[VK_GAMEPAD_DPAD_LEFT];
            const int key = hotkey(Hotkey::Menu);
            return {g_down[key] || pad, g_pressedNow[key] || padP};
        }
        }
        return {false, false};
    };
    const double repDelay = settings.navSpeed == 2 ? 0.14 : settings.navSpeed == 1 ? 0.22 : kRepeatDelay;
    const double repRate = settings.navSpeed == 2 ? 0.032 : settings.navSpeed == 1 ? 0.050 : kRepeatRate;
    const double repFast = settings.navSpeed == 2 ? 0.014 : settings.navSpeed == 1 ? 0.020 : kRepeatFast;
    for (int b = 0; b < B_COUNT; ++b) {
        auto [held, pressed] = raw(b);
        BtnState& s = g_btn[b];
        s.pressed = pressed;
        s.fired = false;
        if (pressed) {
            s.downAt = now;
            s.nextAt = now + repDelay;
            s.fired = true;
        } else if (held && s.down && now >= s.nextAt) {
            s.nextAt = now + ((now - s.downAt) > kFastAfter ? repFast : repRate);
            s.fired = true;  // one step per frame at most: holding never skips a row
        }
        s.down = held;
    }
}

static bool anyMenuKeyHeld() {
    for (const BtnState& s : g_btn)
        if (s.down) return true;
    return false;
}

// ---------------------------------------------------------------------------------------------
//  Text entry
// ---------------------------------------------------------------------------------------------
namespace {
struct TextEntry {
    bool active = false;
    std::string prompt, value;
    std::function<void(const std::string&)> done;
} g_text;

char charFor(int vk, bool shift) {
    if (vk >= 'A' && vk <= 'Z') return shift ? char(vk) : char(vk + 32);
    if (vk >= '0' && vk <= '9' && !shift) return char(vk);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return char('0' + vk - VK_NUMPAD0);
    switch (vk) {
    case VK_SPACE: return ' ';
    case VK_OEM_MINUS: return shift ? '_' : '-';
    case VK_SUBTRACT: return '-';
    case VK_OEM_PERIOD: case VK_DECIMAL: return '.';
    case VK_OEM_COMMA: return ',';
    case '1': return '!';
    case '9': return '(';
    case '0': return ')';
    case '3': return '#';
    }
    return 0;
}

void textInputFrame() {
    if (!g_text.active) return;
    const bool shift = g_down[VK_SHIFT] || g_down[VK_LSHIFT] || g_down[VK_RSHIFT];
    for (int vk = 1; vk < 256; ++vk) {
        if (!g_pressedNow[vk]) continue;
        if (vk == VK_RETURN || vk == VK_GAMEPAD_A) {
            g_text.active = false;
            std::string v = util::trim(g_text.value);
            auto cb = std::move(g_text.done);
            if (cb) cb(v);
            return;
        }
        if (vk == VK_ESCAPE || vk == VK_GAMEPAD_B) {
            g_text.active = false;
            return;
        }
        if (vk == VK_BACK) {
            if (!g_text.value.empty()) g_text.value.pop_back();
            continue;
        }
        char c = charFor(vk, shift);
        if (c && g_text.value.size() < 40) g_text.value += c;
    }
}
}  // namespace

void textInput(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done) {
    g_text.active = true;
    g_text.prompt = i18n::tr(prompt);
    g_text.value = initial;
    g_text.done = std::move(done);
}
bool textInputActive() { return g_text.active; }

// ---------------------------------------------------------------------------------------------
//  Drawing primitives
// ---------------------------------------------------------------------------------------------
namespace {
float g_winW = 1920.f, g_winH = 1080.f, g_alpha = 1.f;

void updateWindowMetrics() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (!fg || pid != GetCurrentProcessId()) return;
    RECT rc;
    if (GetClientRect(fg, &rc)) {
        float w = float(rc.right - rc.left), h = float(rc.bottom - rc.top);
        if (w > 64.f && h > 64.f) { g_winW = w; g_winH = h; }
    }
}
uint32_t Faded(uint32_t c) {
    uint32_t a = uint32_t(float(c & 0xFFu) * g_alpha + 0.5f);
    return (c & 0xFFFFFF00u) | std::min(a, 255u);
}
float SnapX(float x) { return std::round(x * g_winW) / g_winW; }
float SnapY(float y) { return std::round(y * g_winH) / g_winH; }
}  // namespace

float PX(float px) { return px / g_winW; }
float PY(float py) { return py / g_winH; }
float winAspect() { return g_winW / g_winH; }

void rect(float x, float y, float w, float h, uint32_t c) {
    c = Faded(c);
    if ((c & 0xFFu) == 0) return;
    float x0 = SnapX(x), y0 = SnapY(y), x1 = SnapX(x + w), y1 = SnapY(y + h);
    if (x1 <= x0) x1 = x0 + PX(1);
    if (y1 <= y0) y1 = y0 + PY(1);
    drawRect(x0, y0, x1 - x0, y1 - y0, c);
}

void text(const std::string& s, float x, float cy, float size, uint32_t c, int align) {
    c = Faded(c);
    if ((c & 0xFFu) == 0 || s.empty()) return;
    drawText(s.c_str(), x, cy - size * (th::CapCentre - settings.textNudge), size, c, align);
}

namespace {
// Pricedown only has Latin glyphs.  UTF-8 text is rendered by ViceHook's normal
// font instead, so translated headings remain visible when a non-English locale
// is selected (and this also handles future locales without special casing them).
bool hasNonAscii(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return true;
    return false;
}

void textShadow(const std::string& s, float x, float cy, float size, uint32_t c, int align) {
    text(s, x + PX(1), cy + PY(1), size, th::Shadow, align);
    text(s, x, cy, size, c, align);
}
// Bands a gradient needs: one per ~3 levels of the largest channel change (a flat colour is one rect).
int gradSteps(uint32_t a, uint32_t b, int px, int cap) {
    int d = 0;
    for (int sh = 0; sh < 32; sh += 8) d = std::max(d, std::abs(int((a >> sh) & 0xFF) - int((b >> sh) & 0xFF)));
    return std::max(1, std::min({px, cap, (d + 2) / 3}));
}
void vgrad(float x, float y, float w, float h, uint32_t top, uint32_t bot) {
    int p0 = int(std::round(y * g_winH)), p1 = int(std::round((y + h) * g_winH));
    int rows = std::max(1, p1 - p0), steps = gradSteps(top, bot, rows, 32);
    for (int i = 0; i < steps; ++i) {
        int a = p0 + rows * i / steps, b = p0 + rows * (i + 1) / steps;
        rect(x, a / g_winH, w, (b - a) / g_winH, LerpColor(top, bot, (i + 0.5f) / steps));
    }
}
void hgrad(float x, float y, float w, float h, uint32_t l, uint32_t r) {
    int p0 = int(std::round(x * g_winW)), p1 = int(std::round((x + w) * g_winW));
    int cols = std::max(1, p1 - p0), steps = gradSteps(l, r, cols, 40);
    for (int i = 0; i < steps; ++i) {
        int a = p0 + cols * i / steps, b = p0 + cols * (i + 1) / steps;
        rect(a / g_winW, y, (b - a) / g_winW, h, LerpColor(l, r, (i + 0.5f) / steps));
    }
}
float utf8Units(const std::string& s) {
    float units = 0.f;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = c;
        size_t n = 1;
        if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) { cp = (c & 0x1F) << 6 | (static_cast<unsigned char>(s[i + 1]) & 0x3F); n = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = (c & 0x0F) << 12 | (static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6 |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F); n = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = (c & 0x07) << 18 | (static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12 |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6 | (static_cast<unsigned char>(s[i + 3]) & 0x3F); n = 4;
        }
        units += (cp >= 0x1100 && (cp <= 0x115F || cp >= 0x2E80)) ? 2.f : 1.f;
        i += n;
    }
    return units;
}
float estW(const std::string& s, float size) { return utf8Units(s) * size * th::CharW * (g_winH / g_winW); }
std::string fit(const std::string& s, float maxW, float size) {
    if (estW(s, size) <= maxW) return s;
    const float unit = size * th::CharW * (g_winH / g_winW);
    const float room = std::max(0.f, maxW - unit * 3.f);
    float used = 0.f;
    size_t end = 0;
    while (end < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[end]);
        const size_t n = (c & 0x80) == 0 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        const std::string one = s.substr(end, std::min(n, s.size() - end));
        const float w = unit * utf8Units(one);
        if (used + w > room) break;
        used += w;
        end += n;
    }
    return end ? s.substr(0, end) + "..." : std::string("...");
}
// Breaks at spaces, and between the characters of wide (CJK) text, which has no spaces; a run of narrow text too
// long for a line on its own (a long word, a path) is cut by character instead of ending in "...".
std::vector<std::string> wrap(const std::string& s, float maxW, float size, size_t maxLines) {
    std::vector<std::string> lines;
    std::string cur;
    bool overflow = false;
    auto u8len = [](unsigned char c) -> size_t { return (c & 0x80) == 0 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4; };
    // One piece onto the current line, or a new line; false once maxLines are full (the rest is dropped).
    auto place = [&](const std::string& piece, bool space) {
        if (overflow) return false;
        const std::string trial = cur.empty() ? piece : cur + (space ? " " : "") + piece;
        if (cur.empty() || estW(trial, size) <= maxW) { cur = trial; return true; }
        lines.push_back(cur);
        cur = piece;
        if (lines.size() == maxLines) overflow = true;
        return !overflow;
    };
    auto placeRun = [&](const std::string& run, bool space) {  // narrow text: whole if it fits a line, else by character
        if (estW(run, size) <= maxW) return place(run, space);
        for (size_t i = 0; i < run.size();) {
            const size_t n = std::min(u8len(static_cast<unsigned char>(run[i])), run.size() - i);
            if (!place(run.substr(i, n), space && i == 0)) return false;
            i += n;
        }
        return true;
    };
    for (const std::string& w : util::split(s, ' ')) {
        if (w.empty()) continue;
        bool space = true;  // a space before this word's first piece
        std::string run;
        for (size_t i = 0; i < w.size() && !overflow;) {
            const size_t n = std::min(u8len(static_cast<unsigned char>(w[i])), w.size() - i);
            const std::string ch = w.substr(i, n);
            i += n;
            if (utf8Units(ch) < 2.f) { run += ch; continue; }
            if (!run.empty()) { placeRun(run, space); space = false; run.clear(); }
            place(ch, space);
            space = false;
        }
        if (!run.empty()) placeRun(run, space);
        if (overflow) break;
    }
    if (!overflow && !cur.empty()) lines.push_back(cur);
    if (overflow && !lines.empty()) lines.back() = fit(lines.back() + " ...", maxW, size);
    for (auto& l : lines) l = fit(l, maxW, size);
    return lines;
}

// ---- textures ----
int loadTexture(const std::string& rel) {
    std::wstring w = util::dataDir() + util::toWide(rel);
    if (util::fileExists(w)) {
        int t = createTexture(util::toUtf8(w).c_str());
        if (t >= 0) return t;
    }
    return -1;
}
int g_logo = -2;
float g_logoAspect = 1.f;
int logoTex() {
    if (g_logo == -2) {
        g_logo = loadTexture("banner.png");
        unsigned char hdr[24] = {};
        if (FILE* f = _wfopen((util::dataDir() + L"banner.png").c_str(), L"rb")) {
            fread(hdr, 1, sizeof(hdr), f);
            fclose(f);
        }
        auto be32 = [&](int o) { return float(uint32_t(hdr[o]) << 24 | uint32_t(hdr[o + 1]) << 16 | uint32_t(hdr[o + 2]) << 8 | hdr[o + 3]); };
        const float pw = be32(16), ph = be32(20);  // PNG IHDR
        if (pw > 0.f && ph > 0.f) g_logoAspect = pw / ph;
        else g_logo = -1;
        util::log(g_logo >= 0 ? "banner.png loaded" : "Kerosene\\banner.png not found: drawing the wordmark");
    }
    return g_logo;
}
int titleTex(Menu& m) {
    if (m.tex == -2) m.tex = m.image.empty() ? -1 : loadTexture("titles\\" + m.image + ".png");
    return m.tex;
}

// ---- Pricedown headings: one PNG per character from Kerosene\pricedown (tools\make_pricedown_glyphs.py) ----
namespace pd {
enum Set { White, Gold };
struct Glyph { float adv = 0.f, width = 0.f; int tex[2] = {-2, -2}; };
Glyph g_glyphs[128];
std::map<int, float> g_kern;  // (a << 8 | b) -> adjust
float g_cap = 1.f, g_pad = 0.f, g_height = 1.f, g_baseline = 0.f;
int g_state = 0;  // 0 not loaded, 1 ready, -1 missing

int glyphTex(int code, Set set) {
    Glyph& g = g_glyphs[code];
    if (g.tex[set] == -2)
        g.tex[set] = loadTexture(util::fmt("pricedown\\%c_%03d.png", set ? 'g' : 'w', code));
    return g.tex[set];
}

bool ready() {
    if (!settings.pricedown) return false;
    if (g_state) return g_state > 0;
    g_state = -1;
    std::string text;  // util::readLines, not ifstream(wstring): that constructor is MSVC-only and breaks the simulator
    for (const std::string& l : util::readLines(util::dataDir() + L"pricedown\\metrics.txt")) text += l + "\n";
    std::istringstream in(text);
    std::string kind;
    int glyphs = 0;
    while (in >> kind) {
        if (kind == "font") {
            in >> g_cap >> g_pad >> g_height >> g_baseline;
        } else if (kind == "c") {
            int code; float adv, width;
            in >> code >> adv >> width;
            if (code < 32 || code > 126) continue;
            Glyph& g = g_glyphs[code];
            g.adv = adv; g.width = width;
            if (code != 32) ++glyphs;
        } else if (kind == "k") {
            int a, b; float k;
            in >> a >> b >> k;
            g_kern[a << 8 | b] = k;
        } else {
            std::getline(in, kind);
        }
    }
    if (glyphs >= 90 && glyphTex('A', White) >= 0) g_state = 1;
    else util::log("Kerosene\\pricedown\\ letters missing: headings use the overlay font");
    return g_state > 0;
}

float kern(unsigned char a, unsigned char b) {
    auto it = g_kern.find(int(a) << 8 | int(b));
    return it == g_kern.end() ? 0.f : it->second;
}

// Width of s in screen units when its capitals are capH (screen-height units) tall.
float width(const std::string& s, float capH) {
    const float sx = capH / g_cap * (g_winH / g_winW);
    float px = 0.f;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c >= 32 && c <= 126) px += g_glyphs[c].adv + (i + 1 < s.size() ? kern(c, (unsigned char)s[i + 1]) : 0.f);
    }
    return px * sx;
}

// Draws s with its capitals centred on cy; align 0 left, 1 centre, 2 right.
void draw(const std::string& s, float x, float cy, float capH, Set set, float opacity, int align) {
    const float sy = capH / g_cap, sx = sy * (g_winH / g_winW);
    float pen = x - (align == 1 ? width(s, capH) * 0.5f : align == 2 ? width(s, capH) : 0.f);
    const float top = SnapY(cy - (g_baseline - g_cap * 0.5f) * sy);
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 32 || c > 126) continue;
        const Glyph& g = g_glyphs[c];
        const int t = c == 32 ? -1 : glyphTex(c, set);
        if (t >= 0) drawImage(t, pen - g_pad * sx, top, g.width * sx, g_height * sy, opacity * g_alpha);
        pen += (g.adv + (i + 1 < s.size() ? kern(c, (unsigned char)s[i + 1]) : 0.f)) * sx;
    }
}
}  // namespace pd
}  // namespace

// ---------------------------------------------------------------------------------------------
//  Item behaviour
// ---------------------------------------------------------------------------------------------
namespace {
bool gateExperimental(const Item& it) {
    if (it.badge == Badge::NA) {
        util::notify("%s: not available in this game build", it.label.c_str());
        return false;
    }
    if (it.badge == Badge::Exp && !settings.experimental) {
        util::notify("Experimental options are off (Menu Settings > Experimental Options)");
        return false;
    }
    return true;
}

void adjust(Item& it, int dir) {
    if (!gateExperimental(it)) return;
    bool changed = false;
    switch (it.type) {
    case Type::Toggle: *it.b = !*it.b; changed = true; break;
    case Type::Int: {
        int v = std::max(it.imin, std::min(it.imax, *it.i + dir * it.istep));
        changed = v != *it.i;
        *it.i = v;
        break;
    }
    case Type::Float: {
        float k = std::round((*it.f - it.fmin) / it.fstep) + float(dir);
        float v = it.fmin + k * it.fstep;
        if (v >= it.fmax - it.fstep * 0.01f) v = it.fmax;
        if (v <= it.fmin + it.fstep * 0.01f) v = it.fmin;
        changed = std::fabs(v - *it.f) > 1e-6f;
        *it.f = v;
        break;
    }
    case Type::List: {
        int n = int(it.opts.size());
        if (n > 0) {
            const int next = it.wrap ? ((*it.i + dir) % n + n) % n : std::max(0, std::min(n - 1, *it.i + dir));
            changed = next != *it.i;
            *it.i = next;
        }
        break;
    }
    default: break;
    }
    if (changed && it.fn) {
        auto action = it.fn;  // a copy: an onChange that refreshes the page (Show Rejected Models) replaces this item
        action();
    }
}

void activate(Item& it) {
    switch (it.type) {
    case Type::Action:
        if (gateExperimental(it) && it.fn) {
            auto action = it.fn;  // a copy: the action may rebuild the menu, which replaces this item (woxa99, #20)
            action();
        }
        break;
    case Type::Toggle: adjust(it, +1); break;
    case Type::List:
        if (it.enter && gateExperimental(it)) {
            auto action = it.enter;  // a copy, as for actions
            action();
        }
        break;
    case Type::Link:
        if (it.badge == Badge::NA) { gateExperimental(it); break; }
        if (it.fn) it.fn();
        push(it.target);
        break;
    case Type::Info:
        if (it.badge == Badge::NA) gateExperimental(it);
        break;
    default: break;
    }
}

void navigate() {
    if (g_nav.empty()) return;
    Frame& f = g_nav.back();
    std::vector<Item>& items = get(f.menu).items;
    const int n = int(items.size());
    if (n > 0) {
        if (g_btn[B_UP].fired) {
            if (f.sel > 0) f.sel--;
            else if (settings.wrapNav && g_btn[B_UP].pressed) { f.sel = n - 1; g_snap = true; }
        }
        if (g_btn[B_DOWN].fired) {
            if (f.sel < n - 1) f.sel++;
            else if (settings.wrapNav && g_btn[B_DOWN].pressed) { f.sel = 0; g_snap = true; }
        }
        auto isBoundHotkey = [](int vk) {
            for (int i = 0; i < int(Hotkey::Count); ++i)
                if (hotkey(Hotkey(i)) == vk) return true;
            return false;
        };
        if (g_pressedNow[VK_HOME] && !isBoundHotkey(VK_HOME)) { f.sel = 0; g_snap = true; }
        if (g_pressedNow[VK_END] && !isBoundHotkey(VK_END)) { f.sel = n - 1; g_snap = true; }
        clampScroll(f, n);
        Item& it = items[size_t(f.sel)];
        // A row with a second action (Menu::right): one press of Right runs it, held Right doesn't repeat it, and Right
        // doesn't page that row's list.
        if (it.onRight && g_btn[B_RIGHT].pressed && !g_btn[B_SELECT].pressed) {
            if (gateExperimental(it)) {
                auto action = it.onRight;  // a copy: the action may rebuild the menu, which replaces this item
                action();
            }
            return;
        }
        if (it.adjustable()) {
            // One of the two: an adjustment may refresh the page, and `it` is gone after that.
            if (g_btn[B_LEFT].fired) adjust(it, -1);
            else if (g_btn[B_RIGHT].fired) adjust(it, +1);
        } else if (n > th::MaxVisible) {
            // Long lists: Left / Right jump a page.
            int page = th::MaxVisible - 1;
            if (g_btn[B_LEFT].fired) { f.sel = std::max(0, f.sel - page); g_snap = true; }
            if (!it.onRight && g_btn[B_RIGHT].fired) { f.sel = std::min(n - 1, f.sel + page); g_snap = true; }
            clampScroll(f, n);
        }
        if (g_btn[B_SELECT].pressed) { activate(items[size_t(f.sel)]); return; }  // may push / pop
    }
    if (g_btn[B_BACK].pressed) pop();
}

// ---------------------------------------------------------------------------------------------
//  Rendering
// ---------------------------------------------------------------------------------------------
std::string valueText(const Item& it) {
    switch (it.type) {
    case Type::Int: return util::fmt(it.fmt ? it.fmt : "%d", *it.i);
    case Type::Float: return util::fmt(it.fmt ? it.fmt : "%.2f", *it.f);
    case Type::List: return it.opts.empty() ? "-" : i18n::tr(it.opts[size_t(*it.i) % it.opts.size()]);
    default: return it.value ? it.value() : std::string();
    }
}
float fraction(const Item& it) {
    if (it.type == Type::Int && it.imax > it.imin) return float(*it.i - it.imin) / float(it.imax - it.imin);
    if (it.type == Type::Float && it.fmax > it.fmin) return (*it.f - it.fmin) / (it.fmax - it.fmin);
    return 0.f;
}

void badge(const char* txt, float right, float cy, uint32_t col) {
    float w = estW(txt, th::TextSmall) + PX(10), h = PY(16);
    rect(right - w, cy - h * 0.5f, w, h, WithA(col, 0x30));
    rect(right - w, cy - h * 0.5f, PX(2), h, col);
    text(txt, right - w * 0.5f + PX(1), cy, th::TextSmall - 0.001f, col, 1);
}

// Draws the right side of a row; returns where the label must end.
float drawValue(const Item& it, float right, float rowY, float cy, bool sel) {
    const uint32_t acc = accent();
    float end = right;
    if (it.badge == Badge::NA) {
        const std::string na = i18n::tr("N/A");
        badge(na.c_str(), right, cy, th::NA);
        return right - PX(52);
    }
    switch (it.type) {
    case Type::Toggle: {
        bool on = *it.b;
        float tw = PX(30), tht = PY(14), tx = right - tw, ty = cy - tht * 0.5f;
        rect(tx, ty, tw, tht, on ? WithA(th::On, 0x48) : th::TrackOff);
        rect(tx, ty, tw, PY(1), on ? WithA(th::On, 0x90) : 0xFFFFFF18);
        float kw = PX(12), kh = PY(10);
        rect(on ? tx + tw - kw - PX(2) : tx + PX(2), cy - kh * 0.5f, kw, kh, on ? th::On : th::Off);
        const std::string state = i18n::tr(on ? "ON" : "OFF");
        text(state, tx - PX(8), cy, th::TextSmall, on ? th::On : th::Off, 2);
        end = tx - PX(8) - estW(state, th::TextSmall) - PX(8);
        break;
    }
    case Type::Int:
    case Type::Float: {
        float bw = th::SliderBoxW, bx = right - bw, t = fraction(it);
        uint32_t chev = sel ? acc : th::TextMuted;
        text("<", bx, cy, th::TextRow, t <= 0.0001f ? WithA(chev, 0x40) : chev, 0);
        text(">", right, cy, th::TextRow, t >= 0.9999f ? WithA(chev, 0x40) : chev, 2);
        text(valueText(it), bx + bw * 0.5f, cy, th::TextRow, sel ? th::TextSel : th::Text, 1);
        float barX = bx + PX(14), barW = bw - PX(28), barY = rowY + th::RowH - PY(5);
        rect(barX, barY, barW, PY(2), th::Track);
        rect(barX, barY, std::max(PX(2), barW * t), PY(2), sel ? acc : WithA(acc, 0x70));
        end = bx - PX(8);
        break;
    }
    case Type::List: {
        float bw = th::ListBoxW, bx = right - bw;
        uint32_t chev = sel ? acc : th::TextMuted;
        text("<", bx, cy, th::TextRow, chev, 0);
        text(">", right, cy, th::TextRow, chev, 2);
        text(fit(valueText(it), bw - PX(30), th::TextRow), bx + bw * 0.5f, cy, th::TextRow, sel ? th::TextSel : th::Text, 1);
        end = bx - PX(8);
        break;
    }
    case Type::Link: {
        text(">", right, cy, th::TextRow, sel ? acc : th::TextMuted, 2);
        end = right - PX(18);
        std::string v = it.value ? it.value() : std::string();
        if (!v.empty()) {
            text(v, end, cy, th::TextSmall, th::TextMuted, 2);
            end -= estW(v, th::TextSmall) + PX(8);
        }
        break;
    }
    case Type::Action:
    case Type::Info: {
        std::string v = it.value ? it.value() : std::string();
        if (!v.empty()) {
            v = fit(v, th::ListBoxW + PX(20), th::TextSmall);
            text(v, right, cy, th::TextSmall, it.type == Type::Info ? th::TextDim : th::TextMuted, 2);
            end = right - estW(v, th::TextSmall) - PX(8);
        }
        break;
    }
    }
    if (it.badge == Badge::Exp) {
        const std::string exp = i18n::tr("EXP");
        badge(exp.c_str(), end, cy, th::Exp);
        end -= PX(44);
    }
    return end;
}

std::string breadcrumb(float maxW) {
    std::vector<std::string> parts;
    for (size_t i = 0; i < g_nav.size(); ++i)
        parts.push_back(i == 0 ? i18n::tr("HOME") : util::upper(i18n::tr(get(g_nav[i].menu).title)));
    auto join = [&](size_t from) {
        std::string s = from > 0 ? "... > " : "";
        for (size_t i = from; i < parts.size(); ++i) s += (i > from ? "  >  " : "") + parts[i];
        return s;
    };
    size_t first = 0;
    std::string s = join(first);
    while (first + 1 < parts.size() && estW(s, th::TextSmall) > maxW) s = join(++first);
    return fit(s, maxW, th::TextSmall);
}

void footerCell(const char* t, float x, float w, float cy, bool active) {
    text(t, x + w * 0.5f, cy, th::TextFooter, active ? th::TextDim : WithA(th::TextMuted, 0x70), 1);
}

// ---- Christmas (Limited) -------------------------------------------------------------------
namespace xmas {
constexpr uint32_t BannerTop = 0x7A1426FF, BannerBottom = 0x0D2617FF, Gold = 0xFFD36BFF;

float frac(float v) { return v - std::floor(v); }
float hash(int i) { return frac(std::sin(float(i) * 12.9898f) * 43758.5453f); }

// Snowflakes drifting down inside a box. The overlay repaints the whole screen-sized layer whenever the draw
// list changes, so the snow moves on a 20 Hz clock, not every frame: at most 20 repaints a second for it,
// and flakes this slow (12-30 px/s) still move about a pixel a step.
constexpr double kSnowHz = 20.0;
void snow(float x, float y, float w, float h, int count, uint32_t alpha) {
    const float t = float(std::floor(util::now() * kSnowHz) / kSnowHz);
    for (int i = 0; i < count; ++i) {
        const float speed = 0.10f + hash(i * 3 + 1) * 0.16f;
        const float fy = frac(hash(i) + t * speed);
        const float fx = frac(hash(i * 7 + 2) + 0.025f * std::sin(t * (0.8f + hash(i) * 0.9f) + float(i)));
        const float s = hash(i * 5 + 3) > 0.75f ? 3.f : 2.f;
        const uint32_t a = uint32_t(float(alpha) * (fy < 0.15f ? fy / 0.15f : fy > 0.85f ? (1.f - fy) / 0.15f : 1.f));
        rect(x + fx * w, y + fy * (h - PY(s)), PX(s), PY(s), WithA(0xFFFFFFFF, a));
    }
}

// Snow lying on the banner's top edge, with a few uneven drifts.
void snowCap(float x, float y, float w) {
    rect(x, y, w, PY(3), 0xF4F8FFF0);
    const int n = std::max(6, int(w / PX(26)));
    for (int i = 0; i < n; ++i) {
        const float bw = PX(10.f + hash(i + 40) * 22.f), bh = PY(1.f + hash(i + 80) * 3.f);
        const float bx = x + (w - bw) * float(i) / float(n - 1);
        rect(bx, y + PY(3), bw, bh, 0xE8F0FFD8);
        rect(bx + bw * 0.2f, y + PY(3) + bh, bw * 0.6f, PY(1), 0xE8F0FF70);
    }
}

}  // namespace xmas

void drawMenu() {
    if (g_nav.empty()) return;
    ensureTheme();
    watchTheme();
    const uint32_t acc = accent(), acc2 = accent2();
    const uint32_t selc = th::Sel ? th::Sel : acc;
    const float ease = 1.f - (1.f - g_fade) * (1.f - g_fade);
    g_alpha = ease;
    const float x = settings.x - (1.f - ease) * 0.015f, w = settings.width;
    float y = settings.y;
    Frame& f = g_nav.back();
    Menu& m = get(f.menu);
    const int n = int(m.items.size());

    // 1. Banner
    const float menuTop = y;
    const bool builtinXmas = settings.accent == kChristmasAccent;
    const bool snowOn = (builtinXmas || g_look.snow) && settings.snow;
    // Glow and border around the whole menu: drawn first, under everything (its height is known from last frame).
    static float s_lastH = 0.3f;
    if (th::GlowPx > 0.f && (th::Glow & 0xFF)) {
        const uint32_t ga = th::Glow & 0xFF;
        for (int k = 4; k >= 1; --k) {
            const float g = PX(th::GlowPx * float(k) / 4.f), gy = PY(th::GlowPx * float(k) / 4.f);
            rect(x - g, y - gy, w + g * 2.f, s_lastH + gy * 2.f, WithA(th::Glow, uint32_t(ga * g_alpha / 5.f)));
        }
    }
    vgrad(x, y, w, th::BannerH, builtinXmas ? xmas::BannerTop : th::BannerTop, builtinXmas ? xmas::BannerBottom : th::BannerBottom);
    if (g_look.banner >= 0) drawImage(g_look.banner, x, y, w, th::BannerH, g_alpha * g_look.bannerAlpha);
    if (snowOn) xmas::snow(x, y, w, th::BannerH, 34, 0xC8);
    if (g_look.bannerLines)
        for (int i = 0; i < 3; ++i)
            rect(x, y + th::BannerH - PY(7.f + i * 6.f), w, PY(1), WithA(acc2, uint32_t(0x34 - i * 0x10)));
    hgrad(x, y, w, PY(2), acc, acc2);
    int logo = settings.showLogo ? (g_look.logo >= 0 ? g_look.logo : logoTex()) : -1;
    const float logoAspect = g_look.logo >= 0 && g_look.logoAspect > 0.f ? g_look.logoAspect : g_logoAspect;
    if (logo >= 0) {
        float lh = th::BannerH * 0.70f * g_look.logoScale, lw = lh * logoAspect * (g_winH / g_winW);
        if (lw > w * 0.80f) { lw = w * 0.80f; lh = lw / (logoAspect * (g_winH / g_winW)); }
        drawImage(logo, SnapX(x + (w - lw) * 0.5f), SnapY(y + (th::BannerH - lh) * 0.45f), lw, lh, g_alpha);
    } else {
        float cx = x + w * 0.5f, cy = y + th::BannerH * 0.46f;
        text("KEROSENE", cx + PX(3), cy + PY(3), 0.044f, WithA(acc2, 0xB0), 1);
        text("KEROSENE", cx, cy, 0.044f, acc, 1);
    }
    if (g_look.version)
        text("v" KEROSENE_VERSION_STRING, x + w - PX(8), y + th::BannerH - PY(12), th::TextFooter - 0.001f, WithA(th::TextDim, 0xC0), 2);
    // kerosene.gg, bottom left opposite the version, on every theme: "kerosene" in soft white, ".gg" in the
    // accent, under a soft accent glow. Two-tone without measuring text: the whole name is drawn in the accent,
    // then "kerosene" over it from the same left edge, which covers the same glyphs exactly. The glow is still
    // (a pulsing one changed the draw list every frame, so the overlay repainted all the time) and four copies.
    if (g_look.site) {
        const char* site = "kerosene.gg";
        const float sx = SnapX(x + PX(9)), sy = SnapY(y + th::BannerH - PY(12)), sz = th::TextFooter - 0.001f;
        const uint32_t glow = WithA(acc, 0x3A);
        static const int kOff[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        for (const auto& o : kOff) text(site, sx + PX(float(o[0])), sy + PY(float(o[1])), sz, glow, 0);
        text(site, sx, sy, sz, WithA(acc, 0xFF), 0);
        text("kerosene", sx, sy, sz, 0xF4EEFFFF, 0);
    }
    if (snowOn) xmas::snowCap(x, y, w);
    hgrad(x, y + th::BannerH - PY(2), w, PY(2), acc, acc2);
    y += th::BannerH;

    // 2. Title bar
    rect(x, y, w, th::TitleH, th::TitleBar);
    if (builtinXmas || g_look.candy) {  // candy cane
        const float bh = th::TitleH - PY(16), seg = PY(4);
        for (int k = 0; float(k) * seg < bh; ++k)
            rect(x, y + PY(8) + float(k) * seg, PX(3), std::min(seg, bh - float(k) * seg), (k & 1) ? 0xFFFFFFFF : acc);
    } else {
        rect(x, y + PY(8), PX(3), th::TitleH - PY(16), acc2);
    }
    float tcy = y + th::TitleH * 0.5f;
    int tt = g_look.pageTitles ? titleTex(m) : -1;
    if (tt >= 0) {
        float h = th::TitleH * 0.66f, tw = h * th::TitleAspect * (g_winH / g_winW);
        drawImage(tt, SnapX(x + th::PadX), SnapY(tcy - h * 0.5f), tw, h, g_alpha);
    } else {
        std::string title = g_nav.size() == 1 ? i18n::tr("MAIN MENU") : util::upper(i18n::tr(m.title));
        if (pd::ready() && !hasNonAscii(title)) {
            float cap = th::TitleH * 0.50f;
            const float tw = pd::width(title, cap), room = w * 0.68f;
            if (tw > room) cap *= room / tw;
            pd::draw(title, x + th::PadX, tcy, cap, pd::White, 1.f, 0);
        } else {
            textShadow(fit(title, w * 0.68f, th::TextTitle), x + th::PadX, tcy, th::TextTitle, th::TextSel, 0);
        }
    }
    text(util::fmt("%d / %d", n > 0 ? f.sel + 1 : 0, n), x + w - th::PadX, tcy, th::TextSmall, th::TextDim, 2);
    y += th::TitleH;

    // 3. Breadcrumb (+ search filter)
    rect(x, y, w, th::CrumbH, th::CrumbBar);
    std::string crumb = breadcrumb(w - th::PadX * 2.f - (m.filter.empty() ? 0.f : 0.08f));
    text(crumb, x + th::PadX, y + th::CrumbH * 0.5f, th::TextSmall, th::TextDim, 0);
    if (!m.filter.empty())
        text("\"" + fit(m.filter, 0.07f, th::TextSmall) + "\"", x + w - th::PadX, y + th::CrumbH * 0.5f, th::TextSmall, acc2, 2);
    y += th::CrumbH;

    // 4. Rows
    const int vis = std::min(n, th::MaxVisible);
    const float listH = float(std::max(vis, 1)) * th::RowH;
    const bool scroll = n > th::MaxVisible;
    rect(x, y, w, listH, th::Panel);
    if (g_look.background >= 0) drawImage(g_look.background, x, y, w, listH, g_alpha * g_look.backgroundAlpha);
    if (n == 0) {
        text(i18n::tr(m.filter.empty() ? "(empty)" : "(no matches)"), x + w * 0.5f, y + th::RowH * 0.5f, th::TextRow, th::TextMuted, 1);
    } else {
        float hy = y + g_hl * th::RowH;
        if (g_look.selection >= 0) drawImage(g_look.selection, x, hy, w, th::RowH, g_alpha * g_look.selectionAlpha);
        else hgrad(x, hy, w, th::RowH, WithA(selc, 0x58), WithA(selc, 0x1C));
        if (g_look.selBar) {
            rect(x, hy, PX(4), th::RowH, selc);
            rect(x + PX(4), hy, PX(2), th::RowH, WithA(acc2, 0x90));
        }
        const float right = x + w - th::PadX - (scroll ? PX(8) : 0.f);
        for (int i = 0; i < vis; ++i) {
            int idx = f.top + i;
            const Item& it = m.items[size_t(idx)];
            bool sel = idx == f.sel;
            float rowY = y + float(i) * th::RowH, cy = rowY + th::RowH * 0.5f;
            if (!sel && (idx & 1) && g_look.stripes) rect(x, rowY, w, th::RowH, th::RowStripe);
            float lx = x + th::PadX + (sel ? PX(4) : 0.f);
            float end = drawValue(it, right, rowY, cy, sel);
            uint32_t col = it.badge == Badge::NA ? th::TextMuted : sel ? th::TextSel : th::Text;
            if (it.type == Type::Info && !sel) col = th::TextDim;
            text(fit(it.label, end - lx, th::TextRow), lx, cy, th::TextRow, col, 0);
        }
        if (scroll) {
            float tx = x + w - PX(7), ty = y + PY(4), tH = listH - PY(8);
            float thumbH = std::max(PY(16), tH * float(vis) / float(n));
            float thumbY = ty + (tH - thumbH) * float(f.top) / float(n - vis);
            rect(tx, ty, PX(3), tH, th::Track);
            rect(tx, thumbY, PX(3), thumbH, acc);
            if (f.top > 0) hgrad(x, y, w, PY(2), WithA(acc2, 0), acc2);
            if (f.top + vis < n) hgrad(x, y + listH - PY(2), w, PY(2), acc2, WithA(acc2, 0));
        }
    }
    y += listH;

    // 5. Description
    const Item* cur = n > 0 ? &m.items[size_t(f.sel)] : nullptr;
    std::string desc = cur ? cur->desc : i18n::tr("Nothing here yet.");
    if (cur && cur->badge == Badge::Exp)
        desc += settings.experimental ? "  [" + i18n::tr("EXP: built on natives not yet checked in game") + "]"
                                       : "  [" + i18n::tr("EXP: locked, see Menu Settings") + "]";
    if (jobs::busy()) desc = i18n::tr("Working: ") + i18n::tr(jobs::current()) + "...   " + desc;
    // Wrapped once per text and width, not every frame.
    static std::string s_descKey;
    static float s_descW = -1.f;
    static std::vector<std::string> s_lines;
    const float descW = w - th::PadX * 2.f - PX(6);
    if (desc != s_descKey || descW != s_descW) {
        s_lines = wrap(desc, descW, th::TextDesc, 3);
        s_descKey = desc;
        s_descW = descW;
    }
    const std::vector<std::string>& lines = s_lines;
    float lineH = th::TextDesc * 1.38f;
    float descH = PY(12) + lineH * float(std::max<size_t>(lines.size(), 1));
    rect(x, y, w, descH, th::DescBg);
    if (g_look.description >= 0) drawImage(g_look.description, x, y, w, descH, g_alpha);
    hgrad(x, y, w, PY(1), WithA(acc, 0xA0), WithA(acc2, 0x40));
    rect(x, y + PY(6), PX(2), descH - PY(12), acc2);
    for (size_t i = 0; i < lines.size(); ++i)
        text(lines[i], x + th::PadX + PX(4), y + PY(6) + lineH * (float(i) + 0.5f), th::TextDesc, th::TextDim, 0);
    y += descH;

    // 6. Footer
    if (settings.showHints) {
        bool adj = cur && cur->adjustable();
        const bool alternate = cur && bool(cur->onRight);
        bool page = !adj && !alternate && n > th::MaxVisible;
        float fh = th::FooterRowH;
        rect(x, y, w, fh * 2.f + PY(4), th::FooterBg);
        if (g_look.footer >= 0) drawImage(g_look.footer, x, y, w, fh * 2.f + PY(4), g_alpha);
        hgrad(x, y + fh * 2.f + PY(2), w, PY(2), acc, acc2);
        float r1 = y + PY(2) + fh * 0.5f, r2 = r1 + fh;
        if (!g_usingPad) {
            footerCell(i18n::tr("Up/Down: Navigate").c_str(), x, w * 0.5f, r1, true);
            footerCell((alternate ? i18n::tr("Right") + ": " + i18n::tr(cur->rightHint) : i18n::tr(page ? "Left/Right: Page" : "Left/Right: Adjust")).c_str(),
                       x + w * 0.5f, w * 0.5f, r1, adj || page || alternate);
            footerCell(i18n::tr("Enter: Select").c_str(), x, w / 3.f, r2, true);
            footerCell(i18n::tr("Backspace: Back").c_str(), x + w / 3.f, w / 3.f, r2, true);
            footerCell((keyName(hotkey(Hotkey::Menu)) + ": " + i18n::tr("Close")).c_str(), x + w * 2.f / 3.f, w / 3.f, r2, true);
        } else {
            footerCell(i18n::tr("D-Pad: Navigate").c_str(), x, w * 0.5f, r1, true);
            footerCell((alternate ? i18n::tr("D-Pad Right") + ": " + i18n::tr(cur->rightHint) : i18n::tr(page ? "D-Pad L/R: Page" : "D-Pad L/R: Adjust")).c_str(),
                       x + w * 0.5f, w * 0.5f, r1, adj || page || alternate);
            // The labels of the pad in use: Xbox A / B / RB, PlayStation cross / circle / R1, Nintendo B / A / R (by
            // position: the bottom button selects, as A does on Xbox). The translated Xbox labels with the button swapped.
            const int fam = util::padFamily();
            auto relabel = [](std::string s, const char* from, const char* to) {
                const size_t n = std::strlen(from);
                if (s.compare(0, n, from) == 0) s.replace(0, n, to);
                return s;
            };
            const char* sel = fam == 1 ? "\xE2\x9C\x95" : fam == 2 ? "B" : "A";   // cross (U+2715)
            const char* back = fam == 1 ? "\xE2\x97\x8B" : fam == 2 ? "A" : "B";  // circle (U+25CB)
            const char* shoulder = fam == 1 ? "R1" : fam == 2 ? "R" : "RB";
            footerCell(relabel(i18n::tr("A: Select"), "A", sel).c_str(), x, w / 3.f, r2, true);
            footerCell(relabel(i18n::tr("B: Back"), "B", back).c_str(), x + w / 3.f, w / 3.f, r2, true);
            footerCell(relabel(i18n::tr("RB+Left: Close"), "RB", shoulder).c_str(), x + w * 2.f / 3.f, w / 3.f, r2, true);
        }
        y += fh * 2.f + PY(4);
    } else {
        hgrad(x, y, w, PY(2), acc, acc2);
        y += PY(2);
    }
    s_lastH = y - menuTop;
    if (th::BorderPx > 0.f && (th::Border & 0xFF)) {  // frame around the whole menu
        const float bx = PX(th::BorderPx), by = PY(th::BorderPx), h = y - menuTop;
        const uint32_t bc = WithA(th::Border, uint32_t(float(th::Border & 0xFF) * g_alpha));
        rect(x - bx, menuTop - by, w + bx * 2.f, by, bc);
        rect(x - bx, y, w + bx * 2.f, by, bc);
        rect(x - bx, menuTop, bx, h, bc);
        rect(x + w, menuTop, bx, h, bc);
    }

    // 7. Text entry box over the list
    if (g_text.active) {
        float bw = w - PX(24), bh = PY(84), bx = x + PX(12), by = settings.y + th::BannerH + th::TitleH + PY(40);
        rect(bx - PX(2), by - PY(2), bw + PX(4), bh + PY(4), acc);
        rect(bx, by, bw, bh, 0x0B0814FA);
        text(g_text.prompt, bx + PX(12), by + PY(18), th::TextSmall, th::TextDim, 0);
        rect(bx + PX(12), by + PY(32), bw - PX(24), PY(28), 0x1A1428FF);
        bool caret = std::fmod(util::now(), 1.0) < 0.55;
        text(fit(g_text.value, bw - PX(48), th::TextRow) + (caret ? "|" : " "), bx + PX(20), by + PY(46), th::TextRow, th::TextSel, 0);
        text(i18n::tr("Type, Enter to save, Esc to cancel"), bx + bw - PX(12), by + PY(74), th::TextFooter, th::TextMuted, 2);
    }
    g_alpha = 1.f;
}
}  // namespace

// ---------------------------------------------------------------------------------------------
//  Frame
// ---------------------------------------------------------------------------------------------
// ---- Hide From Capture -------------------------------------------------------------------------
namespace {
bool g_capWant = false;
int g_capState = 0;
double g_capNext = 0;
#ifdef _WIN32
HWND findOverlay() {
    HWND found = nullptr;
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid != GetCurrentProcessId()) return TRUE;
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"ViceHookOverlay") != 0) return TRUE;
        *reinterpret_cast<HWND*>(p) = h;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}
#endif
void displayCaptureTick(double now) {
    if (now < g_capNext) return;
    g_capNext = now + 2.0;
#ifdef _WIN32
    const DWORD kExclude = 0x00000011;  // WDA_EXCLUDEFROMCAPTURE (Windows 10 2004+)
    HWND w = findOverlay();
    if (!w) { g_capState = 0; return; }
    DWORD cur = 0;
    GetWindowDisplayAffinity(w, &cur);
    const DWORD want = g_capWant ? kExclude : 0;  // 0: WDA_NONE
    if (cur == want) { g_capState = g_capWant ? 1 : 0; return; }
    if (SetWindowDisplayAffinity(w, want)) {
        g_capState = g_capWant ? 1 : 0;
        util::log("capture: overlay %s screen capture", g_capWant ? "hidden from" : "visible to");
    } else if (g_capWant) {
        if (g_capState != -1) util::log("capture: Windows refused to hide the overlay from capture (error %lu)", GetLastError());
        g_capState = -1;
    }
#else
    g_capState = 0;
#endif
}
}  // namespace

void hideFromCapture(bool on) {
    g_capWant = on;
    g_capNext = 0;
    displayCaptureTick(util::now());
}
int captureState() { return g_capState; }

namespace {
PerfStats g_perf;
}

const PerfStats& perfStats() { return g_perf; }

void drawPerfOverlay() {
    if (!settings.perfOverlay || hidden()) return;
    const float w = PX(195), h = PY(44), x = 1.f - w - PX(14), y = PY(14);
    rect(x, y, w, h, 0x0B0814D8);
    rect(x, y, w, PY(2), accent());
    text(util::fmt("%.0f FPS  |  %.2f ms", g_perf.fps, g_perf.frameMs), x + PX(8), y + PY(14), th::TextSmall, th::TextSel, 0);
    const std::string job = jobs::busy() ? util::fmt("Job: %s", jobs::current()) : util::fmt("UI %.2f ms  Draw %.2f ms", g_perf.uiMs, g_perf.drawMs);
    text(fit(job, w - PX(16), th::TextFooter), x + PX(8), y + PY(31), th::TextFooter, th::TextDim, 0);
}

void tick(double now, float dt) {
    const double t0 = util::now();
    displayCaptureTick(now);
    updateInput(now);
    captureTick(now);

    if (g_text.active) {
        textInputFrame();
        pads::block(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);  // typing: every key
    } else {
        if (g_btn[B_TOGGLE].pressed) { if (g_open) close(); else open(); }
        else if (g_open) navigate();
        if (g_open || (g_blockLinger && anyMenuKeyHeld())) {
            // Only the menu's own keys (WASD still walks and drives), every key while a hotkey is being set; the pad's
            // d-pad, A and B whichever way the layer reads the pad (pads.cpp).
            pads::block((g_capturing ? VH_BLOCK_KEYBOARD : pads::kBlockMenuKeys) | VH_BLOCK_PAD_NAV);
        } else {
            g_blockLinger = false;
        }
    }
    notifyFocus();

    // Animation
    if (!settings.animations) {
        g_fade = g_open ? 1.f : 0.f;
        g_snap = true;
    } else {
        float target = g_open ? 1.f : 0.f, step = dt / 0.14f;
        g_fade = g_fade < target ? std::min(target, g_fade + step) : std::max(target, g_fade - step);
    }
    if (!g_nav.empty()) {
        Frame& f = g_nav.back();
        clampScroll(f, int(get(f.menu).items.size()));
        float hlT = float(f.sel - f.top);
        if (g_snap) { g_hl = hlT; g_snap = false; }
        else g_hl += (hlT - g_hl) * (1.f - std::exp(-dt * 24.f));
        if (std::fabs(hlT - g_hl) < 0.002f) g_hl = hlT;
    }
    static double nextMetrics = 0;
    if (now >= nextMetrics) { updateWindowMetrics(); nextMetrics = now + 0.5; }
    const double tDraw0 = util::now();
    if (g_fade > 0.001f) drawMenu();
    const double tEnd = util::now();
    const float rawFrameMs = dt > 0.f ? dt * 1000.f : 0.f;
    const float rawFps = dt > 0.0001f ? 1.f / dt : 0.f;
    const float rawUiMs = float((tEnd - t0) * 1000.0);
    const float rawDrawMs = float((tEnd - tDraw0) * 1000.0);
    g_perf.fps = g_perf.fps <= 0.f ? rawFps : g_perf.fps * 0.9f + rawFps * 0.1f;
    g_perf.frameMs = g_perf.frameMs <= 0.f ? rawFrameMs : g_perf.frameMs * 0.9f + rawFrameMs * 0.1f;
    g_perf.uiMs = g_perf.uiMs <= 0.f ? rawUiMs : g_perf.uiMs * 0.9f + rawUiMs * 0.1f;
    g_perf.drawMs = g_perf.drawMs <= 0.f ? rawDrawMs : g_perf.drawMs * 0.9f + rawDrawMs * 0.1f;
}

}  // namespace ui
