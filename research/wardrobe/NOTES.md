# Wardrobe and ped outfits: what is known (2026-12-05, game 1.0.2.1)

Working today (src/wardrobe.cpp): the story characters' clothes are inventory items under character 0x4F31C2D3 >
wardrobe 0x350BCC77 (slot 0x3DABBFA7); _INVENTORY_EQUIP_ITEM_WITH_GUID wears an owned item, VI_GIVE_ITEM_TO_PED_ASYNC adds one.
Known gap: the on-screen look doesn't always update after a wear (README, known limitations).
Not available: clothing components on other peds (no component/variation natives in the 6,829-native list); outfit
variants of a ped model work (Peds menu).

Leads from other projects (not tried in game unless noted):
- letilav0/VISE (`docs/re-deep/player-swap-and-mods-1.0.2.1.md`, `discovered-unnamed-natives`): story-character outfit natives
  _SET_PERSCHAR_OUTFIT 0x12E2F421D207632D (character hash, outfit hash) and its getter 0x8213FCAC2369AA2B. Kerosene's lab
  command `pout CHAR [OUTFIT]` already calls both, so the probe is `pout 0x<character hash>` to read, then with an outfit hash.
  Others listed there: _COPY_PED_OUTFIT_TO_COLLECTION, _INSERT_OUTFIT_COLLECTION_ITEM, _REQUEST_OUTFIT_FROM_MODEL.
- Travers' closed-source trainers claim to wear any clothing item by name (colour variants, full outfits, situational outfits), so
  it is possible; how isn't public.
- Save editors only cover money, ammo and stats on PS5 saves.
Next step if picked up: after a wear, call the outfit-refresh natives above on the character to see whether the look updates.

## 2026-12-07: Take Off Everything (GitHub issue #13, arcalone) and the MetaPed path
Why the inventory way failed (arcalone's in-game test): clearing the worn flags and respawning the character
(rebuildStoryCharacter) dresses it from its outfit again; the same items were back about a second after the rebuild,
with the story outfit override at zero throughout. Two more bugs: the body items (Female 0xF31883A7, Male 0x28B9713F)
are in the catalog under "Other", so they were sent for removal (and could be taken off by putting on another "Other"
piece, and showed under Wearing Now); and the counter counted requests, not results.

The fix works on the live ped, through the game's own MetaPed code (arcalone's approach; their patch wasn't
downloadable from the issue, so this was rebuilt from the issue's description and checked against
game_scarlett_master.exe 1.0.2.1 with capstone):
- 0x027AB720 `void (CPed*, const {u32* cats; u32 count; u32 pad}*, removedOut* | null, u8 flags)`: reads the ped's
  ECS handle at +0x9C, gets its MetaPed object (0x00FE83B0), calls 0x03998880, which removes every component in those
  categories (0x027A9AA0: walks the list, matches definition +0x54), optionally copies the removed 0x14-byte records
  out, queues the look's rebuild (0x02798B60) and stores the flags at +0x3CD. flags 0 = the ped's default (byte +0x2A
  of 0x04E59150's component); 0x1D is what arcalone tested in game. Callers: _0x115D54F1C14FDA93 (via 0x027C62F0, with
  a fixed list of 6 categories from 0x01D8E300) and three internal ones.
- Component list of the MetaPed object: count +0x160, blocks of 3 at +0x168 + (i/3)*8, entry (i%3)*0x28, entry +0 the
  definition, definition +0x54 its category (0x027A9AA0 and 0x03998B20, which looks for `heads` this way).
- CPed* from the entity reference: 0x0526E340 (the resolver the ped natives use; type check 0x94821659).
- Category names: settings.zmt (tools/re/cat) has the category table (member 6ebbb1f6, 241 entries, joaat names).
  Matching hashes against the public names list, clothing words and the game's `alt` / `proxy` prefixes named 211 of
  them: metaped_categories.txt. The body is two layers, `basetops` and `basebottoms` (arcalone's "both base-body
  categories"); `heads`, `eyes`, `teeth`, `eyelashes`, `hair`, `hairstrands`, `beard`, `fingernails`, `fullbody` are
  the rest of the person. Underwear: `undies`, `bras`, `lingerie`; `swimsuit`.
- src/metaped.cpp: removes the clothing categories (tops, jackets, pants, shoes, socks, gloves, armour...) and the
  accessories (hats, glasses, masks, jewellery, bags, holsters...), each with its alt / proxy variants, only when the
  ped has both body layers (otherwise accessories only); never the body, head, hair or underwear; reads the list back
  at 0.3, 1, 2.5 and 4 s and removes again once anything that came back. Unknown categories are never touched.
- Not done: putting removed pieces back on a borrowed model (the removed records can be copied out, and 0x039989B0 /
  0x03998A60 add components, but nothing is tested); a story character is dressed again by respawning it.

### In-game check
1. As Lucia (and Jason): Wardrobe > Take Off Everything. Expect "Lucia: N pieces off" and in ViceHook.log
   `wardrobe: take off everything on Lucia: ran; body layers there; asked N [...], off N, back 0`. On screen: underwear,
   hair and face as before. Wait 10 s and walk around: nothing comes back.
2. lab `mped` before and after lists the categories by name; `mped strip` does the same as the menu with full detail.
3. Put Clothes Back: dressed again from the wardrobe.
3b. Stay Undressed (reported 2026-12-07: walking into the safe house dressed the character again): turn it on outside, walk into the safe house and out again; nothing should stay on for more than about half a second, ViceHook.log shows `wardrobe: stay undressed: N back [categories], taken off`. Put Clothes Back or putting anything on switches it off.
4. Become a model in Peds (cs_chester, an a_m_ ambient ped): Take Off Everything. A model whose clothes hold its skin
   says "accessories only" and keeps its clothes.

## In-game result 2026-12-07: Jason has no body layers listed
First test as Jason (Take Off Everything, build 1.0.2.1): "Jason has no body under its clothes: only accessories come
off, and it wears none". His live look lists neither `basetops` nor `basebottoms`, so the rule "clothing only comes off
a ped with both body layers" (written from arcalone's Lucia and Chester tests) kept his shirt and trousers on. A story
character's body comes from the wardrobe (the Male/Female body item), so `metaped::strip(p, bodyKnown)` now strips
Jason and Lucia regardless (`StripResult::bodyAssumed`); any other model still needs both layers. ViceHook.log now has
`wardrobe: take off everything on Jason had [every category]` before the result line, and the lab command
`mped strip body` runs the story-character rule on whoever you control. To check: Take Off Everything as Jason; his shirt,
trousers and shoes should come off in about a second and stay off; Put Clothes Back should dress him again.

## Live dressing (0.9.2, 2026-12-07): no more respawn for a wardrobe change
Report: putting a piece on or taking one off moved the player into the chapter 2 safe house and changed nothing. Every
change ran `game::rebuildStoryCharacter` (despawn + `_FORCE_SPAWN_PERSCHAR`), and the game spawns a story character where
it keeps them.

What the 1.0.2.1 executable has for dressing a ped from an item (static analysis, `~/scratch/re` on the analysis VM):
- The wardrobe item hash 0x350BCC77 is stored by a static initializer (0x02EB0990) into a key table; its readers
  include 0x0384FA70, which works out a character's root item (per-gender keys 0x0D0E13AA / 0x041D76C2), its inventory
  (0x01AD8D40) and then calls **0x02772770**.
- 0x02772770 `(u16 inventory, CPed*, const {u32 item, u32 style}* or null, u64, u64, u8 flags)`: looks the item up in the
  item database (0x00065FB0; bundles through 0x03E479A0, each entry {item, style}), walks what it holds (0x02776D40,
  recursive) and builds the ped's look from it (0x02777BB0 per piece, 0x05EBBD30 at the end). Style 0 is the item's
  default (0x02776D40 falls back to the item's +0x18).
- Script entry: **`_0x445E49C55E96BD9E` (int inventory, u64 {item, style}, Ped, int flags) -> BOOL**, handler 0x03E84630
  -> 0x03EB3960: resolves the ped (0x0526E340) and calls 0x02772770(inventory, ped, &{item, style}, 0, 0, flags). Flags
  with bit 7 clear add 0x80 (pass 0). `_0xE8D8030504D180D3` (inv, ref, ped, any, any, int) is the longer form (0x03EB39E0).
- MetaPed itself (0x03998xxx, reached through 0x027AB6xx wrappers) only has removals: 0x027A96D0 (by a tag),
  0x027A9940 (one category), 0x027A9AA0 (a list of categories: Take Off Everything). Pieces are added by the look
  build above, not by MetaPed calls.

What Kerosene does now (wardrobe.cpp `finishLook` / `dressLive`): worn flags as before, clear the story outfit, take the
clothing categories off (metaped, as Take Off Everything, waiting until they're gone), then the dress call for every
worn piece but the body, and wait up to 3 s for the look to settle (components compared by category and definition).
Success: clothing is back when any worn piece is clothing. Otherwise the old respawn, once, with a message; three
failures in a row and the session goes straight to the respawn. The character's own perschar ped is dressed (never
`storyPed()`'s fallback), and a character not in the world only gets the wardrobe change.

In-game check:
1. As Jason, outside the safe house: Wardrobe > Clothing > Hats > any hat. Expect the hat in about a second, no move,
   and in ViceHook.log `wardrobe: dress Jason: N pieces sent, N accepted, clothing A -> B, ok`.
2. Wearing Now > the hat: it comes off, nothing else changes.
3. A different T-shirt: swapped in place. Outfits > Wear Outfit 1 (after saving one): changed in place.
4. If anything respawns you instead, the log line says `FAILED` and why. Then run lab `wdress <item hex>` on a piece
   (the dress call alone, no strip): `lab: wdress ITEM inv N -> 0/1; look A -> B components, CHANGED/unchanged`.

### Correction, same day: the dress call doesn't dress; the re-dress routine does
In game, `wardrobe: dress Jason: 5 pieces sent, 5 accepted, clothing 3 -> 0, FAILED`: the game took
`_0x445E49C55E96BD9E` and nothing changed, so the fallback respawn ran (undressed, then respawned dressed). Reason:
0x02772770 only fills a look inventory. The script API around it is: `_0xF3C87E2F9F2FF6B1()` makes a look inventory
(0x01AD8D40, type 6), `_0x445E49C55E96BD9E` fills it, `_0x7CB2C44217AD78A0(inv, ptr, callback)` builds it
(0x027993D0), `_0xCB938A84ADA7AA53(ped, inv, ptr, callback)` puts it on the ped (0x027782F0 -> 0x019E4E60, needs the
build finished: look inventory +0x7C/+0x7D), `_0x8D7FC24751107432(inv)` frees it. The build and apply calls take a
script callback (0x01C17700 looks it up in the calling script's program; a plugin has none and a null one faults), so
they can't be used from a plugin.
What's used instead: **0x01CF4740 (CPed*, null)**, which RESURRECT_PED runs (0x02963850): look inventory type 2,
tied to the ped (0x01AD8A60), filled from the ped's own inventory and wardrobe (0x02772770 with no item), built with
the game's own completion callbacks that put it on the ped. Kerosene calls it directly (signature
`41 57 41 56 56 57 55 53 48 81 EC C8 02 00 00 48 89 CF 48 85 D2`, guarded), waits for the look to settle, and if the
piece you changed didn't change, strips (metaped) and re-dresses once more; then the respawn. Log line:
`wardrobe: re-dress Jason: clothing A -> B, changed|unchanged[ (second try, clothes off first)], ok|FAILED`.
Lab `wdress` runs the re-dress alone on you; `wdress sync` the whole change. Note: each failed `_0x445E` call may
have added the piece to the character's main inventory (it fills the inventory it is given); `owned()` now prefers
the worn copy when a wardrobe holds one twice.

### Second correction, same day: 0x01CF4740 only puts headphones back
In game: `wardrobe: re-dress Lucia: clothing 3 -> 0, changed (second try, clothes off first), FAILED`. 0x01CF4740
collects the look inventory's *headphones* items (0x01AD8AB0 with category 0xBCC9A791, joaat "headphones") and its
callbacks apply only those (0x038500B0 does the same for helmets, 0x119F1244). Not a general re-dress.
What 0.9.2 does now: taking a piece off = worn flag off + MetaPed removal of that piece's categories (learned from the
look diff when it went on through the menu, `wardrobe_parts.ini`; else the wardrobe category's list in wardrobe.cpp
`kParts`). Putting a piece on = the respawn (game::rebuildStoryCharacter), which now hides the new ped, moves it to you,
waits for IS_PED_READY_TO_RENDER and only then changes the player ped (the camera followed control to the safe house
before). The stand-in that holds control is hidden. Log lines: `wardrobe: took ITEM off in place [...]`,
`wardrobe: ITEM brings [...]`, `wardrobe: take off ITEM: none of [...] is on the character` (then the respawn).

### What works (third pass, same day)
In game: taking a piece off in place worked (`took 7ED8F429 off in place [hoodies]`). The respawn for putting one on
did not: moving the new ped before control left Lucia in the safe house, in a default outfit. And the "learned"
categories from that respawn's diff were a whole outfit (`8A534493 brings [bracelets tanktops piercings shorts shoes]`),
which is why taking one thing off could take everything off: learning is gone, `wardrobe_parts.ini` is no longer read
(it can be deleted), and the respawn is back to control-then-move (only other builds and Restore Story Outfit use it).
Putting on now replays 0x0384FA70's own sequence without its archetype outfit (metaped.cpp `guardedDress`):
`0x01AD8D40(&inv, &created, 2)`, `0x01AD8A60(ped, inv)`, `0x02772770(inv, ped, null, 0, 0, 0)` (fill from the ped's
inventory and wardrobe), `0x027993D0(inv, 1, &built, &failed)` with 0x0384FA70's delegates: built = { {pedHandle, inv,
flag 0, ref 0}, 0x0384FD20 (puts the look on with 0x027782F0, frees the inventory), 0x02FA9450 (copies 0x14 bytes),
0x00004380 (ret) }, failed = { {inv}, 0x02799220 (frees it), 0x013B41F0, 0x00004380 }. pedHandle from the ped pool at
*0x0ABB6918 (base, element size +8, flags +0x28): (flags[idx] & 0xFFFE0000) | idx. Log: `wardrobe: dress NAME in place:
...`; a failure names the step (`no look inventory`, `the look inventory wasn't tied to the ped`, `the game didn't
start the build`) or says the dressing changed nothing.
In game (16:25): the sequence works and nobody moves, but filled with no item (0x02772770 with null) the game dresses
the character in its own record of the look, not the wardrobe's worn flags: each new top came back as the old tank
top. Now the look inventory is filled with every worn wardrobe piece (the new one included), one 0x02772770 call per
{item, style 0}, then built once, so the result is the wardrobe whether the build adds to the look or replaces it.
In game (16:31): tops, hoodies and pants go on in place with the worn list. Two leftovers, fixed: bike shorts weren't in
the categories their wardrobe category lists ("none of the pieces that came off was on the character") and hair /
hair colour "came off" without changing. A piece not found by category now comes off by taking the clothes off and
dressing the character in the wardrobe without it; hair and body pieces say the game keeps them (put another on).
In game (16:33): dresses, Shirts, bras and bikini pieces "went on" with `0 off`: only a worn piece from the same menu
category was taken off, so the tank top and pants stayed worn over them. A new piece now replaces every worn piece
sharing a place on the body (wardrobe.cpp `placesOf`: top, legs, outer, vest, bra, feet, socks, head; a bra replaces
the top, a top doesn't replace the bra).
Underwear (16:46, asked for): Take Off Everything and Stay Undressed now take `undies`, `bras`, `lingerie` and `swimsuit`
(with alt / proxy) off too, as clothing (only on a ped with a body under it, or Jason / Lucia). The body layers stay.

## 0.10.0 (2026-12-08): clothing on any ped (GitHub issue #1, nvianin's path)

nvianin (issue #1) described a CMetaPed load-and-equip path they tested under larp on 1.0.2.1, for NPCs and spawned
peds. Checked against game_scarlett_master.exe 1.0.2.1 (capstone, `tools/re/wardrobe` scripts) before any code:

- **0x02F800E0 is the game's own StreamAndEquipItem** `(CPed*, u32 item, u32 pack, void* extra or null)`, and it is
  nvianin's path step for step: gender = 0x04EAD9E0(model info +0x264) ^ 1, i.e. the field is neither 0 nor
  0xF6A70676; **0x01A67930** BuildItemKey(key, item, gender, pack) (writes item +0, pack +4 (0 -> default 0x44E21C90),
  (gender << 4) | 1 at +8, 0x00 0x03 at +9 / +10, 0xFF at +11; an unknown item zeroes the key); then **key[10] = 0x0F**
  (every LOD: nvianin's "LOD / stream mask" is the game's own line at 0x02F80124). If 0x019E4DD0 (IsMetaPedAssetResident)
  says it's loaded, DirectEquipItem **0x019E4E60** `(CPed*, key*, u8 mode 1, u64 0, Delegate*, Delegate*)` with empty
  delegates; otherwise **0x007A0E80** RequestMetaPedAsset `(key* out, const key*, u32 0, const float pos[4],
  Delegate*, Delegate*)` with delegates whose completion equips later. 0x007A0E80 copies the two delegates as 32-byte
  blocks (args 5 and 6) and passes pos on: 16-byte aligned (nvianin: vmovaps at 0x00B46DFC). out = the key if taken,
  else the game's invalid key.
- nvianin's GetMetaPedComp **0x050A16E0** is a copy of 0x00FE83B0 (the MetaPed lookup Kerosene already uses: same
  globals at 0x0ABBEECC). The ped pool at 0x0ABB6918 is the one 0.9.2's dressing reads.
- Two script commands sit on top of the same routines, and need no script callback:
  - **`_0x33E80177B03DA5B6` (Ped, key bytes 0-7, key bytes 8-11, BOOL) -> BOOL** (impl 0x03EB8F90, 5 argument cells):
    resolves the ped from its reference (0x0526E340), checks the key (0x00369730), calls 0x019E4E60 with mode 2 - flag
    (TRUE: 1, as 0x02F800E0) and empty delegates, then records the piece in the ped's look record (0x012E8B80).
  - **`_0xD91AA37E72B91618` (Ped, item)** (impl 0x03E99E20): finds the item for the ped's type (0x00065FB0) and calls
    RemoveMetaPedItem **0x019E50C0** (ecs handle, item, 0); a bundle goes through 0x027AB790.
  - `_0xAAB1DA038E5C18C0` (Ped, item, style, callback, int) builds the key and requests it, but takes a script callback
    (0x05DC2E70): not usable from a plugin.
- 0x019E4E60 -> 0x02778520 refuses a ped without a draw proxy (+0x28), needs the piece loaded (0x02778940) and queues
  the change as a job holding the ped's pool handle (the game's own lifetime handling).

What Kerosene does (metaped.cpp `pieceKey` / `requestPiece` / `pieceLoaded` / `wearPiece` / `removePiece`, wardrobe.cpp
`wearOnPed`): the key as 0x02F800E0 builds it; if not loaded, 0x007A0E80 with empty delegates (0x02F800E0's own
fire-and-forget form), asked again every second and polled every frame for up to 6 s; the categories the piece
replaces taken off with 0x027AB720 (clothing only on a ped with both body layers or a story character, accessories and
hair always; the wardrobe category's `kParts`); then `_0x33E80177B03DA5B6`. Nothing is left waiting inside the game:
StreamAndEquipItem's async completion (and so the teardown crash nvianin hit at 0x04FAF65F when an AI ped streamed
out) isn't used, and the script command finds the ped again at the moment of the call or does nothing. Pieces Kerosene
put on are remembered per ped and come off with `_0xD91AA37E72B91618`. Guards: build stamp and image size, the first
bytes of 0x01A67930, 0x019E4DD0 and 0x007A0E80, both natives present, every call under SEH (a fault switches it off).

Log lines: `wardrobe: NAME on PED: key LO HI gender G, loaded in S s (N requests), took off [cats], look A -> B
components, changed|UNCHANGED`; failures name the step (`no key`, `request refused`, `not loaded after 6.0 s`, `the
game refused it`).

In-game check:
1. NPC Inspector: select a nearby ambient ped, Clothing > Hats & Caps > any cap. Expect the cap within about a second
   and the log line ending `changed`. Then a T-shirt: the ped's top is replaced.
2. Put On by Kerosene > the cap: it comes off (`took ... off ...: changed`).
3. Peds > spawn a ped, select it (Select Aimed Ped or the scan), dress it; then become a model in Peds and use
   Wardrobe > Clothing For This Model.
4. Take Off Everything on the selected ped: as for you (accessories only on a model with no body under its clothes).
5. Unknowns to watch: whether the catalog (Jason's and Lucia's pieces) fits ambient bodies (UNCHANGED lines say no),
   and which gender value is male (the key's +8 byte is logged).

## 0.10.0, second pass: one wardrobe for any ped, and the full catalog

**The catalog is complete.** Reports said the Wardrobe "only lists owned items". The game's item catalog
(`pack/story000/story000.rpf/data/itemdatabase/catalog_sp.rpf/catalog_sp.zmt`, 27,114 items) has two clothing
classes, named by joaat: `clothing` (0xC2286F01, 4,859 items) and `cosmetic` (0xB9B40A57, 1,452): the 6,311 items in
`wardrobe_catalog.inc`. The other classes are `vehiclemod` (14,401), `weapon_mod` (1,555), `document`,
`collectible`, `consumable`, `vehicle`, `weapon`, `Property`, `Ammo` and a few unnamed ones; only `clothing`,
`cosmetic` and an unnamed 63-item class (0x89AAD2B0, body presets, no clothing types) carry the gender tags. The
other catalogs in that folder are shop, price, awards, unlocks and rank tables. The cause was the Wardrobe's own
switch: Wardrobe Items Only started on (`g_ownedOnly = true`). It starts off now. (vicerpf's recursive `ls` of the
20 GB story000.rpf stops with a bus error on a mounted drive; listing it without `-r` and `cat` of the one path work.)

**What a ped wears, by item** (game_scarlett_master.exe 1.0.2.1):
- RemoveMetaPedItem **0x019E50C0** `(u32 ecs handle, u32 item, u32 hide proxy)`: MetaPed object (0x00FE83B0), default
  flags (0x04E59150 +0x2A), then 0x039989B0 (meta, item, flags, hide), which walks the component list at meta +0xC8
  (count +0x98, blocks +0xA0: the same list as +0x160 / +0x168 from the MetaPed object) with 0x027A9BC0 and matches
  **definition +0x50 == item**; the removed record is the 0x14 bytes at the pointer in **entry +8**. Then the look's
  rebuild (0x02798B60) and, with hide set, HideProxyDrawable 0x039985D0. The script command `_0xD91AA37E72B91618`
  ends here too, but only for items in the item database for the ped's type, so an NPC's own pieces need the direct call.
- So every component gives its item (+0x50), category (+0x54) and, in its record, its 12-byte key. Kerosene takes a key
  from the record only when the item at its start matches and byte 11 is 0xFF (it scans the first 0x20 bytes).
  Byte 8 is (gender << 4) | 1 (0x01A67930), byte 9 gets 0x04 from 0x007A0E70, byte 10 is the LOD mask.
- 0x0384FA70 (dress from the archetype outfit) needs a persistent character: there's no "dress this NPC in its default
  outfit" call, so Put Clothes Back restores the look Kerosene saved before its first change.

**What Kerosene does** (wardrobe.cpp "One wardrobe for any ped", metaped.cpp `worn` / `removeItem` / `bodyGender`):
Wardrobe while you're a model (`game::basePed() != me`), NPC Inspector > Clothing and Peds > Spawner > Clothing open
the same rows on the ped's live look: Wearing Now (pieces grouped by item, body and face left out), Clothing and Hair &
Body (the key, loaded, what it covers off, put on), Take Off Everything, Stay Undressed (NPCs: every 0.4 s while on),
Put Clothes Back (removes what wasn't in the saved look, loads the missing pieces together and puts them on), Outfits
(`outfits.ini` `model.NAME_N` = keys `LO:HI`), Dress Like Me / Dress Me Like This Ped (a key made for the other body is
built again for this one, same item and pack; pieces with no version are reported). The ped's gender is read once per
ped, category counts once per gender, and per-ped state (keyed by handle, checked against the model) is dropped every
2 s when the ped is gone.

Lab: `mped items` logs every piece on you: item, category, definition, the key from its record (or NONE) and where in
the record it was found. In-game check: as a model from Peds, `mped items`; every catalog piece should show a key at
record +0 (else Put Clothes Back falls back to the catalog's key for the piece).

### In game (09:50-09:57): unowned pieces for Lucia, hair colours on an NPC
- Lucia, unowned pieces: `give item ...: frame 0 status 5`, `wardrobe: give ... -> 1`, then the piece never appears in
  the wardrobe ("the game wouldn't add"). Now: the piece goes on her live look (wearOnPed on the story ped), the wardrobe
  pieces it replaces are unworn in the wardrobe, and the item is remembered for the session (no second 2 s give).
- G F M Fap 02, "hair colours" (they were Facial Hair & Brow Color items: catalog type 0x46495AE7, a single component of
  type 0x104DDB0A, the tint type that 0x027C65E0 (native `_0x18BF4B8DCC2DA693`) treats apart): each one added a component
  (22 -> 23 -> 24 ...) and none replaced the last. Now, after a piece goes on, the other pieces in the categories it went
  into are removed by item (covering clothing only over a body), and the log line says `went into [...] replaced [...]`.
  The ped's own hair isn't a catalog hairstyle; a colour on it is reported (put a Hairstyles piece on first).
- Six colours had no key for her body ("the game has no such piece for this body"): cosmetics carry no gender tag, so
  the lists now ask the key builder (0x01A67930, no ped needed) once per body type which pieces have a version
  (`wardrobe: N of 6311 catalog pieces have a version for body G`). Body 0 = female in game.

## Story models' bodies, and Wearing Now (0.10.0, 2026-12-08)

cs_mandy (in game under larp): Take Off Everything said "no body under its clothes" and only took her accessories,
and Wearing Now listed her skin parts (taking one off left a hole). Her look has neither basetops nor basebottoms; its
categories are mostly in no category table. Hashing candidate names found: bodyuppers 3817131D and bodylowers 44925BFD
(her body layers), skintone 2B7F9BC8, brows 7C50AD43, browscolor BC5D1108, lashes 83A664E7, lashescolor BB5A1E47,
haircolor 83BC550A, makeuplipstick 9F7CE58F, makeupeyeshadow 8CBFFD53, makeupeyeliner 424F80A0, eyecaps F87BA513,
fingernails B7F3ECA1. Still unnamed in her look: E52A2D00 6DD0C267 B9CB66E9 127BFC6A 767601EE E740422F 7BEA1930
90DCC65A 7FEA21F5 1BF7ABF8 3D021A99 5CD3731A 0FB7213C B3024C9F. metaped.cpp now counts bodyuppers + bodylowers as a
body, treats the rest as body parts, and Wearing Now only lists clothing, accessory, hair and beard categories, catalog
pieces and pieces Kerosene put on. Her own pieces have no key in their records ("34 pieces, 0 with their own key"), so
Put Clothes Back puts her back into her own look (matched against the pieces of looks Kerosene has put on) instead.

## Outfits for any ped (0.10.0, 2026-12-08)

No ped outfit was ever kept: outfitKey was `model.` + the shown name in lower case ("model.cs mandy_1"), and
saveOutfits drops keys with a space (a guard from the 0.4.0 header bug), so the value was lost when the file was
written. The simulator's test ped wasn't in the lists (its key was "0x..."), which hid it. Keys are now the model's own
name; the old key is read as a fallback. Wearing an outfit is now a difference against piecesOn (listable categories,
catalog and Kerosene's pieces), with hair and, on a ped with no body, covering clothes only removed once replaced. A
story model's pieces have no key in their records, so an outfit stores its character look (learned from the pieces
each look Kerosene put on) plus the keyed extras and the look pieces that were off. Jason / Lucia outfits store
`live:ID` for the pieces on the live look only.

Later the same day: outfits are ten slots for any model (`slot.N = model|outfit`), shown on every Outfits page; one of
another model makes you that model (game::setPlayerModel) or swaps the NPC for a new ped of it where it stood, then
dresses it. Per-model entries from earlier builds move into free slots when an Outfits page opens.

## 0.11.0 (2026-12-11): the catalog audited piece by piece, and what lies outside it

Reports (user, #76, #89): Jason's "Bras & Bikini Tops" held his long-sleeve tops; Net Sleeveless (untagged) showed for
Jason; ~200 pieces showed as "Item XXXXXXXX". What the game's own data says (decoded with tools/re, details in
AUDIT-0.11.0-categories.md and tools/re/wardrobe_audit/):
- **Text.** The base game's English text (data.rpf/8410e9bb60b98d7e.rpf) misses the story pack's: its own English
  archive is story000.rpf/4c1f373f979f756c.rpf (1,227 tables, 253,786 strings; the 13 sibling archives are the other
  languages, Simplified Chinese 0405099303746447). With it 125 of 194 unnamed pieces have names; 69 have no label at all.
  Wardrobe pieces only carry labels 00DCA6E6 / 1E32A1BB (name; for tattoos 00DCA6E6 is the stage, 1E32A1BB the design)
  and 73186832 (colour / variant).
- **Shops** (catalog_shop_sp): 27 shop types, 453 store menus, in Jason / Lucia pairs (clothing, barber vs salon, two
  tattoo parlours, Lucia's nail salon). No tagged piece is sold to the other character, so "sold only to X" decides
  the 1,405 untagged pieces. Section names are text keys ("Base Layers", "Swim Shorts", "Long Nails").
- **Awards / unlocks / prices / ranks**: rank 1's award E3A29974 unlocks the starting set (25,015 items); award
  370622CB locks 304 pieces that 001414A1 unlocks again (a story milestone). catalog_unlocks_sp is only an index.
- **Other classes**: 89AAD2B0 is `phone_mod` (44 named phone cases in slot 851847C4, not body presets as noted above);
  A9BB2DF5 `container` (15 bags whose model is a MetaPed item); the rest are weapon finishes, loot, food, tools, tokens.
- **Outside the catalog**: kit_settings' item table (6620474a/b3378752) lists 1,232 MetaPed items (1,289 item/pack
  keys) that aren't catalog items, and its story outfit sets (3709d052) 99 more (45 clothing, 54 base-look parts). They
  load by key (item, pack, (gender << 4) | 1, 0, LOD 0x0F, 0xFF), which Kerosene builds itself (wardrobe.cpp extraKey):
  the game's key builder only knows catalog items. NPC outfits proper live in `.#kit` files in
  packs/base/data/character_kits_streamed.rpf (not extracted yet), cutscene-only pieces in packs/base/models/metapeds_cutscene_*.rpf.
In game to check: an Extra Pieces kit hat on Jason (`wardrobe: ... key ... changed`), a phone case (`phone case ... equip -> 1`).

## The game's text in every language (0.11.0, for the locale files)

Text archives (vicerpf `convert` -> one JSON per table, keys are joaat label hashes). Base game in `data.rpf`, story
pack in `pack/story000/story000.rpf` (open it with `--exe game_scarlett_master.exe`, two folders up):

| Language | data.rpf | story000.rpf |
|---|---|---|
| English | 8410e9bb60b98d7e | 4c1f373f979f756c |
| Simplified Chinese | 41ae4b784153eee6 | 0405099303746447 |
| Traditional Chinese | 0e8470e5b16f8949 | 05a2dcbe4c0a0b53 |
| French | e545f7a2abc3d827 | bb0a680f74cbc517 |
| German | fca18b796e4f082d | d1b5e9e495077cef |
| Italian | 171e842fc8904b0a | 8fefaa5512dd40a1 |
| Spanish (Spain) | cc84237a2f2ac362 | 1dfdafd547a8b675 |
| Spanish (Latin America) | 0c8f5ad65275e37d | 39cfba6b4cf5028e |
| Brazilian Portuguese | 661a07b6b851a2b6 | 4e7045bf72e7a731 |
| Polish | 7d7a577c510459de | eaa7edd666888de9 |
| Russian | 8a9c24ad5a127dc9 | ec97d654b1df3e44 |
| Japanese | b02ce5b0b8c589ea | d297daa4fe93e1f8 |
| Korean | b2e07982db85140e | 5141cd1de39048d8 |

Wardrobe names per language: `gen_wardrobe2.py ... --zh <that language's merged text JSON>` with the `（…）` separator
and the 短甲/长甲 nail words swapped for the language's (the output's `zh` field is then that language). It reproduces
the shipped English and Chinese names exactly (6,311 of 6,311). Vehicle names: the label is joaat(model name). Weapon
names: the weapon table `8756a159d58e61f7.json` in the text archive (the same English name elsewhere in the text can
be another sense: "Driver" the chauffeur, not the golf club).
