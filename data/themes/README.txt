KEROSENE CUSTOM THEMES
======================

Put a theme file (anything.ini) in this folder, open the menu, and pick it in
Settings > Appearance > Accent Color, under the built-in themes. That's it.
- New files are found every time you open the menu (or use Settings > Appearance > Reload Themes).
- While a theme is selected, saving its file applies the change within a second, so you
  can edit it with the game running.
- Images are PNG files in this folder (or a subfolder: banner_image = mytheme\banner.png).
- Copy midnight_gold.ini to start. Every key is optional.

GENERAL
  name = My Theme             name shown in the menu (default: the file name)
  base = Neon Pink            built-in theme to start from: Vice Violet, Neon Pink, Ocean Cyan,
                              Sunset Drive, Miami Mint, Christmas (brings snow, candy cane)
  accent  = #FF3EA5           main accent (selection, sliders, gradients)
  accent2 = #2EE6FF           second accent (gradients, side bars)

COLOURS  (#RRGGBB, #RRGGBBAA, or r,g,b / r,g,b,a with 0-255)
  banner_top, banner_bottom   banner gradient
  title_bar                   page title bar
  breadcrumb                  path bar under the title
  panel                       behind the rows
  row_stripe                  every other row
  description                 description box
  footer                      key-hints footer
  scrollbar                   scrollbar track
  text, text_selected, text_dim, text_muted, text_shadow
  toggle_on, toggle_off, toggle_track
  badge_exp, badge_na         EXP and N/A badges
  badge_new                   NEW tags and the dots that lead to them (0.11.0; leave it out: the theme's accent)
  selection_color             selected row highlight (default: accent)
  border_color                frame around the whole menu (needs border_width)
  glow_color                  glow around the whole menu (needs glow_size; its alpha sets the strength)

SIZES  (fractions of the screen, like the defaults below)
  banner_height = 0.088       title_height = 0.036        breadcrumb_height = 0.024
  row_height = 0.0335         footer_row_height = 0.021   padding = 0.012
  text_title = 0.022          text_row = 0.018            text_description = 0.015
  text_small = 0.0135         text_footer = 0.0125
  text_scale = 1.0            multiplies every text size (0.5 - 2)
  size_scale = 1.0            multiplies the banner, bars and rows (0.5 - 2)
  rows_visible = 11           rows shown before scrolling (4 - 20)
  border_width = 0            frame thickness in pixels
  glow_size = 0               glow size in pixels

IMAGES  (PNG)
  logo_image                  replaces the Kerosene logo in the banner (logo_scale = 1.0 sizes it)
  banner_image                stretched over the banner      (banner_image_opacity = 0-1)
  background_image            stretched behind the rows      (background_image_opacity = 0-1)
  selection_image             replaces the selected-row highlight (selection_image_opacity = 0-1)
  description_image           stretched over the description box
  footer_image                stretched over the footer

ON / OFF  (1 or 0)
  snow, candy_cane            the Christmas effects (Settings > Appearance > Snow turns snow off everywhere);
                              the built-in Christmas theme also has its lights, holly and icicles (Kerosene\xmas)
  row_stripes = 1             every-other-row shading
  banner_lines = 1            the accent lines across the bottom of the banner
  show_site = 1               "kerosene.gg" in the banner
  show_version = 1            version in the banner
  page_title_images = 1       the stylised page-title images (0: plain text titles)
  selection_bar = 1           the accent bar on the left of the selected row

Lines starting with # or ; are comments. Unknown keys are ignored.
