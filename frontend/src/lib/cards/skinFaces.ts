/**
 * @file skinFaces.ts
 * @brief The card faces a `card_face` skin can draw, and which of them a skin
 * defines.
 *
 * A face is one art layer of a 43x60 card: the shared `background` and
 * `border` layers, or the value layer of one card type. The names match the
 * PNG names of the base art in `public/assets/cards/`.
 *
 * INFO: the C++ catalogue parser (src/avatar/catalogue.cpp) accepts the same
 *       names in `asset.faces`. Change both together.
 */

/** The value layers, in the order the skin preview shows them. */
export const CARD_VALUE_FACES = [
	"0",
	"1",
	"2",
	"3",
	"4",
	"5",
	"6",
	"7",
	"8",
	"9",
	"skip",
	"reverse",
	"+2",
	"jolly",
	"jolly_draw4",
	"bomb"
] as const;

/** The layers every face of a card shares. */
export const CARD_LAYER_FACES = ["background", "border"] as const;

export const SKIN_FACE_NAMES = [...CARD_LAYER_FACES, ...CARD_VALUE_FACES] as const;

export type CardValueFace = (typeof CARD_VALUE_FACES)[number];
export type SkinFaceName = (typeof SKIN_FACE_NAMES)[number];

/** Per-face art of a skin: a PNG path under `/assets/` or `content:<sha256>`. */
export type SkinFaceArt = Partial<Record<SkinFaceName, string>>;

/**
 * The `asset.path` of a skin that has no art folder of its own: the base art.
 * Such a skin draws only the faces it lists in `asset.faces`.
 */
export const BASE_CARD_FOLDER = "cards";

/** True when `name` is a face a skin can define. */
export function isSkinFaceName(name: string): name is SkinFaceName {
	return (SKIN_FACE_NAMES as readonly string[]).includes(name);
}

/**
 * The value faces a skin defines, in preview order. A skin with its own
 * folder is a full skin, so it defines every value. A skin on the base folder
 * defines only the values it lists in `faces`; with no `faces` it is the
 * standard deck (the Default card face), which has every value.
 */
export function definedValueFaces(asset: { path: string; faces?: SkinFaceArt }): CardValueFace[] {
	if (asset.path !== BASE_CARD_FOLDER || !asset.faces) return [...CARD_VALUE_FACES];
	return CARD_VALUE_FACES.filter((name) => asset.faces?.[name] !== undefined);
}
