// Kerosene - core: the parts of Kerosene that don't touch the game hook (strings, files, logging, the slow-work
// fiber, the model lists, the menu engine), plus the public API of features moved onto the engine.
//
// A feature that includes only "core.h" and "engine.h" cannot call the hook's natives: that is the point.
// See src/ENGINE.md.
//
// Translations (0.10.0): the i18n interface and the language setting, by xuanwoa (github.com/xuanwoa, pull request
// #15).
#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string_view>
#include <string>
#include <utility>
#include <vector>

#include "engine.h"
#include "version.h"

// Xbox pad keys as ViceHook reports them (winuser.h guards these behind _WIN32_WINNT >= 0x0604).
#ifndef VK_GAMEPAD_A
#define VK_GAMEPAD_A 0xC3
#define VK_GAMEPAD_B 0xC4
#define VK_GAMEPAD_X 0xC5
#define VK_GAMEPAD_Y 0xC6
#define VK_GAMEPAD_RIGHT_SHOULDER 0xC7
#define VK_GAMEPAD_LEFT_SHOULDER 0xC8
#define VK_GAMEPAD_LEFT_TRIGGER 0xC9
#define VK_GAMEPAD_RIGHT_TRIGGER 0xCA
#define VK_GAMEPAD_DPAD_UP 0xCB
#define VK_GAMEPAD_DPAD_DOWN 0xCC
#define VK_GAMEPAD_DPAD_LEFT 0xCD
#define VK_GAMEPAD_DPAD_RIGHT 0xCE
#define VK_GAMEPAD_MENU 0xCF
#define VK_GAMEPAD_VIEW 0xD0
#define VK_GAMEPAD_LEFT_THUMBSTICK_BUTTON 0xD1
#define VK_GAMEPAD_RIGHT_THUMBSTICK_BUTTON 0xD2
#define VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT 0xDE
#endif

// ============================================================================================
//  util
// ============================================================================================
namespace util {
std::string fmt(const char* f, ...);
void notify(const char* f, ...);  // corner notification (skipped in clean recording mode) + one log line
void toast(const char* f, ...);   // corner notification only: for when the same event already has its own log line
void log(const char* f, ...);     // ViceHook.log, prefixed "[Kerosene]"
std::vector<std::string> recentLogs();
int logCount();
std::string upper(std::string s);
std::string lower(std::string s);
std::string trim(const std::string& s);
size_t utf8Len(const std::string& s);
std::string utf8Prefix(const std::string& s, size_t chars);
std::vector<std::string> split(const std::string& s, char sep);
uint32_t joaat(const char* s);                // the game's 32-bit name hash (weather, weapons, groups)
uint64_t modelKey(const std::string& name);   // the game's 64-bit model key: MurmurHash3_x64_128 lo64
std::string toUtf8(const std::wstring& w);
std::wstring toWide(const std::string& s);
bool fileExists(const std::wstring& p);
std::wstring moduleDir();                      // folder of Kerosene.asi (the mods folder)
std::wstring dataDir();                        // <mods>\Kerosene\  (created on first use)
std::vector<std::string> readLines(const std::wstring& path);
bool writeFile(const std::wstring& path, const std::string& text);
double now();                                  // seconds, high resolution
const std::string& gameSessionId();            // this run of the game (start time and process id): the same across hot reloads
// Every pad, merged, in XINPUT_GAMEPAD's layout: buttons (XINPUT_GAMEPAD_* bits), triggers 0..255, sticks with up
// positive. From ViceHook's getPadState when it has one (XInput pads, and under larp the pads larp reads through
// SDL, PlayStation pads included), else from XInput. False without a pad.
struct Pad { WORD buttons; BYTE leftTrigger, rightTrigger; SHORT lx, ly, rx, ry; };
bool padState(Pad* out);
int padFamily();  // the face-button style of the pad pressed last: 0 Xbox (A/B), 1 PlayStation (cross/circle), 2 Nintendo

// key=value file with [no sections]; keeps unknown keys when saving.
struct Ini {
    std::vector<std::pair<std::string, std::string>> kv;
    bool load(const std::wstring& path);
    bool save(const std::wstring& path, const char* header) const;
    std::string get(const std::string& k, const std::string& def = "") const;
    float getf(const std::string& k, float def) const;
    int geti(const std::string& k, int def) const;
    void set(const std::string& k, const std::string& v);
    void setf(const std::string& k, float v);
    void seti(const std::string& k, int v);
};
}  // namespace util

// Controllers Kerosene reads itself, and keeping the menu's buttons from the game (pads.cpp).
namespace pads {
// PlayStation (DualShock 4, DualSense, Edge) and Switch Pro pads read from HID by Kerosene's own reader thread (USB or
// Bluetooth, read only), merged into *io (buttons OR-ed, triggers max, the stick pushed furthest). family: set to the
// style of a pad with a button down (1 PlayStation, 2 Nintendo). False without such a pad.
bool readHid(util::Pad* io, int* family);
int connectedFamily();  // 1 a PlayStation pad is connected, else 2 a Switch Pro, else 0
void padSeen();         // some pad was read (the GameInput filter waits for one)
void keepFromGame();    // this frame: the game's GameInput reading leaves out the d-pad, A and B (lapses after 0.4 s)
// Kerosene's one way to keep input from the game, every frame it's needed (it lapses 0.4 s after the last): ViceHook's
// blockGameInput flags (VH_BLOCK_KEYBOARD every key, VH_BLOCK_PAD_NAV the pad's d-pad, A and B) plus kBlockMenuKeys:
// only the keys the open menu uses (arrows, numpad 0 2 4 5 6 8, Enter, Backspace, the menu key), so WASD still walks
// and drives (0.10.2, from the VISE port). Every way the layer and the game read the keyboard is filtered (pads.cpp);
// without a keyboard filter in this layer kBlockMenuKeys keeps the whole keyboard, as before.
constexpr uint32_t kBlockMenuKeys = 0x100;
void block(uint32_t what);
// This frame: the game doesn't get this one key (Key Bindings' Keep From Game, 0.11.0; lapses 0.4 s after the last
// call). Only where the layer has a keyboard filter (the one kBlockMenuKeys uses): false where it hasn't, and nothing
// is kept.
bool blockKey(int vk);
void tick();            // script thread, every frame: the reader's log lines, the GameInput filter
void shutdown();        // DllMain detach
}  // namespace pads

// ============================================================================================
//  i18n
// ============================================================================================
// Locale files live under Kerosene\locales. English is the complete fallback locale; a selected
// locale may override any fixed UI string or dynamic display name without changing game IDs.
namespace i18n {
bool load();
bool setLanguage(const std::string& language);
const std::string& language();
std::vector<std::string> languages();             // the Language list: each language's own name
int languageIndex(std::string_view code);         // its place in languages(); 0 (English) for an unknown code
const char* languageCode(int index);              // "en-US", "zh-CN", "fr-FR"... (English for a bad index)
std::string tr(std::string_view source);
std::string heading(std::string_view source);     // tr(), in capitals the selected language's way (a page title)
const char* plural(long long n);                  // "s" for an English plural of n, "" in other languages
std::string name(const char* domain, std::string_view id, std::string_view fallback);
std::string nameHash(const char* domain, uint32_t id, std::string_view fallback);
}  // namespace i18n

// ============================================================================================
//  jobs: slow work runs on a second script fiber, so the menu keeps drawing while a spawn waits
// ============================================================================================
namespace jobs {
bool post(const char* label, std::function<void()> fn);  // false: the queue is full (the user was told)
bool busy();
size_t queued();  // jobs waiting (not the one running)
const char* current();
void workerMain();  // script entry of the worker fiber
}  // namespace jobs

// ============================================================================================
//  models: data\vehicles.txt and data\peds.txt
// ============================================================================================
namespace models {
struct Model {
    std::string name;
    std::string category;
    uint64_t key = 0;
    int8_t state = 0;  // 0 unchecked, 1 the game accepts it, -1 rejected
    std::string setup;  // vehicles: 4th column, the version to apply (vpresets::encode: preset=, items=, kind=)
};
struct Category {
    std::string name;
    std::vector<int> items;  // indexes into list()
};
enum Kind { VEHICLES, PEDS };
void load();
std::vector<Model>& list(Kind k);
std::vector<Category>& categories(Kind k);
void validateSome(int budget);   // a few model checks per frame until done
int checked(Kind k);
int accepted(Kind k);
bool validationDone();
const Model* find(Kind k, uint64_t key);
std::string prettyName(const std::string& name);  // "sandking_4dr" -> "Sandking 4dr"
}  // namespace models

// ============================================================================================
//  ui
// ============================================================================================
namespace ui {
enum class Type : uint8_t { Action, Toggle, Int, Float, List, Link, Info };
enum class Badge : uint8_t { None, Exp, NA };

struct Item {
    Type type = Type::Action;
    std::string label, desc;
    std::function<void()> fn;  // Action: on select. Toggle/Int/Float/List: after a change. Link: before entering.
    bool* b = nullptr;
    int* i = nullptr;
    float* f = nullptr;
    int imin = 0, imax = 0, istep = 1;
    float fmin = 0, fmax = 0, fstep = 0.1f;
    const char* fmt = nullptr;
    std::vector<std::string> opts;
    int target = -1;
    Badge badge = Badge::None;
    std::function<std::string()> value;  // optional right-hand text (Action/Info/Link)
    std::function<void()> onRight;       // optional second action, on one press of Right (woxa99, #20): Saved NPCs
    std::string rightHint;               // what it does, for the footer ("Save Here")
    bool wrap = true;                    // List: past the last option back to the first (noWrap(): stops at the ends)
    std::function<void()> enter;         // List: on select (Enter / A), as opposed to fn after each change (Gamen0ut, #55)
    std::string key;                     // the row's name in settings.ini (Remember Options): its English label (saveAs())
    bool remember = true;                // Remember Options keeps this row's value between sessions (noSave(): it doesn't)
    bool quiet = false;                  // Remember Options sets the value back without running fn (quietRestore())
    const char* newIn = nullptr;         // NEW tag (markNew()): shown while Kerosene is this version, until you've seen it
    const char* rememberAs = nullptr;    // Remember Options keeps it under this page's name (rememberUnder(): a row moved off it)
    bool adjustable() const { return type == Type::Toggle || type == Type::Int || type == Type::Float || type == Type::List; }
};

struct Menu {
    std::string title;
    std::string image;      // Pricedown title image name (Kerosene\titles\<image>.png), optional
    int tex = -2;
    std::vector<Item> items;
    std::function<void(Menu&)> rebuild;  // dynamic menus: run on enter and on ui::refresh()
    std::function<void(int)> onFocus;    // called when selected row changes (or menu opens/refreshes)
    std::function<void()> onLeave;       // called when leaving or closing this menu
    std::string filter;                  // search text for long lists
    bool remember = true;                // false: no row of this page is remembered (pages that save their own values)
    const char* newIn = nullptr;         // the page itself is new in this version: its links show NEW until it's opened
    const char* newInside = nullptr;     // a dynamic page with new rows (built only when opened): its links show the dot
    std::string rememberAs;              // Remember Options keeps its rows under this page's name (a page split out of
                                         // another, 0.11.0's reorganized menu: the values saved before still come back)

    Menu& action(std::string label, std::string desc, std::function<void()> fn);
    Menu& toggle(std::string label, bool* v, std::string desc, std::function<void()> onChange = {});
    Menu& integer(std::string label, int* v, int mn, int mx, int step, const char* fmt, std::string desc,
                  std::function<void()> onChange = {});
    Menu& real(std::string label, float* v, float mn, float mx, float step, const char* fmt, std::string desc,
               std::function<void()> onChange = {});
    Menu& list(std::string label, int* idx, std::vector<std::string> opts, std::string desc,
               std::function<void()> onChange = {});
    Menu& link(std::string label, int target, std::string desc, std::function<void()> before = {});
    Menu& info(std::string label, std::string desc, std::function<std::string()> value = {});
    Menu& exp();                       // marks the last item experimental (EXP badge)
    Menu& na();                        // marks the last item unavailable (N/A badge, does nothing)
    Menu& val(std::function<std::string()> v);  // right-hand text for the last item
    Menu& right(std::function<void()> fn, std::string hint = "Action");  // a second action for the last item, on Right
    Menu& noWrap();                              // the last item (a list) stops at its first and last option
    Menu& onEnter(std::function<void()> fn);     // the last item (a list): run fn on select, not on each change
    Menu& noSave();                              // the last item isn't remembered between sessions (Remember Options)
    Menu& quietRestore();                        // the last item comes back without its change code running (Remember Options)
    Menu& saveAs(std::string key);               // the last item's name in settings.ini, when its label is built or translated
    Menu& markNew(const char* version);          // the last item is new in `version` ("0.11.0"): a NEW tag until it's seen
    Menu& rememberUnder(const char* page);       // the last item is remembered under that page's name (it moved off it)
};

int create(const char* title, const char* image = nullptr);
Menu& get(int id);
void push(int id);
void pop();
void open();
void close();
bool isOpen();
void refresh();  // re-run the current menu's rebuild()
int menuCount();          // every page created so far (ids 0 .. menuCount() - 1)
// NEW tags (0.11.0): what you've seen, kept in settings.ini as "<version>:<ids>" (a new version starts with none seen).
std::string seenNewList();
void setSeenNewList(const std::string& list);
void markAllNewSeen();
int unseenNewCount();     // rows and pages of this version not seen yet (pages built so far)
void rebuildMenu(int id); // run a dynamic page's rebuild() now, so its rows exist (remember.cpp restores into them)
int currentMenu();
void textInput(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done);
bool textInputActive();

// Input as ViceHook reports it to plugins (keeps working while the game's input is blocked).
void onKeyboard(DWORD key, WORD repeats, BYTE scan, BOOL ext, BOOL alt, BOOL wasDown, BOOL isUp);
bool keyDown(int vk);
bool keyPressed(int vk);  // went down this frame
// Modifiers (Key Bindings' combinations, 0.11.0): held when a key was last pressed, held now, held with the key a
// capture got.
constexpr int kModCtrl = 1, kModAlt = 2, kModShift = 4;
int keyMods(int vk);
int modsNow();
int capturedMods();
std::string modsName(int mods);  // "Ctrl+Alt+"; "" for none

void tick(double now, float dt);  // input, navigation, menu drawing
struct PerfStats { float fps = 0.f; float frameMs = 0.f; float uiMs = 0.f; float drawMs = 0.f; };
const PerfStats& perfStats();
void drawPerfOverlay();
bool hidden();                    // clean recording mode: draw nothing
// Hide From Capture: ask Windows to leave ViceHook's overlay window (the menu, HUDs and visuals) out of screen
// capture (OBS display capture, screenshots, screen sharing) while you still see it. Windows 10 2004 or later.
// Re-applied every 2 s, as ViceHook can recreate the window.
void hideFromCapture(bool on);
int captureState();               // 1: hidden from capture, 0: off (or no overlay yet), -1: Windows refused (logged)

// Drawing helpers for HUD elements (fade-free, pixel-snapped).
float PX(float px);
float PY(float py);
float winAspect();  // width / height
void rect(float x, float y, float w, float h, uint32_t rgba);
void text(const std::string& s, float x, float cy, float size, uint32_t rgba, int align);
uint32_t accent();
uint32_t accent2();

struct Settings {
    float x = 0.030f, y = 0.070f, width = 0.250f;
    int accent = 5;             // Christmas (Limited), the holiday default
    bool showLogo = true;
    bool snow = true;           // Christmas (and themes with snow=1): falling snow in the banner
    float textNudge = 0.0f;
    bool experimental = true;   // allow features built on unverified natives
    bool cleanMode = false;     // clean recording: hide all Kerosene drawing and notifications
    bool showHints = true;      // footer key hints
    bool pricedown = true;      // page titles in Pricedown (Kerosene\pricedown letter images)
    bool animations = true;     // fade and highlight slide animations
    bool wrapNav = true;        // wrap from bottom to top and top to bottom
    int navSpeed = 0;           // 0 Normal, 1 Fast, 2 Instant repeat
    bool perfOverlay = false;   // compact FPS / frame-time HUD in the top-right corner
    std::string language = "en-US";  // locale file selected for the next plugin reload
    bool newTags = true;        // NEW tags on what's new in this version (0.11.0)
    int versionState = 0;       // the update check's answer (updates.cpp, not saved): 0 unknown, 1 up to date, 2 outdated
    int keys[16] = {};             // hotkeys by ui::Hotkey; 0: automatic (see hotkey()). Room to spare: Hotkey::Count is checked against it
    int pads[16] = {};             // their pad combos (two buttons, padCombo()); 0: none (the menu's: automatic)
};
extern Settings settings;

// Hotkeys, set in Settings > Hotkeys or settings.ini (menu_key, clean_key, ghost_key, noclip_key, first_person_key: a key
// name such as F6, or auto). Automatic: F7 / F8 / F9 / F11 / F5, but F6 / F10 / F9 / F11 / F5 under darner, which uses F1-F3,
// F7 and F8 itself, and F5 / F8 / F4 / F11 / F12 under larp, which uses F6, F7, F9 and F10 (GIMZZY's build F2 too). A key
// the emulator uses can't be a hotkey; an automatic key that one you picked has moves to a spare one.
// Vodka uses F5-F10 (and is told apart from larp by vodka.exe, or vodka-launcher.exe beside an older larp.exe), so
// its automatic keys are F4 / F3 / F2 / F11 / F12.
// MiniXS (MiniXS.exe, a fork of larp with its mods in %LOCALAPPDATA%\larp\mods) runs as larp, with larp's keys; it
// also uses F1 (its menu, with F10) and F3 (its performance panel), so those can't be hotkeys there either.
// Waypoint, UndoTeleport, AutoDrive: 0.11.0 (akarakalp's #92, #94), no automatic key. VehicleJump: 0.11.0 (Gamen0ut's
// #72), no automatic key either (#72's F3 under larp is larp's clean recording key since 0.10.2). RestoreCharacter:
// 0.11.0 (issue #41), Model Changer > Restore Original Character, no automatic key.
// ReloadPlugins (0.11.0): ViceHook's plugin reload. Its key is ViceHook's own (Insert unless changed; kept in ViceHook.ini
// beside ViceHook.dll, which a ViceHook from 0.11.0 on lets Kerosene change: OptiScaler's overlay is on Insert too), its
// pad combo Kerosene's (settings.ini reload_plugins_pad).
enum class Hotkey : uint8_t { Menu, CleanMode, Ghost, Noclip, FirstPerson, Waypoint, UndoTeleport, AutoDrive, VehicleJump,
                              RestoreCharacter, ReloadPlugins, Count };
int hotkey(Hotkey h);                       // the key in effect
int autoHotkey(Hotkey h);                   // the automatic key on this emulator
const char* hotkeyLabel(Hotkey h);          // "Open / Close Menu"
const char* hotkeyIniKey(Hotkey h);         // "menu_key"
std::string keyName(int vk);                // "F6", "Page Up"; "" for a key that can't be a hotkey
int keyFromName(const std::string& name);   // keyName's inverse (case ignored; also 0x75); 0 if unknown
bool reservedKey(int vk, std::string* who); // used by the emulator or ViceHook: who says by what; can't be a hotkey
// ViceHook's own keys (0.11.0, ViceHook 0.3.3's getHookKey / setHookKey; VH_KEY_CONSOLE 0, VH_KEY_RELOAD 1): the key in
// effect (` and Insert with an older ViceHook, which can't change them), 0 for none.
int vhKey(int which);
bool vhKeysChangeable();                    // this ViceHook.dll can change them (and reload on request)
bool vhSetKey(int which, int vk);           // false: this ViceHook can't, or refused it
bool vhReload();                            // ViceHook reloads every plugin after this frame (Kerosene too); false: can't
enum class Layer : uint8_t { Victory, Darner, Larp, Vodka };
Layer layer();                              // the layer the game runs in, by its program's name
bool underDarner();                         // the game runs in darner (not VIctory)
bool underMiniXS();                         // the game runs in MiniXS (layer() is Larp then)
const char* layerName();                    // "VIctory", "darner", "larp (CNF)", "MiniXS (larp)", "Vodka"
// The next key pressed goes to `done` (0: Esc, cancelled), not to the menu. Runs on the UI fiber. Two pad buttons held
// together go to it too, as kPadCaptured | their bits (B alone, pressed and let go, cancels).
void captureKey(std::function<void(int)> done);
bool capturingKey();
// A key capture's answer (0.11.0): Esc gives kCaptureClear (no key: a hotkey goes back to automatic, or to none where it
// has no automatic key); Backspace, - or B alone gives 0 (cancelled, nothing changes). Esc never reaches the game (no
// pause menu): every key is kept from it while a key is being picked, and Esc until it's let go.
constexpr int kCaptureClear = 0x20000;
// Key Bindings (keybinds.cpp, 0.11.0, from Gamen0ut's #109). captureAnyKey: as captureKey, but any key bindKeyName names
// (every hotkey key, Space, Tab, Insert, W A S D, numpad 1 3 7 too), with the modifiers held (capturedMods()).
// pickRow: the next Enter / A on a row (a link goes into its page as usual) gives its page and index to `done` instead
// of running it; closing the menu cancels. runRow: runs a row from outside the menu as the menu would (action, switch,
// list: its next option, number: its next step, link: the menu opens on its page); false for a row that can't be run.
void captureAnyKey(std::function<void(int)> done);
std::string bindKeyName(int vk);              // "E", "Space", "F6"; "" for a key a binding can't use
int bindKeyFromName(const std::string& name); // bindKeyName's inverse (also 0x45); 0 if unknown
void pickRow(std::function<void(int, int)> done);
bool pickingRow();
void cancelPick();
bool runnable(const Item& it);
bool runRow(int menu, int index);
std::string pageName(int id);                 // a page's name for settings.ini: its image name, else its title
// Pad combos (0.11.0): a hotkey on a pad is two buttons held together (one held, the other pressed), as the menu's
// RB + d-pad left: every single button already does something in the game. Buttons are XInput's bits, from every pad
// Kerosene reads (util::padState: XInput, the layer's SDL through ViceHook, and PlayStation / Switch pads from HID),
// plus LT 0x0400 and RT 0x0800 (unused by XInput).
constexpr int kPadCaptured = 0x10000;
constexpr int kPadLT = 0x0400, kPadRT = 0x0800;
int padCombo(Hotkey h);                       // the combo in effect: the one you picked; the menu's is RB + d-pad left until then; 0 none
std::string padComboName(int combo, bool forIni = false);  // "RB + Left" in the labels of the pad in use; "RB+Left" for settings.ini
int padComboFromName(const std::string& s);  // padComboName's inverse (settings.ini names); 0 unless two known buttons
bool reservedPad(int combo, std::string* who);  // a combo another mod uses (ViceMenu: RB + d-pad right)
bool padComboHeld(int combo);                 // both buttons down now
bool padComboPressed(int combo);              // ... and the second went down this frame (not while typing or picking a key)
bool hotkeyPressed(Hotkey h);                 // its key or its pad combo went down this frame (not while typing or picking a key)
bool captureLonePad();                        // picking a key: a single pad button was pressed and let go (hold it, press another)
// Themes: the built-in ones (kAccentNames, by settings.accent 0..kAccentCount-1), then every
// Kerosene\themes\*.ini file, in name order. settings.accent indexes this combined list.
std::vector<std::string> themeNames();
int themeCount();
std::string themeFile(int idx);           // "" for a built-in theme
int themeByFile(const std::string& file); // -1 if that file isn't there
int reloadThemes();                       // re-scan themes\ (also done whenever the menu opens); returns how many
extern const char* const kAccentNames[];
extern const int kAccentCount;
extern const int kChristmasAccent;
}  // namespace ui

// ============================================================================================
//  features on the engine (no hook types in their API)
// ============================================================================================
namespace bodyguards {
int buildMenu();
void tick(double now);
bool isBodyguard(const engine::Handle& e);
void spawnSquad(int n);
void dismissAll();
void logState();
void labTrace(bool on);  // lab bg trace on|off: what each guard does in a fight, in ViceHook.log
  // lab: each guard's group, relationship, distance, combat state
}  // namespace bodyguards
namespace peds {
std::string nameOf(uint64_t key);  // model name if it's in the lists, else "0x..."
}  // namespace peds
// Speedometer: the speed of the vehicle you're in, on screen (speedometer.cpp).
namespace speedometer {
void load();       // settings.ini: speedo_on, speedo_units, speedo_pos
int buildMenu();   // linked from Vehicle
void tick(double now);
void draw();
bool enabled();
}  // namespace speedometer
// Visuals: ped and vehicle ESP, waypoint marker, crosshair, radar, info panel (visuals.cpp).
namespace visuals {
void load();       // settings.ini: vis_*
int buildMenu();
void tick(double now);
void draw();
void reset();      // Turn Everything Off / Unload: every visual off, Hide From Capture off
void dumpMinimap();  // lab mmdump: what Game Minimap Blips sees (every police ped, and the counts) to ViceHook.log
}  // namespace visuals
