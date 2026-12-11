import re
KW=[ # (regex, expected categories)
 (r'\bbikini (top|bra)|\bbra\b|bralette|bandeau|bustier|sports bra|tube top', {'Bras & Bikini Tops'}),
 (r'bikini bottom|thong|briefs|boxers|undies|panties', {'Bikini Bottoms & Leggings'}),
 (r'leggings|tights', {'Bikini Bottoms & Leggings','Leggings'}),
 (r'swimsuit|bodysuit|leotard|one-piece', {'Bodysuits & Swimsuits','Coveralls & Unitards'}),
 (r'\bdress\b|jumpsuit|romper|playsuit|gown', {'Dresses & Jumpsuits'}),
 (r'skirt|skort', {'Skirts'}),
 (r'\bshorts\b|trunks', {'Shorts','Bikini Bottoms & Leggings'}),
 (r'pants|jeans|trousers|cargos|chinos|joggers|sweatpants|slacks|overalls', {'Pants'}),
 (r'hoodie', {'Hoodies'}),
 (r'sweatshirt|sweater|cardigan|jumper|pullover|crewneck', {'Sweatshirts'}),
 (r'jacket|coat|blazer|windbreaker|parka|bomber|anorak|poncho|robe|kimono', {'Jackets & Coats'}),
 (r'\bvest\b|gilet', {'Vests & Gilets','T-Shirts & Tops','Body Armor'}),
 (r't-shirt|\btee\b|tank\b|tank top|camisole|crop top|polo|jersey', {'T-Shirts & Tops','Shirts'}),
 (r'shirt\b|blouse', {'Shirts','T-Shirts & Tops'}),
 (r'shoes|sneakers|boots|heels|stilettos|sandals|slides|flip-flops|loafers|trainers|pumps|mules|clogs|flats|oxfords|moccasins|wedges|slippers', {'Shoes'}),
 (r'socks', {'Socks'}),
 (r'\bcap\b|\bhat\b|beanie|visor|beret|bandana|headband|headscarf|durag|do-rag|fedora|cowboy hat|trucker|snapback|bonnet|turban|hood\b', {'Hats & Caps','Masks'}),
 (r'helmet', {'Helmets'}),
 (r'mask|balaclava|gaiter|face wrap', {'Masks'}),
 (r'shades|glasses|aviators|goggles|sunglasses|spectacles', {'Glasses'}),
 (r'headphones|earbuds|headset', {'Headphones & Earbuds'}),
 (r'necklace|chain|pendant|choker|scarf|bolo', {'Necklaces & Chains'}),
 (r'watch\b|chrono', {'Watches'}),
 (r'bracelet|bangle|cuff\b|wristband', {'Bracelets'}),
 (r'\bring\b|rings\b', {'Rings','Piercings & Earrings'}),
 (r'gloves|mittens', {'Gloves'}),
 (r'\bbag\b|backpack|purse|satchel|tote|fanny|pack\b', {'Bags'}),
 (r'armor|armour|guard\b|plate carrier', {'Body Armor'}),
 (r'earring|stud|hoop|piercing', {'Piercings & Earrings'}),
 (r'coveralls|unitard|hazmat|suit\b', {'Coveralls & Unitards','Outfits & Uniforms','Pants','Jackets & Coats'}),
 (r'towel|onesie|outfit|uniform|costume', {'Outfits & Uniforms'}),
]
def expect(name):
    n=(name or '').lower(); hits=[]
    for r,cats in KW:
        if re.search(r,n): hits.append((r,cats))
    return hits
