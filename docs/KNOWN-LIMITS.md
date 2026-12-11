# Known limits (alpha)

These need a native function GTA VI 1.0.2.1 doesn't have, or one nobody has found yet. The rows are in the menu,
marked **N/A**, and say what to use instead.

- Liveries and part upgrades (engine power and top speed work). Custom paint and nitrous are in Vehicle Mods since
  0.10.2: they fit the game's own mod items with the four-cell fit (vehicle, item, false). Paint is matched to the
  nearest of the game's own paints (about 4,000 in 1.0.2.1), so an exact RGB value can land a shade off. A vehicle with
  no mod component (some can't be modded) ignores the calls: the menu says so. Performance parts are items of each
  model's own kit, still to be mapped. Unlimited Nitrous is EXP: its natives come from VISE's static research, not yet
  checked in game here.
- Wardrobe for NPCs, spawned peds and models you became (0.10.0, EXP, build 1.0.2.1 only): NPC Inspector > Clothing, Peds >
  Spawner > Clothing and the Wardrobe while you're a model work on the ped's live look through the game's own loader.
  The catalog is Jason's and Lucia's: a piece made for another body may not show (the notification says so). The game
  can dress an ambient ped again when it reloads it (peds you spawned keep their clothes). Put Clothes Back only knows
  the look from before Kerosene's first change in this session; a piece whose key the game's record doesn't hold, and
  that isn't in the catalog, can't be put back. Outfits are per model name. Hair and brow colours only show on the
  catalog's hairstyles (most peds' own hair isn't one): put a hairstyle on first.
- Character Looks (0.10.0, EXP, build 1.0.2.1 only): a look goes on once. When the game dresses the ped again itself (a
  cutscene, a respawn, a model change, an ambient ped reloaded) it picks a look of its own: choose it again. Only models
  with looks in the game's outfit data have any (the page says when one has none). Checked in game on you (all nine of
  cs_mandy's looks under larp); on NPCs it is the same call on another ped. A story model's own clothes have no key the
  game keeps: Put Clothes Back can only put such a ped back into the look it wore once Kerosene has seen that look (put
  it on once); until then it says to pick the look in Character Looks. Wearing Now leaves out pieces in categories
  Kerosene can't name (they may be the body), so an NPC piece in such a category isn't listed.
- Body Shape (0.10.0, EXP, build 1.0.2.1 only): Jason and Lucia only, never a model you became (those keep the game's
  body). Not yet checked in game. A body control the game keeps setting itself (one an animation drives) is left to the
  game: the slider stops holding it until you move it again. Size goes from the character's own up to 125%, never
  smaller. Face, fit, bounce and standing need the game's skeleton-posing routine untouched: with another mod that
  hooks it (the Modmee Character Editor itself), they stay off and the page says why; body sliders and size still work.
  After a fault in a game call that part is off until the game restarts (ViceHook.log says which).
- Outfits (0.10.0): a story model's own clothes have no key, so its outfit is saved as its look plus the pieces put on
  or taken off; until Kerosene has seen that look (put it on once in Character Looks) the outfit isn't saved. A piece
  with no key that isn't in the catalog can't be put back on a ped that no longer wears it (it's kept when it's on).
  Outfits saved by an earlier 0.10.0 build were never written (they were dropped when the file was saved). Wearing an
  outfit of another model on an NPC swaps the NPC for a new ped of that model (its tasks and ties to a mission don't
  carry over); Jason, Lucia and bodyguards aren't swapped.
- Jason and Lucia: a piece the game won't add to their wardrobe (most unowned ones) is worn on the live look only, so a
  wardrobe change, a safe house or a respawn takes it off again.
- Animal Controls (0.10.0, EXP): the attack is Kerosene's own pounce and hit; the game's attack task only plays the
  bite clip, and some species may have none (the hit still lands). Calls use the game's bark and warn tasks, so a
  species without one is silent. A bird the game won't fly can be flown with Player > Noclip. Some species may have no attack or sound of their own (fish, insects).
  A water animal can't get along on land: become it in the water. Every animal model in the name list is listed; one
  the running game rejects is hidden, so the count in game can be lower than 310.
- Addons (0.10.0): ViceHook loads plugins only when the game starts or on its Insert reload, so a new addon copied in
  while the game runs shows up after that (Rescan Addons only finds plugins ViceHook has already loaded). An addon is
  native code in the game: Kerosene catches its crashes and exceptions and switches it off after three in 30 seconds,
  but an addon that overwrites the game's memory or never returns can still take the game down. Only install addons
  you trust.
- Playing a single animation clip (1,424 scenario animations work).
- Aborting a mission or skipping a checkpoint directly (Force Mission Fail runs the game's own fail screen).
- Hiding the game's own HUD (Clean Recording Mode hides everything Kerosene draws).
- Wardrobe: since 0.9.2 pieces come off and go on in place (build 1.0.2.1; other builds still respawn the character,
  which can move you to the story character's safe house). A hairstyle, hair colour, tattoo, makeup or nails can't be
  taken off on screen (the game keeps them): the menu says so; put another on instead. Take Off Everything (0.9.2, EXP)
  works on the live character instead, through the game's MetaPed code (build 1.0.2.1 only): everything but the body comes off, and a
  model with no body under its clothes only loses its accessories. Nothing puts a borrowed model's clothes back yet
  (pick it again in Peds); Put Clothes Back dresses Jason or Lucia in their wardrobe outfit in place. Take Off
  Everything is one pass: a safe house, an interior or a respawn dresses the character again. Stay Undressed (0.9.2,
  EXP) checks twice a second and takes the clothes off again; it is session only and switches itself off when you dress.
- Cash is EXP and for game build 1.0.2.1 only: Player > Add Cash / Set Cash change the wallet through the game's own
  inventory code (not a native), so they switch themselves off on any other build. The game's own cash display shows
  the new amount the next time it shows cash (a shop or a purchase); the wallet holds at most $20,000 (the game's own limit, above it the shops reject purchases), and Set
  Cash needs at least $1 in your wallet first (the game removes an empty cash item): Add Cash (0.10.1) works from $0, as
  it pays through the game's own transaction, and pays the character you control (an NPC without a wallet of its own
  can't take cash). Add BuckMe raises your BuckMe bank account (up to $999,999,999) the same way; Set BuckMe is greyed out because it doesn't work reliably yet. See `research\cash\NOTES.md`.
- larp only: larp itself can stop with "GPU device removed" after a while (its own GPU work fails). The fix is
  the NVIDIA driver setting 0x001abc0f (GIMZZY's play.cmd offers to set it; for plain larp the CNF announcement has the NVIDIA Profile Inspector steps). See `research\larp\NOTES.md`.
- Nerr (0.10.1): Kerosene runs there as under larp (it is larp's program, `runtime\bin\larp.exe`). Since 0.10.2 it has
  keys of its own (menu F5, clean recording F8, Ghost Observer Home), since Nerr keeps F1 to F4, F7 and F9; Nerr's larp
  showed no force on-foot key (checked 2026-12-10). If a later Nerr adds one on F5, move the menu in Menu Settings >
  Hotkeys. Nerr's own "Load local DLL and ASI mods" setting must stay off:
  Kerosene starts through its loader (`runtime\bin\xinput1_4.dll`), and Nerr's could load it a second time. With
  Menyoo on, Menyoo keeps F7. Tested in game on Nerr 4.0 r5 (menu, noclip, wardrobe, model change, vehicle spawning).
- Controllers (0.10.2): Kerosene reads Xbox pads (through ViceHook's XInput), PlayStation pads (DualShock 4, DualSense,
  DualSense Edge) and Switch Pro pads (8BitDo in Switch mode too) for the menu itself, USB or Bluetooth. Other
  DirectInput pads (a generic USB pad, an 8BitDo in D-input mode) reach the menu only through a layer that reads them
  with `SDL3.dll` (larp and its forks). A pad hidden by HidHide reaches it only as the Xbox pad DS4Windows makes of it.
- bandaid (0.10.2) is supported from its README, not tried in game: the loader beside `target\release\bandaid.exe`
  assumes bandaid loads `xinput1_4.dll` from its own folder as larp and Vodka do, and ViceHook finds the game in it as
  in larp. If the menu doesn't open there, send `target\release\mods\ViceHook.log` (or say there's no
  `ViceHookLoader.log` in that mods folder: then bandaid didn't load the loader). A `cargo clean` deletes Kerosene.
- darner v2026.12.08.01 and newer load the mods folder only with `DARNER_MODS=1` in `darner-settings.txt` (issue #60).
  `install.bat` adds it to darner's home (`%LOCALAPPDATA%\darner`, the DARNER FOLDER picked in darner's F1 menu, or
  `DARNER_HOME`), which is where darner.exe reads it wherever darner.exe itself is. A darner update that resets its
  settings can take it out again: Kerosene then doesn't load at all, so it can't tell you; run `install.bat` again or add
  the line by hand. darner's source / script folder (the one with `.darner-root` and `Play-Darner.cmd`) applies a
  `darner-settings.txt` of its own at every start: `install.bat "<that folder>"` adds the line there too; the installer
  doesn't search for such folders by itself. A Windows environment variable doesn't work.
- Keyboard with the menu open (0.10.2): only the menu's keys are kept from the game, through the layer's own keyboard
  imports (GetAsyncKeyState, GetKeyState, GetKeyboardState, GetRawInputData in its .exe, the DLLs beside it and the game
  image) and the game's GameInput keyboard reading. A layer that reads the keyboard some other way could still see the
  arrows and Enter while you work the menu; if none of its keyboard imports is found at all, the menu keeps the whole
  keyboard from the game, as before (Kerosene's log says which: `keyboard:` lines). `menu_keys_only=0` keeps it whole anyway.
- W and S in a vehicle (0.10.2): where the layer leaves them out, Kerosene adds full throttle or brake through the
  game's GameInput pad reading; it has no half throttle, and a layer that has no stand-in pad at all (the game reading
  the keyboard itself) gets nothing added. A layer that made W the left stick still also pushes the stick, so in an
  aircraft W pitches the nose as well as adding throttle (the layer's mapping, not Kerosene's).
- Controllers in the game (0.10.2): a pad the layer doesn't read is shown to it as an Xbox pad (XInput slot 1), so its
  in-game prompts are Xbox ones, and rumble and the light bar aren't passed on to the pad yet (the game's rumble is
  accepted and dropped). Kerosene decides once per run, from what the layer's GameInput hands the game while you press
  buttons with the menu closed; a layer that reads the pad only some of the time (a hot-plugged pad it picks up later)
  could get it twice for that run: `pad_emulation=0` in `settings.ini` turns the emulation off. It needs the layer to
  read pads through XInput imports (VIctory, foxhound, Ocean Drive, darner do) and the game's GameInput to be found.
  `SDL3.dll` goes only into a larp that has none, so a larp build that ships an old one keeps it.
- MiniXS (0.10.2): Kerosene's menu is on F4 there (clean recording F2, Ghost Observer Home, First Person End): MiniXS
  keeps F1 and F10 (its menu), F3 (its panel), F5 (force on-foot), F6, F7, F8 and F12 (read in its source). Its mods
  folder is `%LOCALAPPDATA%\larp\mods`. Works in game (0.10.2).
- Vodka (0.10.1): Kerosene keeps off Vodka's F5 to F10, so the menu is on F4 there (Ghost Observer F2, clean recording
  F3, First Person F12). Vodka has no `bin` folder: the loader must be beside `vodka.exe`, and one copied into a `bin`
  folder there does nothing. Vodka's own first person (F7) and Kerosene's are the same view: use one of the two. Works
  in game under Vodka (2026-12-09; the port is woxa99's, pull request #20).
- Play as Nearest NPC (0.10.1) works through the Model Changer's control switch, so it shares its limits: it doesn't
  check for a mission or a cutscene (the guesses for those in the pull request were left out). It only takes the
  street's own people (population types 1-5) and peds you spawned: taking the prison prologue's inmates (type 8)
  crashed the game, so in a story scene it finds nobody to take, and Copy Nearest NPC becomes a copy of them instead. It won't take story characters, your bodyguards, animals or anyone in a vehicle,
  and won't start while you're in a vehicle. Saved NPCs save what a ped wears through the Wardrobe; for a model with
  looks (the prison's m_int_prolo_f_00 has 72) the first save learns the model's loaded looks on a hidden ped (a few
  seconds, once, kept in look_items.ini) and picks the look holding the ped's clothes, or the closest one; a ped
  dressed in pieces from several looks comes back in that closest look.
- World: Clear Area clears with Kerosene's own deletion and works; its **Spare Story Missions** check (by the game's
  population type) and the game's own `CLEAR_AREA` flags aren't confirmed in game yet, and Traffic / Pedestrian Density,
  Peds Flee, No Random Police and Gravity are EXP (never checked in game). Density changes how many *new* cars and
  people appear; Clear Area removes what's already there.
- Teleports onto water (rivers, canals, the sea) ask the game for the water height (GET_WATER_HEIGHT_NO_WAVES), not
  checked in game yet. Without an answer you land on the river bed (and swim up), or at sea level where the ground is
  below it. Interiors still land on the building (often the roof) until their spot is fixed.
- Reveal Map (World, 0.10.1) can't be undone: the cleared fog is kept in your save, and the game can only fog the whole
  map again (places you explored yourself too), so the row asks for a second press. See `research\map\NOTES.md`.
- Relationship (Player, 0.10.1) can only be set on game build 1.0.2.1 (it widens the range the story allows in the
  game's memory for the call); elsewhere the page shows the value. Criminal Profile's Irredeemable is the game's
  "permanent" state; Kerosene takes it away again, and it was tested on a throwaway save, so try it on one first.
- Lock Cash keeps your story character's wallet, not an NPC's you play as. Lock BuckMe only tops the balance back up
  (Set BuckMe isn't reliable yet). 6 stars needs Never Wanted off; Clear Wanted Level during a chase may only drop a
  star while the police still have the crime (Never Wanted ends it).
- Full screen: ViceHook draws the menu in its own see-through window over the game. Up to 0.9.2 it picked the game's
  window once at start, and the menu could stay hidden in larp's full screen; the ViceHook shipped with 0.10.0 covers
  whichever game window is in front, on any monitor and scaling (checked in full screen on LarpCity 1.2.5 rc1 at
  2560x1440 and larp-amd at 1920x1200). A truly exclusive full screen would still hide it; larp's full screen is a borderless window. Kerosene
  reads the pad directly as well (0.9.2), and ViceHook.log's `overlay:` lines explain a hidden menu.
- Weather (0.9.2): set the game's own persistent way (read from its code) and checked in game. Mission weathers
  are made for one mission's scene and can look odd elsewhere. Snow (EXP): GTA VI draws no falling snow of its own,
  so Snow is its hail effect on a rainy sky plus its snow level (snow on cars, specks on grass); the roads don't
  turn white. The snow level is one value in the game's memory, written only on 1.0.2.1 after a check. Falling rain
  doesn't draw under the PC layer we test on (larp):
  the game's own Heavy Rain and Thunderstorm weathers darken the sky and bring wind, thunder and rain sound, but no
  drops, with or without Kerosene. Kerosene sets everything the game uses for rain (the weather and its rain module);
  the drops are the GPU particle pass, which is the layer's to fix. Rain (EXP) uses the script timecycle slot, so a
  mission that sets its own timecycle look takes turns with it.
- Bodyguards: police outfits can't be bodyguards. In this game a police model won't fight police and goes after you
  when the police come for you, whatever Kerosene sets (its group, law flags, combat profile), so the SWAT types are gone
  and a cop can't be recruited (0.9.1). See `research\bodyguards\POLICE.md`.
- No Trackers (0.9.2, checked in game): a tracker is a part from the car's factory preset. Kerosene takes it off with
  the game's own remove-part native. If a build ignores that call from a plugin, a plain spawn is put on a tracker-free preset (its paint and trim can differ from what the game picked), but a police
  version keeps its police preset and so its tracker (you're told), and so do the 16 models whose every preset has one
  (Astron, Cavalcade, Dubsta, Hermes, Spritz, Gresley XT, Ripley, Riot, the military ones, Ambulance, Fire Truck, Dibnah).
- Vehicle Spawner > Placement > On the Road is EXP: the game's road nodes (GET_CLOSEST_VEHICLE_NODE_WITH_HEADING) aren't
  checked in game yet; Beside You is the default. `lab vplace` shows what a spawn would do.
- larp only: larp has its own first-person view (F7, and its F10 menu). While it's on, Kerosene's First Person can't
  turn it off: use one of the two.
- Ped relationship groups (who likes or hates you) and wanted-level tuning: not in the menu yet. Their natives
  aren't verified in GTA VI and the game's own scripts don't call them. See `research\relationships\NOTES.md`.
- Indoor weapon restrictions: not implemented. `sdk\vicehook\inc\natives.h` (build 1.0.2.1) has no verified native to
  bypass interior/safehouse weapon restrictions (no `SET_PED_RESET_FLAG`, `SET_PED_CAN_SWITCH_WEAPON`, or interior
  weapon-restriction override). Additionally, `PAD::ENABLE_CONTROL_ACTION` in GTA VI takes a 32-bit `Hash` action ID
  rather than a sequential enum, and the weapon-wheel/aim/fire action hashes and engine interior-restriction flags in
  `game_scarlett_master.exe` 1.0.2.1 are not yet mapped or verified in-game.
