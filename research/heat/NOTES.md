# Heat and the identification icons (outfit, facial accessories, gun, car)

Game build 1.0.2.1 (larp), 2026-12-09 03:00-03:23. Tools (local test build only, lab.cpp): `crime LABEL` (the player's
crime state, KillianG/gta6-mod-sdk's lookup 0x04F68B80 with its 12-byte signature, saved as lab\crime_LABEL.bin),
`crimeset OFF OLD NEW`, `memfind A B GAP` (writable memory, 16 MB a frame: 32 GB in 125 s, no freeze), `poke32 ADDR OLD NEW`.

## What heat is (player)
After the stars are gone, police keep searching the crime area (can spread over counties); HUD: red heat stars (3 -> 2 -> 1
here) and identification icons under them: car, outfit, facial accessories, gun. "Heat cleared" when it's over.

## Findings
- Robbery in a car, stars cleared with Kerosene: the crime state (state 0x2600D0000) filled three description lists
  (+0x1460, +0x15E0, +0x1760, stride 0x180) and a run of crime events with coordinates (+0x47C0...); +0xCC8D 00 -> 0D.
- The lists hold the **wardrobe items the police saw**: AE3D0233 Messy Fringe (hair), C8C19DB6 Baseball Cap, 4ACC38EE
  Donnie's Aviators, AF37AC21 Basic Jersey T-Shirt, 1915B216 Kneepad Utility Cargos (names from Kerosene's catalog);
  item layout: +0x10 hair, +0x18 cap, +0x20 aviators (+0x24 pack 44E21C90), +0x30 shirt, +0x38 trousers.
- Each icon going away (leaving the car, gun in the trunk, cap + glasses off, undressed) changed **nothing** in the crime
  state but clocks (+0x5E74 0 -> 1 with the face items off; +0xCCC8 3 -> 4 -> 3): **icons are live comparisons** between
  what you wear / carry / drive and the stored description. Putting the cap back on brought the face icon back.
- The heat level (3 -> 2) isn't in the crime state either (no small value changed): it lives elsewhere (heat zone).
- Erasing the cap in the crime state's 8 copies (+0x1478, +0x15F8, +0x62D8, +0x6458, +0x68D8, +0x6A58, +0x6BD8, +0x6D58):
  icon **stayed**.
- memfind cap->aviators (gap 8): 13 hits outside the state; 4 of them also hold the T-shirt (aviators->shirt gap 16), which
  the player no longer wore: police copies at 0x12815D238, 0x12C887BB8, 0x1362F9C68, 0x138DC62E8 (heat zone?). Erasing the
  cap there (03:22:17): **the face icon went away** (to confirm it wasn't the heat ending at the same time).
- **Confirmed (03:24):** heat still active (red star), face icon gone with the cap on, after the cap was erased from the
  4 police copies only. So: erasing an item from those copies clears its icon = "Clear Identification", item by item.
  peek dumps around the 4 copies (512 bytes each): copies_peek_0325.txt; crime state snapshots: crime_*.bin.

## Next
1. Find the object that owns the 4 copies (headers / vtable near them) and a pointer path to it from the image or from
   the crime state, so a feature can reach it without a 2-minute memory search.
2. Same test for the outfit (shirt / trousers), the gun (weapon hash: find it in the copies) and the car (vehicle model).
3. Heat level / Clear Heat: the heat zone object (KillianG: zone check 0x00C28FD0, "known here" bit +0xCC8D 0x08).
- **"Heat cleared" (03:24, the game's notification):** the 4 police copies are **gone** (their memory now holds other
  data), and the crime state's "known here" byte +0xCC8D went 0C -> 00 (+0xCCC8 0 -> 1). The crime state's own lists still
  hold the old description (hair, aviators, shirt, cargos): stale, not what the icons use. So the copies belong to the
  heat objects (search zones) that the game frees when heat ends: Clear Heat = ending those objects (or what +0xCC8D
  reflects), Clear Identification = erasing items in their descriptions.

## 2026-12-10: PR #34's heat clear tried, and a traced "Heat cleared"
- With heat on (red stars + icons, 0 wanted stars), PR #34's (worldsmith's) reads all came back empty: incident
  0xC6083B9EAAA46238 = -1, law records 0x15FA506FF1BA23FF (cat 0 / 4) = 0, standing 0x1DF6322485C715F2 = 0, faction
  0x9AB9EA8A6F0865EC = 0.
- Heat categories 0x86C2F731EA528E4D (player, 0..4, 0, 0): **no icon went away**, red stars unchanged.
- The whole clearAll() sequence (12 calls, incl. DELETE_INCIDENT path, 0xD2E370F78B14A944, 0xDE5E897C76041647 1/0,
  CANCEL_ALL_POLICE_REPORTS, RESET_WANTED_LEVEL_DIFFICULTY): **nothing changed**. #34's heat clear doesn't work on 1.0.2.1.
- Traced those 13 natives through a natural "Heat cleared" (21:34 -> 21:51): **none called**. Heat ends in engine code.
- crime_heat_on.bin vs crime_heat_off.bin: 460 dwords changed. Stand-outs:
  - **+0xCC8C 0x0C82 -> 0x0082** (+0xCC8D 0C -> 00: bits 0x08 "known here" and 0x04), as in the first "Heat cleared".
  - The description lists (+0x1470, +0x15F0, +0x1770, +0x5FD0) wiped (hair AE3D0233, aviators 44E21C90, shirt AF37AC21,
    cargos 1915B216...).
  - Crime event records (+0x15A0, +0x1720, +0x18A0, +0x6100...) rewritten: new positions, level word 0x00FF0005 -> 0x00FF0407.
## Next
1. Next heat: `crimeset 0xCC8C 0xC82 0x82` (lab) -> do the red stars end? If yes, Clear Heat = clear those bits (find what
   the game calls to do it, or do it guarded like the wallet).
2. Icons: erasing an item from the 4 police copies worked (above); the copies live outside the crime state: find their owner.
- **Tried 2026-12-10 21:54 (heat on):** `crimeset 0xCC8C 0xC82 0x82` wrote ok, but +CC8D read 0C again 5 s later, and
  the red stars and icons didn't change. The byte is recomputed from the heat zones: it mirrors the heat, it doesn't
  control it. Same conclusion for the crime state as a whole: **the heat lives in the heat-zone objects** (the 4 police
  copies' owners). Next: memfind the worn items (cap -> aviators gap 8) while heat is on, then walk back from a copy to
  its owner (vtable / header) and to a pointer path, then try ending that object or zeroing its timer.

## 2026-12-10 21:55-22:02: the police records (heat on, hair / shirt / trousers seen)
- memfind shirt 2A7DE5DD -> trousers D7476291 (gap 8): 14 hits. 8 = crime states (ours 2600DCCE0 +0x1490/+0x1610/+0x1790/
  +0x5FF0, and a second one at 165D28A5xxxx, probably Lucia's). Outside: **130F8D1F0, 131A00A70** (police records),
  13747B2A8 (a wardrobe item list, pack 44E21C90: our own clothes), 2562B5F40 / 25C4D1AE0 (among code pointers: probably
  our current look, what the icons compare with), 13A6FCB2C (not read).
- **Police record layout** (copy = the shirt; record starts at copy-0x30 after a 16-byte allocator header
  `0000013030F8D1B0 04010001000000A0`): copy-0x28 a pointer (13581xxxx), copy-0x20 hair, +0 shirt, +8 trousers, +0x10..0x30
  the rest of the description; **+0x90 6/6; +0x98 a pointer (shared descriptor: same hashed data in both); +0xA0 0x79899614
  (one of PR #34's criminal-status tier hashes); +0xC8 1000 (as the crime event's score); +0xD0 x, y (-2429, -5836);
  +0xE0 400.0f (radius?)**. Peeks: copies_peek_1958*.txt.
- Pointers to record 130F8D1C0 (memfind 0x30F8D1C0 0x1 4, 99 s): 13581B3B0 (a hashed blob) and **260F98FF0: an array of 17
  pointers at 260F98F70, our two records last** (+0x78, +0x80), inside an object with vtable 0x7FFC35335030 (**RVA
  0x4245030**, image 7FFC310F0000), repeated 0x1A0 later (a table of such objects). The other entries checked
  (12E2F0F20, 13356B270) are unrelated data: a general list (allocator?), not a heat zone list.
- **Radius test:** poke32 +0xE0 43C80000 -> 0 in both records: red stars and icons unchanged.
## Next (fresh session)
1. Is the 17-pointer list in a 0x4245030 object really a pool list? Read the object (vtable 0x4245030) and the second
   vtable at +0xF8 (0x7FFC3513D450, RVA 0x404D450); see what else it holds; compare before / after "Heat cleared".
2. Erase test on these records (like the 03:22 one): zero the shirt in both -> does the outfit icon go? That confirms
   they're the icon source this time too.
3. Trace engine-side instead: find the code that reads +0xA0 / +0xD0 of these records (needs a debugger / x64dbg
   hardware breakpoint on 130F8D290): the function that owns them leads to the heat zone manager and its "end" path.

## 2026-12-10 22:02-22:09: icons mapped, and a likely Clear Heat
Same heat, same two police records (record = copy-0x30; offsets below from the copy = the first outfit item):
- **Outfit icon:** shirt (+0) erased in both records -> **outfit icon gone** (22:02).
- **Facial icon:** the two hashes before it (copy-0x20 AE3D0233, -0x1C BD527351: hair / face) erased -> **facial icon gone** (22:04).
- **Weapon icon:** the record's weapon group (+0x0C) read A00FC1E4 = joaat("GROUP_UNARMED") (our own look copies held
  GROUP_MELEE / GROUP_REVOLVER there). The icon went away unarmed and came back with the gun: **a live check** (armed in a
  heat zone), nothing stored to erase. +0x2C 9D43FEE8 = "short", +0x30 456EBF8C = "brown" (hair description).
- copy+0xC8 read 1000 at 21:58, 400 at 22:03 (steps down); zeroed: nothing visible.
- A static table in the game image holds the crime position: RVA 0x5BD6A20 / 0x5BD6AB0 (entries with vtables
  0x7FFC35188D10 / ...D20, RVA 0x4098D10..., then x, y, z and 300.0f at +0x20). Radius 300 -> 0 in both: nothing; the
  values stayed as written (not refreshed).
- **copy+0xA0 = the heat tier**, PR #34's criminal-status hashes: 0x79899614 (tier 3) at 21:58, 0xB846A9F9 (tier 2) at
  22:08, as the red stars went down. **poke32 both records' tier B846A9F9 -> 0 at 22:08:45: "Heat cleared" right away.**
  Caution: the previous heat ended by itself after ~17 min and this one had run ~16 min: **repeat early (tier 3, first
  minutes) before calling it Clear Heat.**
## Next
1. Repeat the tier -> 0 early in a fresh heat. If confirmed: Clear Heat = tier 0 in every police record.
2. A fast way to the records (no 2-min memfind): pointer path from the 17-entry array (vtable RVA 0x4245030) or from
   the record's +0x98 descriptor; or the game's own record list (find what writes +0xA0).
- **CONFIRMED 2026-12-10 22:12 (fresh heat, 3 red stars, no icons, ~3 min in):** memfind tier3 79899614 -> 6B1418B5
  (gap 4) found the 2 records (131A9EF40, 13A04B7B0; 144 s); poke32 both 79899614 -> 0 at 22:12:34: **"Heat cleared"
  at once.** Clear Heat = the tier (record +0xD0, copy+0xA0) set to 0 in every police record.
- Tier hashes (PR #34's table, worldsmith): 1 DCE6E966, 2 B846A9F9, 3 79899614, 4 622EEB4E, 5 5D81EFFB, 6 9326A70C.
- For a menu option, still needed: a fast, safe way to the records (the 2-min scan is a research tool, not a feature).

## 2026-12-10 22:30-22:47: the menu options (src/heat.cpp)
- Scan: writable private memory 0x10000..0x200000000, 32 MB a frame on the worker fiber: ~3 s. Candidates = the tier
  hash followed by 6B1418B5; a record needs +0x00 = 1/1 and +0xC0 = the same small count twice (**6/6 in one heat,
  9/9 in another**: a count, not a constant; the first build required 6/6 and found nothing).
- In game: Clear Identification -> 2 records, outfit and facial icons gone, red stars stayed; Clear Heat -> 2 records,
  heat level 3, the game's "Heat cleared" at once.

## 2026-12-10 23:35-00:20: the heat editor (feature/heat-editor)
- **Tier up / down:** writing the next tier in both records worked in memory (1..6 and back, "Heat cleared" at 0), but
  the HUD's red stars didn't follow the raises: dropped from the menu.
- **Head:** a heat set through Kerosene (Set Wanted Level 6, lock, then 0) had head `00000002 00000001` (2 / 1) and pair
  2 / 2: the head's first dword is a count too. Validation now: head high dword 1, low 1..255.
- **Weapon icon:** the record's +0x3C held GROUP_PISTOL (18D5FA97) with the pistol (362C337E) in hand; erased, then
  +0x3C..+0x4B too (flags 01010001 and hashes 533D083B 738D85DD): the icon stayed while holding the gun. A live check.
- **Vehicle icon:** in a car (model B2380F78), every record (4) held the model at **+0x70** and 01A1AE9A at +0x74; on
  foot both are 0. More car-only fields at +0x68 and +0x80..+0xAF. +0x70..+0x77 erased -> **vehicle icon gone**;
  written back -> back.
- Clothing (+0x30..+0x3B) and appearance (+0x10..+0x2F) switched off and on: icons gone and back, each time.
