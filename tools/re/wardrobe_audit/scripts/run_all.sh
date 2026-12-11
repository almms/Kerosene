#!/bin/sh
# Rebuild everything in /home/claude/re/out/completeness from the game files (decoded JSON goes to /tmp/dec).
set -e
S=$(dirname "$0"); T=/home/claude/re/tools/re; X=/home/claude/re/x; D=/tmp/dec
mkdir -p $D
python3 $S/psin2.py $T/cat/catalog_shop_sp.zmt     $D/catalog_shop_sp.json
python3 $S/psin2.py $X/catalog_price_sp.zmt        $D/catalog_price_sp.json
python3 $S/psin2.py $T/cat/catalog_awards_sp.zmt   $D/catalog_awards_sp.json
python3 $S/psin2.py $T/cat/catalog_unlocks_sp.zmt  $D/catalog_unlocks_sp.json
python3 $S/psin2.py $X/catalog_rank_definitions_sp.zmt $D/catalog_rank_definitions_sp.json
python3 $S/psin2.py $T/cat/kit_settings.zmt        $D/kitset.json
python3 $S/psin2.py $T/shop_swatches.zmt           $D/swatch.json
python3 $S/psin2.py $T/cat/kitped_definitions.zmt  $D/kitped.json 890aca98
python3 $S/psin2.py $T/cat/outfittagcatalogue.zmt  $D/otc.json 9e7a91d4
python3 $S/psin2.py $T/cat/metapeds.zmt            $D/metapeds.json dd77771e
python3 $S/psin2.py $T/pedgarmentpresets_v2.zmt    $D/gp.json 8419ab01
python3 $S/mpmodels.py $X/metaped_models.zmt       $D/mpm.json
python3 $S/build_flags.py
python3 $S/build_extra.py
