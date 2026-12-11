# Data generators for the Wardrobe and Animations menus

These rebuild `src/wardrobe_catalog.inc` and `src/animations_data.inc` from the game's files. Paths at the top of
each script point at the analysis workspace they were run in; adjust them to your extraction folder.

1. Extract with vicerpf (`tools/bin/vicerpf`):
   - `pack/story000/story000.rpf/data/itemdatabase/catalog_sp.rpf/catalog_sp.zmt` (item catalog, PSIN)
   - `data.rpf/data/scenario/info/*.zmt` and `data.rpf/data/scenario/conditionalanims/*.zmt`
   - the English text tables (`data.rpf/8410e9bb60b98d7e.rpf`, converted to JSON)
2. `cat.py` decodes the catalog items (`items.json`); `dec.py` decodes the whole catalog (`cat_sp.json`), whose
   map `50b297c8` holds each item's localisation labels.
3. `gen_wardrobe.py` writes the wardrobe catalog (names, colours, categories, gender tags).
4. `walk.py` + the scenario step in the session notes write `scen.json`; `gen_scen.py` writes the animation list.

`psin.py` / `dec.py` are a small PSIN (PSO v122) reader: block table, LSCH schema, arrays (types 82/92),
sorted maps (type 113: { u64, u64 ref, u16 count }), hash pools (type 77).

`catalog_classes.py items.json` lists the catalog's item classes (clothing, cosmetic, vehiclemod...) and which carry a
gender tag: a check that the Wardrobe has every piece (0.10.0: clothing + cosmetic = the 6,311 items).

## 0.11.0: the audited catalog

`gen_wardrobe2.py` replaces `gen_wardrobe.py`. Inputs come from `make_catalog_inputs.py` (items.json and cat_sp.json as
above, plus the English and Chinese text of the base game and the story pack: the story pack's English names 125 pieces
the base text doesn't). The audit's data is in `wardrobe_audit/`: `overrides.json` (gender and category per piece, with
the reason), `display_names.json` (each category's name for men and for women), `renames.json` (tattoo design first,
nail lengths, duplicates numbered), `flags.json` (shops, prices, awards, unlocks per piece) and `extra_items.json`
(pieces outside the catalog: kit table, story outfit sets, phone cases); `wardrobe_audit/scripts` rebuilds them.

    python3 make_catalog_inputs.py items.json cat_sp.json en,en_story zh_base,zh_story inputs/
    python3 gen_wardrobe2.py inputs/catalog_all.json inputs/text_en_all.json ../../src/wardrobe_catalog.inc --data wardrobe_audit --zh inputs/text_zh_all.json
    python3 merge_locales.py ../../src/wardrobe_catalog_locale.json wardrobe_audit/display_names.json ../../data/locales

## 0.11.0: ped bodies (Wear Their Look > Match Body)

`gen_ped_bodies.py` writes `src/ped_bodies.inc`: for each human model in `data/peds.txt`, the body it's built on (man,
woman, XXL, bodybuilder, child, infant) and its scale, from the `FragName` and `Scale` of
[DurtyFree's GTA VI data dumps](https://github.com/DurtyFree/gta-vi-data-dumps) `peds.json` (build 1.0.2.1). Match Body
puts a woman's look on Lucia and a man's on Jason from it. Run it again after `peds.txt` changes:

    python3 gen_ped_bodies.py path/to/gta-vi-data-dumps/peds.json
