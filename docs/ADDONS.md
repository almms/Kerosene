# Kerosene addons

An **addon** adds its own pages and options to Kerosene's menu. It's a separate `.asi` file, made by you or someone
else, that sits next to `Kerosene.asi`; its pages show under **Addons** on the main menu (above Settings, once an addon is loaded), beside Kerosene's own. Addons
work in Kerosene 0.10.0 and later (addon API 1.1). The addon API, its examples and its test are by
[NaVAWU](https://github.com/NaVAWU) ([pull request #30](https://github.com/ACDevkit/Kerosene/pull/30)).

This page has three parts: [using addons](#using-addons) (installing one, switching it on and off),
[making one](#make-your-first-addon) (a complete first addon in a few minutes, then the common building blocks), and
[how it works](#how-it-works) with the full reference. For Kerosene itself, see the [README](../README.md).

> **Only install addons you trust.** An addon is native code running inside the game, like any other plugin in your mods
> folder. Kerosene catches an addon that crashes and switches it off, but it can't stop an addon that sets out to do harm.

## Using addons

### Install an addon

1. Copy the addon's `.asi` file into your **mods folder**, next to `Kerosene.asi` and `ViceHook.dll`:
   - VIctory, foxhound and Ocean Drive: `%LOCALAPPDATA%\victory\mods`
   - darner: `%LOCALAPPDATA%\darner\mods`
   - larp (CNF), GIMZZY's build and larp-amd: the `mods` folder in larp's own folder
   - Nerr: `Nerr-Windows-x64\runtime\mods` (not Nerr's `runtime\mods\Menyoo` folder)
   - Vodka: the `mods` folder beside `vodka.exe`
   - MiniXS: `%LOCALAPPDATA%\larp\mods`
2. Start the game, or press **Insert** in game (ViceHook's reload key, unless you moved it in Kerosene's Settings > Hotkeys >
   Reload Plugins): ViceHook reloads every plugin, the new one included. (ViceHook only
   loads plugins at those two moments, so a file copied in while the game runs waits until then.)
3. Open the menu and go to **Addons**. Each addon is listed by name: select it to open its pages. A corner message
   (*Addon loaded: ...*) also says when one starts.

To remove an addon, delete its `.asi`. Whatever it saved is in `mods\Kerosene\addons\<its id>\`: delete that folder too
to forget its settings. Updating Kerosene (with `install.bat` or by hand) leaves your addons and their folders alone.

### Addon Settings

**Settings > Advanced > Addon Settings** has everything about addons. Your choices are saved in `Kerosene\settings.ini`.

| Row | What it does |
|---|---|
| **Addons Enabled** | Master switch. Off: every addon is stopped, and none is started |
| **Save Addon Values** | Lets addons remember their settings between sessions (in their folder under `mods\Kerosene\addons`). Off: every addon starts from its own defaults |
| **Rescan Addons** | Looks for new addons now (Kerosene also looks at start, after 5 and 30 seconds, then every 2 minutes) |
| **Limits** | How much one addon may use: jobs, items, pages, events, notifications, log lines, list entries |
| **Fault Limit**, **Fault Window** | How many crashes, in how many seconds, switch an addon off (3 in 30 s) |
| **Slow Callback Warning** | Writes a line to `ViceHook.log` when an addon takes longer than this (5 ms) |
| one row per addon | Switches it on or off. **Status** below it says *Active*, *Off*, *Faulted* (switched off after crashing), *Failed* (it refused to start) or *Gone* (its file was unloaded); **Last error** says what went wrong |

An addon you switch off stays off, even after a restart, until you switch it on again. Switching it on starts it
fresh. *Settings > Turn Everything Off* tells addons to switch their effects off too.

### If an addon doesn't show up

Open `ViceHook.log` (next to `ViceHook.dll`) and look for lines starting with `addon `.

| You see | Meaning |
|---|---|
| nothing | The file isn't in the same folder as `Kerosene.asi`, the game hasn't been restarted (or **Insert** pressed) since you copied it, it's a 32-bit build, or it isn't a Kerosene addon (it doesn't export `kerosene_addon_info` and `kerosene_addon_init`) |
| `exports kerosene_addon_init but not kerosene_addon_info` | The addon is broken: the second export is missing (in C++ both must be inside `extern "C"`) |
| `rejected` | It was made for an addon API this Kerosene doesn't have, its `id` is empty or invalid, or another loaded addon already uses that id |
| `found, switched off` | You (or the master switch) switched it off: switch it on in *Addon Settings* |
| `kerosene_addon_init returned N, so it is switched off` | It refused to start (or crashed while starting): *Addon Settings* shows it as *Failed* |
| `loaded, N page(s)` | It works; its pages are under **Addons** |
| `faulted in <call> (access violation)` | It crashed in that call; three crashes in 30 seconds switch it off |
| `took ... ms` | One of its calls was slow (the addon keeps running) |

## Try the examples

The Kerosene source has two example addons in `examples\`. Each folder has a `build.bat`: double-click it and it builds
the `.asi` next to it. You need the same as for building Kerosene: Visual Studio 2022 or newer (Community is free) or
the Build Tools, with the **Desktop development with C++** workload. Then install the `.asi` as above.

- **Example Addon** (`examples\example-addon`, builds `ExampleAddon.asi`): one of each kind of row, a counter that
  runs every frame, settings that are kept between sessions (change *Speed*, wait a moment, press **Insert**: it's still there),
  an **Events** page that lists what Kerosene tells it (spawn a car or teleport, then look), a car added to the
  Vehicle Spawner (*Example Addon: Examples > buffalo*), and **More > Crash This Addon**, which crashes it on purpose:
  the third crash within 30 seconds switches it off, and *Addon Settings* shows the error and switches it back on.
- **Chaos Addon** (`examples\chaos-addon`, builds `ChaosAddon.asi`): while **Chaos Mod** is on, a random effect hits
  you every 30 seconds (low or zero gravity, slow motion or fast forward, a launch into the air, an explosion ahead,
  midnight or noon, invisibility, a full heal or low health); most last a short while and undo themselves. A bar at
  the top of the screen counts down to the next one. You can pick which effects are in, change the timing, or fire one
  by hand. *Turn Everything Off* stops it. Meant for offline story mode. It's the example of an addon that changes the
  game itself, so it builds against the ViceHook SDK that ships with Kerosene in `sdk\vicehook`.

## Make your first addon

### 1. Write it

You need one file from Kerosene: `include\kerosene_addon.h`. Make a folder with a copy of it and a file `hello.cpp`:

```cpp
#include "kerosene_addon.h"

#include <stdio.h>

static const KeroseneApiV1* g_api;
static int g_count;

static void onPress(void*) {
    char text[64];
    snprintf(text, sizeof text, "Pressed %d time(s)", ++g_count);
    g_api->notify(g_api->context, text);
}

extern "C" {
KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = KEROSENE_ADDON_ABI_MINOR;
    snprintf(out->id, sizeof out->id, "example.hello");
    snprintf(out->name, sizeof out->name, "Hello");
    snprintf(out->version, sizeof out->version, "1.0");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    if (api->abi_major != KEROSENE_ADDON_ABI_MAJOR) return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    const KeroMenu page = api->menu_create(api->context, "Hello");
    api->add_action(api->context, page, "Press Me", "Shows a message.", onPress, nullptr);
    return KEROSENE_OK;
}
}
```

That is a whole addon. `kerosene_addon_info` says who it is (the `id` must be yours alone, for example
`io.github.you.hello`), and `kerosene_addon_init` builds its page: the first page an addon makes is its entry under
**Addons**.

### 2. Build it

Open the **x64 Native Tools Command Prompt for VS** (in the Start menu), go to your folder and run:

    cl /nologo /std:c++17 /O2 /EHsc /MT /LD hello.cpp /Fe:Hello.asi /link /NOLOGO

This makes `Hello.asi`, a 64-bit DLL. `/MT` puts the C runtime inside it, so players don't need to install anything.
Easier still: copy `examples\example-addon\build.bat` into your folder and replace `example_addon` and `ExampleAddon`
in it with your own names (`hello`, `Hello`); then double-clicking it builds your addon. The addon links to nothing from
Kerosene or ViceHook: the header is all it needs. Any compiler that makes a 64-bit Windows DLL works, and so does C.

### 3. Run it

Copy `Hello.asi` next to `Kerosene.asi`, start the game (or press **Insert**), and open **Addons > Hello > Press Me**.
While you work on it, change the code, build, and press **Insert** in game to load the new version.

### 4. Add more

Every call takes `api->context` first (`c` below). Rows take a function Kerosene calls when the row is used, and a
`user` pointer it passes back to that function. Kerosene keeps the value of a switch, number or list itself and calls
your function whenever it changes, so your function only has to react. The functions go at the top of your file:

```cpp
static bool g_glow;
static int g_power = 3, g_mode;
static double g_seconds;

static void onGlow(void*, int32_t on) { g_glow = on != 0; }
static void onPower(void*, int32_t v) { g_power = v; }
static void onMode(void*, int32_t i) { g_mode = i; }
static void showTime(void*, char* out, uint32_t cap) { snprintf(out, cap, "%.0f s", g_seconds); }
static void onTick(void*, double dt) { g_seconds += dt; }        // every frame: quick work only, never WAIT
static void spawnThings(void*) { /* natives and WAIT are fine here */ }
static void onSpawnPress(void*) { g_api->post_job(g_api->context, "Spawning things", spawnThings, nullptr); }
static void onEffectsOff(void*, const KeroEventV1*) { g_glow = false; }
```

and the rows go in `kerosene_addon_init`:

```cpp
void* c = api->context;
const KeroMenu page = api->menu_create(c, "My Addon");

// A switch (starts off).
api->add_toggle(c, page, "Glow", "Makes things glow.", 0, onGlow, nullptr);

// A number from 1 to 10 in steps of 1, shown as "3 x", kept between sessions.
const KeroItem power = api->add_int(c, page, "Power", "How strong.", 3, 1, 10, 1, "%d x", onPower, nullptr);
api->item_set_saved(c, power, 1);

// A list of choices.
static const char* const kModes[] = {"Calm", "Wild"};
api->add_list(c, page, "Mode", "Pick one.", kModes, 2, 0, onMode, nullptr);

// A button whose work has to wait for the game (loading a model, spawning): it runs as a job on Kerosene's worker.
api->add_action(c, page, "Spawn Things", "Spawns things.", onSpawnPress, nullptr);

// A second page, linked from the first, with a heading and a row of live text (keep that function fast: it runs
// every frame while the row is on screen).
const KeroMenu more = api->menu_create(c, "More");
api->add_link(c, page, "More", "Everything else.", more);
api->add_header(c, more, "Status");
api->add_info(c, more, "Running For", "How long the addon has run.", showTime, nullptr);

// A function that runs every frame.
api->register_tick(c, onTick, nullptr);

// Be told when the player uses Settings > Turn Everything Off.
api->subscribe(c, KEROSENE_EVENT_EFFECTS_OFF, onEffectsOff, nullptr);

// Add a car to Kerosene's Vehicle Spawner: it shows under "<your addon's name>: My Cars".
api->add_data(c, KEROSENE_DATA_VEHICLE, "My Cars", "buffalo", 0);
```

To change the game itself, call natives from the ViceHook SDK (`sdk\vicehook\inc\natives.h`, as Chaos Addon does) in
your tick or your jobs. `examples\example-addon\example_addon.cpp` uses nearly every call there is.

### Tips for a good addon

- Pick an `id` that is yours alone, such as `io.github.you.name`, and never change it: it names your data folder and
  your saved values, and two addons with the same id can't both load.
- Set `abi_minor` to the newest API you use. For a call added after 1.0, check `KEROSENE_API_HAS(api, field)` first, so
  the addon still loads on an older Kerosene.
- Keep your state in your own variables, and show a change you make from code with `item_set_*` (those calls don't
  call your function back).
- Quick work goes in the tick, anything that must `WAIT` in a job. Never `WAIT` in a tick or a row's function.
- Put anything that changes the game behind a switch that starts off, and switch it off on
  `KEROSENE_EVENT_EFFECTS_OFF`.
- An overlay you draw yourself should draw nothing while `get_state` says clean recording mode is on.
- Write files only in your own data folder (`get_data_dir`), nowhere else in `mods\Kerosene`.
- Labels, descriptions and list options go through Kerosene's translation lookup like its own: with a language other
  than English, text that is exactly one of Kerosene's own strings ("Status", "Speed") shows translated, anything else
  as you wrote it.
- Don't build Kerosene's own source into an addon: a plugin that contains Kerosene's code is taken for a second copy of
  Kerosene and stopped.

## How it works

```
ViceHook loads your .asi        (game start, or Insert)
        |
Kerosene finds it               its module scan: plugins in Kerosene's folder that export kerosene_addon_info
        |                       and kerosene_addon_init (at start, after 5 s and 30 s, then every 2 minutes)
        v
kerosene_addon_info             your id, name, version and API version; checked (API, a valid id nobody else uses)
        |
        v
kerosene_addon_init(api)        you get the table of functions and build your pages; your first page is listed
        |                       under Addons
        v
running                         Kerosene draws your rows and keeps their values; on a change it calls your
        |                       function. Your tick runs every frame, jobs on the worker, events as they happen
        v
kerosene_addon_shutdown         when it's switched off or Kerosene is unloaded; switched on again, init runs again
```

- **Who does what.** Kerosene owns the menu: it draws your pages with its own look and theme, handles keys and the pad,
  and remembers each row's value. Your addon owns its behaviour: Kerosene calls your functions and you do the work.
  Nothing on a page points into your addon's memory, so a page can change while it is open.
- **Where your code runs.** Every function Kerosene calls (`kerosene_addon_info` and `_init`, row functions, the tick,
  events) runs on Kerosene's menu fiber and must return quickly. A job runs on Kerosene's worker fiber, where
  it may `WAIT` for the game. Both are ViceHook script fibers, so natives can be called from either.
- **The guard.** Every call into an addon is guarded. A crash or exception is caught and logged, and the addon keeps
  running; the third one within 30 seconds switches it off and saves it as off, and the player is told. A slow call is
  logged but never stopped.
- **Limits.** Everything an addon can pile up is limited, and the player can change each limit in *Addon Settings >
  Limits*: pending jobs (8; addons together never take the last 8 of the worker's 32 places, which stay Kerosene's),
  rows shown on a page (128), pages (32), event subscriptions (32), events waiting for delivery (64), one notification
  per 400 ms and 40 log lines per 10 s, and 2,000 list entries of each kind. A call over a limit fails (it returns 0,
  or `KEROSENE_QUEUE_FULL` for jobs) and a line is logged once.
- **Handles.** A page (`KeroMenu`) or row (`KeroItem`) handle is a number that is only valid for your addon, until it
  stops; build everything again in `kerosene_addon_init`. A removed row's handle is never reused.
- **Going away.** Switching an addon off calls its `kerosene_addon_shutdown` and hides its pages; switching it on
  calls `kerosene_addon_init` again (`api->init_reason` is `KEROSENE_INIT_REENABLED`). If its file is unloaded,
  Kerosene notices within a second. Don't call Kerosene from `DllMain`: when you want to stop, call `unregister_addon`.

## Reference

The exact signature and limits of every call are in `include\kerosene_addon.h`.

### Exports

| Export | |
|---|---|
| `kerosene_addon_info` | Required. Fill in a unique `id` (letters, digits, `.`, `_` and `-`), a `name`, a `version`, and the API version you were built for |
| `kerosene_addon_init` | Required. Called on the menu fiber with the API table: build your pages here. Return `KEROSENE_OK`, or anything else to refuse to start |
| `kerosene_addon_shutdown` | Optional. Called before the addon is stopped: undo what it changed in the game |

### Calls

| Call | |
|---|---|
| `menu_create`, `menu_set_visible` | a page of yours; hide or show one (a hidden first page leaves you without an entry under Addons) |
| `add_action`, `add_toggle`, `add_int`, `add_float`, `add_list`, `add_link`, `add_info` | the rows: a button, a switch, numbers, a list of choices, a link to another of your pages, live text |
| `add_header` | a heading on a page (an empty label gives a separator line) |
| `add_text_input`, `item_set_text` | a row that opens a text prompt; your function gets what the player typed |
| `item_set_label`, `item_set_description`, `item_set_badge` | change a row's text, or mark it EXP or N/A |
| `item_set_toggle`, `item_set_int`, `item_set_float`, `item_set_list` | change a row's value from code (your function isn't called) |
| `item_set_visible`, `item_remove` | hide or remove a row |
| `menu_clear` | removes every row of a page at once: rebuild a list that changes (nearby peds, say) with it. Old row handles stop working |
| `item_set_saved` | keeps a row's value between sessions (see below) |
| `register_tick` | a function that runs every frame (one per addon; null removes it) |
| `post_job` | runs a function on the worker fiber, where it may `WAIT` |
| `subscribe`, `unsubscribe` | events (see below) |
| `get_state` | flags: `KEROSENE_STATE_MENU_OPEN`, `KEROSENE_STATE_CLEAN_MODE`, `KEROSENE_STATE_HIDDEN_FROM_CAPTURE` |
| `get_data_dir` | your own folder, `mods\Kerosene\addons\<id>\`, made if missing: keep your files there |
| `add_data`, `add_location` | add a vehicle, ped, scenario or location to Kerosene's lists (see below) |
| `notify`, `log` | a corner message; a line in `ViceHook.log`, tagged with your id |
| `unregister_addon` | stop being called, now |

A number's `fmt` is one printf conversion (`%d` or `%i`; for a float `%f`, `%g` or `%e`) with flags, a width and a
precision of up to two digits each, and any text or `%%` around it: `"%d s"`, `"%d%%"`, `"x%.1f"`. Anything else shows
as `%d` / `%.2f`. Text is cut at fixed lengths: ids 64 characters, labels and list options 96, descriptions 512, typed
text 128; a list has at most 128 options. A page takes 4,096 rows between two `menu_clear` calls, removed ones included.

### Saved values

Call `item_set_saved(ctx, item, 1)` right after creating a switch, number, list or text row and Kerosene keeps its
value in `values.ini` in your data folder. Next session the saved value replaces the one you created the row with, and
your function is called with it on the next frame (not inside `kerosene_addon_init`). Rows are saved under
"page title/label", so give saved rows labels that are unique on their page and don't rename them. The player can turn
this off with *Addon Settings > Save Addon Values*; then every row starts from your own default.

### Vehicles, peds, scenarios, locations and themes

An addon can add models to the spawner and the model changer, scenarios to the NPC Inspector, places to Locations and
themes to *Settings > Appearance > Accent Color*, in two ways: files in its data folder (`mods\Kerosene\addons\<id>\`), or
`add_data` and `add_location` calls. The files use the same formats as Kerosene's own:

- `vehicles.txt` and `peds.txt`: `category|model name` or `category|model name|0xKEY`
- `scenarios.txt`: `Label|0xHASH` or `Label|scenario_name`
- `locations.txt`: `id|x|y|z|region|district|category|flags|name|area` (the format of Kerosene's own `locations.txt`).
  Ids are prefixed with your addon id, so they can't clash; `add_location` does the same from code.
- `themes\*.ini`: theme files as described in `themes\README.txt`, with their images next to them. They appear in
  *Settings > Appearance > Accent Color* as *`<addon name>: <theme name>`*; up to 50 per addon.

Models and places appear under the category *`<addon name>: <category>`* (*Other* when there is none), so they never
mix with Kerosene's own or replace them. Kerosene checks every added model like its own and hides the ones the game
rejects. A 4th column (a vehicle setup) is ignored in addon files. Everything an addon added goes away when it is
switched off or stops. At most 2,000 of each kind per addon (*Addon Settings > Limits > Max Data Entries*).

### Events

An addon can be told when something happens, instead of checking every frame. `subscribe(ctx, type, fn, user)`
returns a handle (0 on failure), `unsubscribe(ctx, handle)` drops it.

| Event | Data |
|---|---|
| `KEROSENE_EVENT_MENU_OPENED`, `_MENU_CLOSED` | none |
| `KEROSENE_EVENT_ENTITY_SPAWNED` | `KeroEntitySpawnedV1`: kind (ped or vehicle), model key, entity reference. Only for peds and vehicles Kerosene creates (not the ped made for the player's own body on a model change: that is `PLAYER_MODEL_CHANGED`) |
| `KEROSENE_EVENT_PLAYER_MODEL_CHANGED` | `KeroModelChangedV1`: old and new model key (the model changer, and going back) |
| `KEROSENE_EVENT_EFFECTS_OFF` | none: *Turn Everything Off* was used; switch off what your addon applies |
| `KEROSENE_EVENT_DATA_RELOADED` | none: *Reload Data Files* finished |
| `KEROSENE_EVENT_TELEPORTED` | `KeroTeleportedV1`: where the player was put (x, y, z) and whether it is water |
| `KEROSENE_EVENT_CLEAN_MODE_CHANGED` | `KeroCleanModeV1`: clean recording mode switched on or off |

Events are only news: an addon can't cancel or change what happened. They arrive on the menu fiber after the action
that caused them, in the order of the Addons page. The data is valid during the call only, so copy what you need; an
entity may stop existing later. A crash in an event function counts like any other.

### Settings in settings.ini

Everything in *Addon Settings* is saved in `Kerosene\settings.ini`: `addons_enabled`, `addon_save_values`,
`addon_fault_limit` (1-10), `addon_fault_window` (5-120 s), `addon_slow_ms` (0-50, 0 is off), `addon_job_cap`,
`addon_max_items`, `addon_max_pages`, `addon_max_subscriptions`, `addon_max_events`, `addon_notify_ms`,
`addon_log_lines`, `addon_max_data`, and `addon_disabled=id,id` (the addons you switched off). Values outside the
allowed range are brought back into it when the file is read.
