# Designing a Puck screen

## The canvas

- 360×360 pixels, but **round**: the corners don't exist. At height `y`, the visible width is
  `2 * sqrt(180² - (y - 180)²)`. Near the top and bottom it narrows fast (at y = 40 it's
  only ~220 px wide). Keep text at least ~12 px inside that circle.
- Black background. White for the main thing, gray (`kGray`) for labels and secondary text.
- One idea per screen, readable from across a desk: a big number or icon in the middle, a small
  label above it, detail below. Look at `viewBigBullet()` and `viewWeather()` before designing.
- Typical layout used by the built-in apps (y = vertical center):
  - y ≈ 38–44: small title or app label (16 px, gray)
  - y ≈ 140–190: the hero (40–48 px text, an icon, a ring)
  - y ≈ 230–290: one or two lines of detail (14–20 px)
  - y ≈ 326: page dots (drawn automatically; keep clear below ~310)

## Fonts

Montserrat (LVGL built-in), enabled sizes only: **12, 14, 16, 20, 24, 28, 32, 40, 48**
(`&lv_font_montserrat_24`, ...). Using another size fails to link; enabling more sizes costs
flash (edit `include/lv_conf.h` and say so in `DECISIONS.md`). Built-in symbols such as
`LV_SYMBOL_WIFI` and `LV_SYMBOL_WARNING` are available.
Montserrat has no emoji and only basic Latin plus a few symbols, so test any unusual characters.

## Helpers in `src/ui/ui.cpp`

- `text(parent, str, font, color, cx, cy, width = 0)`: a centered label at (cx, cy). With
  `width`, it wraps and centers inside that width.
- `plain(parent)`: an empty, unstyled container (no padding, border or scroll). Use it for
  shapes: set size, `bg_color`, `radius` (`LV_RADIUS_CIRCLE` for dots).
- `at(obj, cx, cy)`: center an object at screen coordinates.
- `button(parent, label, cx, cy, w, h, callback, user)`: menu-style button. App screens
  normally don't need buttons; taps go to the app.
- `hex(0xRRGGBB)` → `lv_color_t`. Colors: `kWhite`, `kGray`, `kDim`, `kAmber` (warnings),
  `kRed`, `kGreen`, `kFriend` (blue accent).
- QR codes: `lv_qrcode_create(parent, size, dark, light)` + `lv_qrcode_update()` (see
  `buildPhoneSettings()`).
- Images: PNGs are decoded and scaled by `tailImage()` (Flighty). Small images are better drawn
  from shapes (Weather's icons are all `plain()` circles and rects) or pixel art
  (`pixelArt()` in `intro.inc`).

## States every app needs

Show something useful in each; never leave the screen blank:

- **Loading** (first fetch since boot): a short "Loading …" line.
- **Offline / unreachable** with no data yet: `LV_SYMBOL_WIFI` or `LV_SYMBOL_WARNING` in
  `kAmber` plus one line of what to do.
- **Stale** (have old data, refresh failing): keep showing it, add a small "updated 12 min ago".
- **Nothing to show** (no trains, no flights): say so plainly.
- **Not set up** (needs a setting): say where to set it ("In Customize, …").

`viewFlight()` has all five; copy its structure.

## Performance

- Building a screen is cheap, but don't rebuild it more than needed. That's what the signature
  in `fillMainContent()` is for. A countdown that moves every 5 s is fine; every frame isn't.
- Keep object counts modest (tens, not thousands). Decode and scale images once and cache
  them (see `tailImage()`), never on every rebuild.
- Animations: LVGL `lv_anim_*` or the frame-driven pattern in `intro.inc` (state updated
  from `Ui::update()` using `lv_tick_get()`). Never block or `delay()` on the UI thread.
