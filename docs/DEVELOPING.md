# Developing Kerosene

How Kerosene is built and where its data comes from. For install and use, see the [README](../README.md).

## Data files (`mods\Kerosene\`)

| File | |
|---|---|
| `vehicles.txt`, `peds.txt` | `category|model name` (optional `|0xKEY`). Missing files fall back to a built-in copy. A vehicle's optional 4th column is a version: `name=Police Lowline;presets=0x25A217E7,...` (the game's presets, the next one each spawn; `research/vehicles/NOTES.md`) |
| `vehicles_captured.txt` | vehicles added with Add Current Vehicle to List: `Captured|model|0xKEY|preset=0x...;items=0x...,...;kind=police` (0.9.2; older ones may still be at the end of `vehicles.txt`) |
| `bookmarks.txt` | `name|x|y|z|heading` |
| `loadouts.txt` | your loadouts: `name|weapon hash,weapon hash,...` (hex), written by Weapons > Loadouts |
| `scenarios.txt` | `Label|0xHASH` for NPC scenarios |
| `settings.ini` | menu position, colours, hotkeys (`menu_key`, `clean_key`, `ghost_key`, `noclip_key`, `first_person_key`), First Person in vehicles (`first_person_vehicles`), Christmas snow on / off (`snow`), noclip speed and transparency, the selected theme (`theme_file`), speedometer (`speedo_*`), Visuals (`vis_*`), experimental lock, the freecam camera hash once found, and the pads (0.10.2): `pad_game_filter=0` (the game's GameInput isn't filtered while the menu is open) , `pad_emulation=0` (a pad the layer doesn't read isn't shown to it as an Xbox pad; `=2`, 0.11.0: shown even when the layer's program has its own reader for that kind) and `menu_keys_only=0` (the open menu keeps the whole keyboard from the game, not only its own keys), `keyboard_driving=0` (W and S aren't added as the throttle and brake in the driver's seat), and Remember Options (0.11.0): `remember_options=0` switches it off (on when missing), and each remembered row is `remember.<page>.<row>=<value>` (the page's title image id or English title, the row's English label; a list as `index\|option text`), Key Bindings (0.11.0, Gamen0ut's #109): `keybind.N=<[Ctrl+][Alt+][Shift+]key or none>\|<pad combo or none>\|<when: 0 always, 1 on foot, 2 in a vehicle>\|<keep from game 0/1>\|<page id name>\|<row's English label>\|<page's English title>` (#109's `key\|when\|keep\|title\|row` is read too), hotkeys set to no key as `none` (0.11.0, Esc on the row; never `menu_key`), and `reload_plugins_pad` (Reload Plugins' pad combo; its key is ViceHook's, in `ViceHook.ini` beside `ViceHook.dll`: `[keys] reload_key=Insert`, `console_key=`, a key name, `0x2D` or `none`) |
| `banner.png` | header logo; `titles\<menu>.png` (1024x128, transparent) adds per-menu title art. `pricedown\` holds the heading letters |
| `outfits.ini` | saved Wardrobe outfits: `jason_N` / `lucia_N` = worn item ids (hex) and `live:ID` for live-look pieces; `slot.N` = `<model name>|<outfit>`, ten outfits of any model: `look:N` (its character look), `LO:HI` piece keys, `-ID` look pieces not worn, `?ID` pieces that can't be saved (0.10.0; `model.<model name>_N` entries from earlier 0.10.0 builds move into free slots); 0.11.0: after either kind, `=item:category[:key lo:key hi:gender]` for every piece worn when it was saved (put back 1:1), `wear:<model>:<look>` on a story outfit saved in Wear Their Look; `count.slots` / `count.jason` / `count.lucia`: how many slots each list has (15 at first, Add More Slots adds 5) |
| `bodyshape.ini` | Body Shape (0.10.0): `jason.` / `lucia.` + `body.<control>`, `size`, `face.<slider>`, `fit.<slider>`, `bounce.<slider>` (percent, or cm for fit), `stand=0` when Stand Straight When Taller is off, and each character's own values (`base.<control id>`, `own_size`), read once; only what differs from the start is written |
| `locations.txt` | the 1,414 named places of Locations (region, district, category, flags); add your own lines |
| `locations_fixes.txt` | exact spots saved with Locations > Fix Last Location (they also calibrate the rest) |
| `themes\*.ini` | custom themes (colours, sizes, PNG images, frame, effects); see `themes\README.txt` |
| `locales\*.ini` | translations (0.10.0, by xuanwoa): `zh-CN.ini` is Simplified Chinese, `en-US.ini` the English key list translators work from; see [TRANSLATING.md](TRANSLATING.md) |
| `look_items.ini` | the pieces of each look of a model, learned by Saved NPCs (0.10.1): `<model key hex>.<look> = item,item,...`; delete it to learn them again |
| `saved_character_looks.ini` | Model Changer > Saved Character Looks (0.10.1, from woxa99's pull request #20): `<model key, 16 hex digits>.<look> = 1`, one line per starred look, 150 at most |
| `saved_npcs.ini` | Model Changer > Saved NPCs (0.10.1): `npc.N` = `<model name>|<outfit>`, the outfit written as in `outfits.ini`'s `slot.N` (empty after the bar: the model's own look), N 1 to 20; since 0.11.0 the outfit also has its 1:1 list (`=` entries), and `count` is how many slots there are (20 at first, Add More Slots adds 10) |
| `state.ini` | runtime state used after a hot reload: the freecam camera, noclip and your bodyguards; your hidden story character while you're another ped (`original_ped`, `original_borrowed` when it's an NPC you took over, and `original_session`, the run of the game the ped reference was written in, 0.10.1); since 0.11.0 who you left across game runs (`away`, `original_char`), the bodies Jason and Lucia were seen in (`story_model.<character>`) and the models Kerosene put you in (`became_models`), so Restore Original Character works after a restart |
| `wear_look.ini` | Wear Their Look (0.11.0): per lead (`jason_` / `lucia_`) the look worn (`_model`, `_look`, `_on`), `keep`, `match`, `mode`; the way back: `_guard` (has worn a look), `_donor` / `_donor_model` / `_donor_look` (the look's own pieces, read off a hidden ped), `_base` (body pieces every ped of the lead's model has), `_before` (every piece worn when the first look went on, `item:category[:key lo:key hi:gender]`), `_restored`, `_self` (as last seen without the look) |

### Exact categories from your game files

Needs Python 3 and [vicerpf](https://github.com/0x000NULL/vicerpf):

```
python tools\extract_models.py "D:\path\to\your GTA VI folder" --out "%LOCALAPPDATA%\victory\mods\Kerosene"
```

Then *Settings > Advanced > Reload Data Files* (or restart).

## How it's organised

`src/version.h` (version), `core.h` (the hook-free core: `util` / `jobs` / `models` / `ui`), `engine.h` (what
features need from the game, in Kerosene's own types), `engine_vicehook.cpp` (the only place engine calls become
ViceHook natives), `builds/` (numbers that belong to one game build, picked at runtime), `kerosene.h` (core + the
hook, for files not yet moved), one file per feature area, `i18n.cpp` (translations: `i18n::tr` for menu text, `i18n::name` for data names;
0.10.0, by xuanwoa), `addons.cpp` (the addon API of `include/kerosene_addon.h`: other plugins' pages under Addons,
`docs/ADDONS.md`; 0.10.0, by NaVAWU), `bodyshape.cpp` (Wardrobe > Body Shape: body controls, size and a
hook on the game's skeleton posing for face, fit, bounce and standing; 0.10.0, from the Modmee Character Editor, KLVS
and Z-ROX), `keybinds.cpp` (Settings > Key Bindings: any key, combination or pad combo runs a menu row with the menu
closed, through `ui::pickRow` / `ui::runRow`; 0.11.0, from Gamen0ut's #109), `main.cpp` (entry, two script fibers). Features on the
engine can't call natives at all; `src/ENGINE.md` explains moving a feature, adding a build or swapping the hook,
and `python tools/check_layers.py` shows how far the move has got. Slow work (spawning, model loading, ground
probing) runs on a second fiber so the menu never freezes. `tests/sim` runs the whole plugin against a
simulated game and checks every native call's cell count against the NativeDB (`tests/sim/run_sim.sh`). It also
plays the game's side of the issues it guards: a second start of the plugin (#9), a sinking spawn and parked cars (#8),
combat, damage and relationship groups for the bodyguards (#10), fake addons for the addon API (`addons_test.cpp`) and the Body Shape menu with a simulated Jason and Lucia
(`bodyshape_test.cpp`), and the way back from Wear Their Look (0.11.0: a look kept across a restart, the game dressing
Jason in it again, a record that holds the look and adds a piece; `g_simRebuild` builds Jason afresh on a despawn and
spawn, `metaped::simLookOf` gives the hidden peds their own looks). It needs `/tmp/veh_names.txt` and `/tmp/kits.txt`
(the model names of `data/vehicles.txt` and `data/peds.txt`, one per line). `KEROSENE_SIM_LAYER=larp` (or `larp-migrate`, with an
old `settings.ini`) runs it as larp, for the hotkeys (#5); `minixs` / `minixs-migrate` as MiniXS (0.10.2), and
`KEROSENE_SIM_PAD=1` a pad that works the menu through `getPadState` alone. `KEROSENE_SIM_KEYBINDS=1`, then `=2`, runs Key
Bindings and Reload Plugins against a fake ViceHook that has `getHookKey` / `setHookKey` / `requestPluginReload`
(`simVhExports()` in the shim hands any export in by name). Controllers (`src/pads.cpp`) are tested
without the game on Windows by `tests\pads\run-pads-test.cmd` (`live` shows what Kerosene reads from your pads);
`tools\get_sdl3.cmd` puts the pinned SDL 3 in `build\sdl3\` for the larp zip. `KEROSENE_SIM_TP=1` runs the teleports (`teleport.cpp`) against simulated
terrain (hills, a river, the sea, a place off the map) and collision that only streams in around the player: every
place in `locations.txt` has to land and hold. In game, `tpcheck nature` in `lab.run` does the same for real and logs
each place to ViceHook.log.

## Research notes (what this build relies on)

- Model keys are the low 64 bits of MurmurHash3_x64_128 (seed 0) of the lower-case model name: checked against
  all 327 keys of the game's vehicle model table (ScriptHook VI's list, read from game memory) and the
  player's `0x6B13B6B43F959856` (`player_story000_00`).
- `natives.h` types model parameters as 32-bit; Kerosene calls every model native with the full 64-bit key.
- Entities are 16-byte references; headings are radians; camera rotation units are learned in game.
- While a plugin blocks game input, `GetAsyncKeyState` returns nothing to plugins too; use the keyboard handler.
- Probe before building: `trace count 10` in `ViceConsole.run` counts every native the game's scripts call for
  10 s (cheap, safe). If the game never calls a native, test it with one `lab.run` line before writing a feature
  on it. Most native names are carried over from GTA V and only `verified-*` entries in the NativeDB are proven.
- Research folders: `research\larp` (running ViceHook and Kerosene under larp / CNF), `research\cash` (wallet), `research\map` (fog of war: the game's one fog map behind Reveal Map, 0.10.1; `BLIPS.md` and `blip_styles.txt` are the game's blip styles and icons behind Game Minimap Blips, decoded by `tools\re\blips\blip_styles.py`),
  `research\wardrobe` (the game's MetaPed look, its 241 categories, Take Off Everything and how a piece is put on and taken off in place), `research\camera` (the game's first-person view: the camera component, its fields and how Kerosene finds it), `research\weapons` (how a give lands, the carry limits and classes, and how Loadouts swap without drops), `research\wardrobe` (outfit natives, what works and the leads), `research\paint` (vehicle paint and parts, N/A), `research\relationships` (ped attitudes and wanted tuning, untested), `research\visuals` (how the overlay draws
  and captures, what ESP is built on, what's next).
  0.10.1 adds `research\criminal` and `research\temperament` (Criminal Profile: the condition behind Irredeemable, and the
  score with its bands and setter), `research\relationship` (Jason and Lucia's relationship and its range),
  `research\wanted` (the 6th star's score cap) and, in `research\vehicles`, the Key Cloner and fuel.

## Writing the changelog

The website (kerosene.gg/changelog) shows each release collapsed: the bold sentence it starts with, then one line per
bullet under **Added** (or Fixed / Changed when nothing was added), taken from each bullet's bold lead. So, in
`CHANGELOG.md`:

- Start the release with a **bold headline** sentence, then a short paragraph.
- One bullet per feature or fix, starting with a **bold lead** that makes sense on its own ("**Snow and Snow Day**",
  not "**Snow**"), at most 90 characters; the details follow it. Several bullets about the same feature become one.
- Sections are plain lines: `Added`, `Fixed`, `Changed`, `Removed`, `Known issues`, `Known limits`, `Not done`,
  `Research notes`, `Developer notes`. Developer and research notes are folded away and need no bold leads.
- To pick the summary lines yourself, put `<!-- highlights: One | Two | Three -->` in the release's intro.

`python tools/check_changelog.py` checks the newest release against these rules (`--all` for every release); the release
command runs it and stops on a problem.
