# Authoring catalogue items

This guide tells you how to add a cosmetic to the catalogue: an avatar part, a
table cosmetic, a backdrop, a palette, a socket table, a featured row or a rule
set. The merge rules, slots, rarities and tint-region pixel rules are in
[`avatar/README.md`](../README.md). That file is the authority. This file does
not repeat all of it.

The loaders read only `*.json` files, so this README is not catalogue data.

## 1. How the catalogue gets to the client and the server

| Reader | When | How |
| --- | --- | --- |
| Client | At build time | The Vite plugin `avatar-catalogue` (`frontend/vite.config.js`) merges the folder with `frontend/scripts/lib/avatarCatalogue.mjs` and bundles the result as `virtual:avatar-catalogue`. `getCatalogue()` (`frontend/src/lib/avatar/catalogue.ts`) parses it with `parseCatalogue` (zod). In `npm run dev` a change in the folder causes a full page reload. |
| Server | At start | `Catalogue::LoadGlobal` (`src/avatar/catalogue.cpp`) reads `avatar/catalogue`, or the folder in `UNI_AVATAR_CATALOGUE`. A JSON change needs a server **restart**. It does not need a C++ rebuild. |
| Rule sets | Both | `rules/` has its own readers: `virtual:rule-catalogue` (client) and `RuleCatalogue::LoadDirectory` (`src/avatar/rules.cpp`). |

The art is **not** in this folder. It is in `frontend/public/assets/...` and
the client loads it lazily by `asset.path`:

- Avatar look slots: `frontend/public/assets/avatar/<asset.path>`
- Table cosmetics and backdrops: `frontend/public/assets/<asset.path>`
- Shop hero art: `frontend/public/assets/shop/heroes/<stem>.png`

The server does not check the art. It checks only the JSON.

## 2. Layout and names

```
avatar/catalogue/
  meta.json                     {"version": 1}
  featured.json                 shop hero ids and themed rows
  sockets/<shape stem>.json     one socket table for each shape
  palettes/<stem>.json          one palette with its swatches
  items/<slot>/<stem>.json      one item; the folder name = its slot
  rules/official.json           free mods
  rules/<stem>.json             one sellable rule set
```

- **Id and file stem:** id `uni:name` gives the file stem `uni_name`. Each `:`
  becomes `_`. Example: `uni:hat_crown` is in `items/head_top/uni_hat_crown.json`.
  The loaders compare the stem and the id, and reject a mismatch.
- **File names:** use only `[a-z0-9_]` (`catalogueFile.test.ts`).
- **Folder = slot:** `items/<slot>/` must equal the item `"slot"`.
- **`order`:** an integer. It must be unique in each slot for items, and over
  all palettes. Use steps of 10 (10, 20, 30) so that you can put an item
  between two items later. The merge removes `order`. The items in a slot are
  sorted by `order`, and the first starter in a slot is the slot default.
- **Ids are namespaced:** an item id must match `<ns>:<name>`.
- **Format:** tabs, arrays of numbers on one line, and a newline at the end of
  the file (`formatCatalogueFile`). The files in `rules/` use 2 spaces.

Slots, in this order (`SLOT_ORDER` / `AvatarSlots()`):
`shape eyes mouth head_top mask bodywear set motif card_face card_back playmat background fx_draw fx_win`.

## 3. Item fields

| Field | Required | Values and rules |
| --- | --- | --- |
| `id` | yes | `<ns>:<name>`. It must be unique over all items, palettes and swatches. It is permanent after the item is sold (see Gotchas). |
| `order` | yes (file only) | An integer, unique in the slot. |
| `slot` | yes | One of the 14 slots. It must equal the folder name. |
| `name` | yes | The English fallback name (see section 8). |
| `asset.kind` | yes | `strip` (480x96, 5 frames that bob) or `still` (1 frame). |
| `asset.path` | yes | The art path, relative to the asset root of the slot (section 1). |
| `asset.bob` | `still` only | Exactly 5 `[dx, dy]` pairs, one for each frame. |
| `asset.masks` | no | At most 1 extra mask file (it holds regions 4-6). |
| `regions` | yes | 0-6, and at most `3 * (1 + masks.length)`. |
| `tint` | no | `mask` (default), `multiply` (needs `regions: 1` and no `masks`), `none` (needs `regions: 0`, no `masks` and no `default_colors`). |
| `default_colors` | no | A `#rrggbb` value or a swatch id. Not allowed on a `shape`. Max entries: `regions`, or `regions - 1` on a `motif` (region 1 follows the skin). The tests require one entry for each colored region. |
| `rarity` | yes | `basic common rare epic special`. `basic` is used for starters and **only** for starters. |
| `price` | yes | An integer >= 0. |
| `starter` | no | Every account owns it, and the shop does not sell it. `shape`, `eyes` and `mouth` each need at least one starter. |
| `socket` | `still` part | `eyes mouth head_top body_center`. It is required for a still in `eyes mouth head_top mask bodywear`. |
| `shapes` | no | Shape ids that the item supports. If you leave it out, the item supports all shapes. |
| `hidden` | no | Not in the shop. You can still equip it if you own it. The server does not sell it. |
| `unlisted` | no | Not in the shop until it is granted. The server does not sell it. |
| `secret` | no | `{ "hint": "..." }`. The shop never lists it (client only; also set `unlisted`, see Gotchas). |
| `available_from` / `available_until` | no | ISO UTC, `until` is exclusive. Use the full form `2026-12-01T00:00:00Z`: the server compares the strings with its own clock in that format. `until` must not be before `from`. |
| `added` | no | An ISO date. The shop shows NEW for 30 days after it and lists it in the New row. |
| `sale` | no | `{ "price", "from", "until" }`. The price must be below `price`. **Display only:** the shop shows the sale price and the percent off, but the server still charges `price` (it does not parse `sale`). Do not run a sale until the server charges the sale price. |

The server ignores `added`, `sale`, `secret` and `name`, except that `name`
must be a string. The client schema is not strict, so an unknown key or a key
with a typo is silently dropped by **both** loaders. Check the spelling (US
English: `color`, `body_center`).

The server sells an item (`Catalogue::IsBuyable`) when it is not a starter,
not `hidden`, not `unlisted`, and inside its window. `fx_*` items are never
sold.

## 4. Recipes for each slot

### Avatar look slots (`shape eyes mouth head_top mask bodywear set motif`)

A **strip** draws the full 5-frame animation itself. Use it for shapes, faces,
bodywear, sets and motifs. Copy from `items/bodywear/uni_body_scarf.json`:

```json
{
	"id": "uni:body_scarf",
	"order": 10,
	"slot": "bodywear",
	"name": "Scarf",
	"asset": {
		"kind": "strip",
		"path": "bodywear/uni_body_scarf.png"
	},
	"regions": 1,
	"default_colors": ["basic:orange"],
	"rarity": "rare",
	"price": 160
}
```

A **still** is one 96x96 frame. The client puts it on the shape socket, plus the
bob of the frame (`sockets.ts`). From `items/head_top/uni_hat_crown.json`:

```json
	"asset": {
		"kind": "still",
		"path": "head_top/uni_hat_crown.png",
		"bob": [
			[0, 0],
			[0, -1],
			[0, -2],
			[0, -1],
			[0, 0]
		]
	},
	"regions": 1,
	"default_colors": ["basic:yellow"],
	"rarity": "epic",
	"price": 400,
	"socket": "head_top"
```

- `stillPlacement.test.ts` bakes each still on each shape. It fails if a pixel
  is cut off by the frame, or if less than 25% of the part covers the top 32
  rows of the shape.
- A `shape` uses `tint: "multiply"` with `regions: 1` (`uni:classic`). It has
  no `default_colors`, and it needs a socket table (section 6).
- A `motif` region 1 follows the skin. Its frames must be opaque over the full
  96x96 cell with hard alpha (see the motif test).
- A `set` is the full player. When the player wears it, it replaces the shape,
  the motif and each part slot (`slotRules.ts`). A set does **not** grant
  child items. No field for this exists. Flat pre-styled art uses
  `tint: "none"`, `regions: 0` (`uni:set_astronaut`). Give a set a shop hero
  image: the item stage shows `shop/heroes/<stem>.png` for sets.

### Table cosmetics (`card_face card_back playmat`)

All of them are `still`, with 5 `[0, 0]` bob pairs, `regions: 0` and
`tint: "none"` (the test checks this). The server rejects them in avatar
loadouts. You equip them through `/cosmetics/me`.

| Slot | `asset.path` | Art |
| --- | --- | --- |
| `card_face` | A **folder**, for example `cards/skins/midnight` | A full card skin. The preview uses `<path>/7.png`. The tests also require `0.png`, `border.png` and `jolly_draw4.png`. Cards are 43x60. |
| `card_back` | A file, for example `cards/backs/stars.png` | 43x60. |
| `playmat` | A file, for example `playmat/dusk.png` | 1920x1080. Also supply `<name>_mobile.png` (1080x1920) next to it. |

#### Per-face art (`asset.faces`, `card_face` only)

A `card_face` asset may map single faces to their own PNG in `asset.faces`:

```json
"asset": {
	"kind": "still",
	"path": "cards/skins/midnight",
	"faces": { "skip": "cards/skins/midnight/skip_alt.png" },
	"bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
}
```

- Keys: `background`, `border`, `0`-`9`, `skip`, `reverse`, `+2`, `jolly`,
  `jolly_draw4`. Any other key is rejected (zod and the server).
- Values: a `.png` path under `frontend/public/assets/` (no leading `/`, no
  `..`) or `content:<sha256>`. The object must not be empty.
- A face is drawn from `faces[name]`, then `<path>/<name>.png`, then the base
  art `cards/<name>.png`. This applies in matches (3D atlas and 2D cards) and
  in the shop preview.
- A skin with its own folder defines every value face. A skin with no folder
  sets `path` to `cards` (the base art) and defines only the faces it maps.
- The item view Art mode shows a large card and a row with every defined
  value face.
- The publish CLI hashes every `faces` PNG to `content:<sha256>` and uploads
  it, so a live-content skin can ship new faces. The `path` folder stays a
  built-in path.

### `background` (table backdrops)

From `items/background/uni_backdrop_dusk_sky.json`:

```json
{
	"id": "uni:backdrop_dusk_sky",
	"order": 20,
	"slot": "background",
	"name": "Dusk Sky",
	"asset": {
		"kind": "still",
		"path": "backdrops/dusk_sky.png",
		"bob": [
			[0, 0],
			[0, 0],
			[0, 0],
			[0, 0],
			[0, 0]
		]
	},
	"regions": 0,
	"tint": "none",
	"rarity": "rare",
	"price": 500
}
```

- The art goes in `frontend/public/assets/backdrops/<name>.png`. The path must
  match `^backdrops/[a-z_]+\.png$`. The shipped art is 480x270 (16:9).
- `TableBackdrop.svelte` draws it behind the 3D table with
  `background-size: cover` and centers it, so keep the important content near
  the middle.
- It **needs** a shop hero image `frontend/public/assets/shop/heroes/<stem>.png`
  (the test checks this; the shipped heroes are 480x270).

### Effects (`fx_draw`, `fx_win`)

These slots are in the catalogue only in v1. Both loaders accept the items, but
the shop never lists them, the server never sells them (`IsFxSlot`), and the
server never lets a player equip them. `frontend/src/lib/cosmetics/fxHooks.ts`
calls a hook on the local draw beat and on a local win
(`registerFxHandler(itemId, kind, handler)`), but no handler ships, so each
call does nothing. No fx item ships yet. `launch counts` in
`catalogueFile.test.ts` fails if you add one without an update to it.

### Rule sets (`rules/`)

`rules/official.json` lists the free mods (`{"mods": [...]}`). The other
top-level `*.json` files in `rules/` are each one sellable rule set. From
`rules/uni_rules_house_pack.json`:

```json
{
  "id": "uni:rules_house_pack",
  "order": 30,
  "name": "House Pack",
  "mods": ["rebound", "wild_skip"],
  "rarity": "epic",
  "price": 500
}
```

Fields: `id` (namespaced, unique), `name`, `mods` (it must not be empty;
these are folder names under `mods/`), `requires_mods`, `rarity`, `price`,
`order` (the client requires it), `starter`, `hidden`, `unlisted`. Note: here
`available_from` and `available_until` are **unix seconds** (integers), not ISO
strings. The avatar merge skips `rules/`. The rule loaders read only the
top-level `*.json` files in it. They sort by `order`, then by `id`.

## 5. Palettes and swatches

From `palettes/uni_neon.json` (shortened):

```json
{
	"id": "uni:neon",
	"order": 30,
	"name": "Neon",
	"price": 250,
	"swatches": [
		{ "id": "uni:neon:hot", "hex": "#ff2d95" },
		{ "id": "uni:neon:volt", "hex": "#00e5ff", "price": 600, "rarity": "epic" }
	]
}
```

- **Palette id:** a separate id (for example `uni:neon`, or `basic` for the
  starter). It must not be the same as an item or swatch id.
- **Swatch ids:** `<palette id>:<name>`. They must be unique over all palettes.
  `hex` must be `#rrggbb`. The name in the UI comes from the last segment of the
  id (`uni:neon:volt` gives "Volt"). It is **not** translated.
- **Price:** the palette `price` buys the full palette. When you buy a palette,
  you unlock **all** its swatches (`OwnsSwatch` accepts the palette id). The
  Shop UI sells whole palettes only. A swatch can also have its own `price`:
  then the server (`POST /shop/buy`) still sells that swatch alone, if it is
  not `hidden` or `unlisted` and its palette is not a starter.
- **Starter palette:** `"starter": true, "price": 0`. Every account owns its
  swatches. All its swatches are `basic`. Swatches in other palettes are never
  `basic`. A swatch with no `rarity` is `common`.
- `basic:none` is the hidden reset swatch (`"pattern": "none"`). Keep it.
- **Pricing pitfall:** the palette price must not be below its dearest swatch,
  or a player can buy the palette and get that swatch for less. The shipped
  `uni:neon` (250, with swatches at 600 and 1200) and `uni:pastel` (200, with
  `sky` at 250) do this now. Fix them before you add more priced swatches.
- `catalogueFile.test.ts` pins the list of paid swatches (`the paid swatches
  use the rarity price table`). Update it when you price a swatch.

## 6. Sockets

Each shape needs one file `sockets/<shape stem>.json` with all four sockets as
`[dx, dy]` pixel offsets. From `sockets/uni_classic.json`:

```json
{
	"shape": "uni:classic",
	"eyes": [0, 0],
	"mouth": [0, 0],
	"head_top": [0, 2],
	"body_center": [0, 0]
}
```

The stem comes from `shape`, not from an `id`. A still part draws at
`socket + bob[frame]`. If the shape has no socket table, the part does not move.

## 7. `featured.json` and NEW

```json
{
	"hero": ["uni:eyes_wide", "uni:hat_crown", "uni:set_astronaut"],
	"rows": [{ "title": "Space Cadets", "itemIds": ["uni:set_astronaut"] }]
}
```

- `hero`: item ids, shown first in the hero row. Each id must be an item (the
  client and the server check this). The hero row skips ids that the shop cannot
  show (hidden, unlisted, secret, starter, fx, out of window), and fills the
  remaining places with sets and non-avatar items. `catalogueFile.test.ts`
  expects exactly 3 hero ids.
- `rows`: themed shelves (client only). `title` is literal text and is not
  translated. `itemIds` must be items. Optional `from`/`until` (ISO) open and
  close the row.
- The server reads only `hero`.
- **NEW:** set `added` on the item. For 30 days the card shows NEW, and the item
  goes in the New row (newest first).

## 8. Localisation

Each item needs `shop_item_<id with : -> _>` and each palette needs
`shop_palette_<id with : -> _>` in **all 10** files in `frontend/messages/`:
`en de es it ja ko ru uk zh pseudo`.

```json
"shop_item_uni_backdrop_dusk_sky": "Dusk Sky",
"shop_palette_uni_neon": "Neon",
```

- `pseudo.json` must be at least `ceil(1.3 x English length)` characters long,
  for example `"[Ðüšk Šký~~~~~~~~]"` (`pseudoLocale.test.ts`). It also needs
  each English key.
- `itemNames.test.ts` requires an English key for each item and each palette.
- **Fallbacks when a key is missing:** shop cards, the hero, the featured
  banner, the item detail and the purchase modal show the **raw id**
  (`uni:hat_crown`). The collection tile, the wardrobe, the item view and the
  palette views show the JSON `name`. Add the keys so that nobody sees an id.
- Swatch names are never translated (section 5). Rule-set names use
  `shop_item_<id>` and fall back to `name`.

## 9. Art specs and tools

| Art | Size | Notes |
| --- | --- | --- |
| Strip | 480x96 | 5 frames of 96x96, 120 ms each. |
| Still part | 96x96 | 1 frame. The bob comes from the JSON. |
| Extra mask | Same size as the art | R/G/B = regions 4/5/6. |
| Card face / back | 43x60 | Face = folder of card PNGs. |
| Playmat | 1920x1080 + `_mobile` 1080x1920 | |
| Backdrop | 480x270 shipped (16:9) | Drawn with `cover`. |
| Shop hero | 1280x720 (sets, cards, playmat), 480x270 (backdrops) | `shop/heroes/<stem>.png`. If the file does not load, the shop shows the avatar preview. |

Avatar art must be 8-bit RGBA with hard alpha. Each pixel is clear or one
non-zero channel (see the tint rules in `avatar/README.md`).

- `node frontend/scripts/avatar-placeholders.mjs` (run from the repo root)
  writes a placeholder for each **avatar** asset that does not exist yet
  (strips and stills under `public/assets/avatar/`). It does not write extra
  masks, cosmetic art or hero art.
- `node frontend/scripts/avatar-export.mjs <src-dir> frontend/public/assets/avatar/<slot>`
  exports the `.aseprite` sources to 480x96 strips. `--check-only <dir>`
  checks the PNGs that exist.

## 10. Checklists

**Add an item**

1. Choose the id (`uni:<name>`). Make sure that no item, palette or swatch has
   it.
2. Create `items/<slot>/<stem>.json`. Copy a file of the same kind, and set
   `order` to the next free multiple of 10 in the slot.
3. Add the art at the asset path (section 1). For avatar parts with no art yet,
   run the placeholder script.
4. Add `shop_item_<stem>` to all 10 locale files (pseudo >= 1.3x).
5. If necessary, add it to `featured.json` and set `added`.
6. Update `LAUNCH_COUNTS` (and the cosmetic id list or background table) in
   `catalogueFile.test.ts`. Also update the item count in `real catalogue
   parses`.
7. Run the tests (section 11). Then restart the server to sell it.

**Add a palette**

1. Create `palettes/<stem>.json` with a unique `order`, `price` and
   `swatches` (ids `<palette id>:<name>`).
2. Make sure that the palette price is not below its dearest swatch.
3. Add `shop_palette_<stem>` to all 10 locale files.
4. If you priced swatches, update the paid-swatch test.

**Add a backdrop**

1. Put the art in `frontend/public/assets/backdrops/<name>.png` (16:9).
2. Put the hero art in `frontend/public/assets/shop/heroes/uni_backdrop_<name>.png`.
3. Create `items/background/uni_backdrop_<name>.json` (copy dusk sky).
4. Add the locale keys. Update the background table and `LAUNCH_COUNTS` in
   `catalogueFile.test.ts`.

## 11. Tests and commands

```sh
cd frontend
npx vitest run src/lib/__tests__/avatar
npx vitest run src/lib/__tests__/shop/itemNames.test.ts src/lib/__tests__/shop/ruleCatalogueFile.test.ts
npx vitest run src/lib/__tests__/i18n
```

Important files: `catalogueFile.test.ts` (merges the real folder, art paths,
PNG sizes, counts, rarities), `catalogueMerge.test.ts`,
`catalogueSchema.test.ts`, `stillPlacement.test.ts`, `itemNames.test.ts`,
`ruleCatalogueFile.test.ts`.

C++: `tests/unit/avatar_catalogue_test.cpp` and `rules_catalogue_test.cpp`
compile into the `uni_tests` target. Run them when you change a loader. A JSON
edit is enough to test through a server restart.

## 12. Gotchas

- **Do not run Prettier on `avatar/` from `frontend/`.** `frontend/.prettierrc`
  does not apply outside `frontend/`, so Prettier changes the tabs to spaces.
  Edit by hand and keep the tabs.
- **A still needs exactly 5 bob pairs**, also for cosmetics that do not move
  (`[0, 0]` x5).
- **Keep the merge rules the same in both loaders:**
  `src/avatar/catalogue.cpp` (`MergeDirectory`) and
  `frontend/scripts/lib/avatarCatalogue.mjs`, and the slot lists in
  `types.ts`, `catalogue.cpp`, `avatarCatalogue.mjs` and
  `economy_service.hpp`.
- **A price change needs a server restart** (the price that the server charges)
  and a client build (the price that the shop shows). If they are different,
  the shop shows one price and the server charges another.
- **Catalogue ids are permanent after a sale.** Ownership rows store the id. If
  you rename or remove an item, the owners lose it (`PriceOf` returns nothing for
  an id that was removed). To retire an item, use `hidden` or
  `unlisted`.
- **`special` and event items:** keep them `hidden` or `unlisted` outside the
  event, because the server sells each listed item that has a price.
- **`secret` is client-only.** The server sells a secret item that is not also
  `hidden` or `unlisted`. Set both.
- **`sale` is display-only** until the server charges the sale price.
- **Typos are silent.** Both loaders ignore unknown keys.
- **Rule-set windows are unix seconds.** Item windows are ISO strings.

## 13. Publishing live content

`npm run content:publish` sends this folder to a running server as one
version, so shop content changes without a release. The server needs
`UNI_PUBLISH_TOKEN` (at least 32 bytes); without it the routes answer 404.

```sh
cd frontend
export UNI_PUBLISH_TOKEN=...            # the same secret the server has
npm run content:publish -- --dry-run    # build and validate, send nothing
npm run content:publish -- --url https://host           # upload and stage
npm run content:publish -- --url https://host --activate  # also activate
npm run content:publish -- --url https://host --rollback  # previous version
```

- The CLI merges the folder (items, palettes, `featured.json` as `curation`,
  `rules/`), hashes each PNG and rewrites `asset.path` and `asset.masks[]` to
  `content:<sha256>`. It validates with the same zod schema the client uses
  before it sends anything. Folder assets (`card_face`) and non-PNG files
  stay built-in paths; the PNGs in a `card_face` `asset.faces` map are hashed.
- It uploads only the PNGs the server lacks (`HEAD /content/a/<sha>.png`,
  then `PUT /content/admin/a/<sha>`), then `POST /content/admin/versions`.
  A `422` prints the server errors and exits 1. The server assigns the
  version number.
- Activation and rollback take effect at the next server restart.
- Rules the server and the schema share: dates are `YYYY-MM-DDTHH:MM:SSZ` and
  must be real calendar times (`sale.from/until`, `available_from/until`);
  `secret` is absent or `{ "hint": "..." }`; `min_client` is `major.minor.patch`;
  `requires` is a list of non-empty feature names; starters cannot set
  `min_client` or `requires`. `tests/fixtures/content/{valid,invalid}` holds
  the shared cases.
