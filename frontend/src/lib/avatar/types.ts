import type { SkinFaceArt } from "$lib/cards/skinFaces";

export const FRAME_SIZE = 96;
export const FRAME_COUNT = 5;
export const FRAME_MS = 120;
export const STRIP_WIDTH = FRAME_SIZE * FRAME_COUNT; // 480
export const MAX_REGIONS = 6;
export const REGIONS_PER_FILE = 3; // R, G, B of one mask file
export const MAX_EXTRA_MASKS = 1; // regions 4-6 are the R, G, B of file two

/** Avatar look slots, in wardrobe order: the parts of the avatar itself. */
export const AVATAR_LOOK_SLOTS = [
	"shape",
	"eyes",
	"mouth",
	"head_top",
	"mask",
	"bodywear",
	"set",
	"motif"
] as const;
/** Cosmetic slots: one equipped item per slot, independent of the avatar look. */
export const COSMETIC_SLOTS = ["card_face", "card_back", "playmat", "background"] as const;
/** Effect slots: catalogue-only in v1, never equippable and never listed in the shop. */
export const FX_SLOTS = ["fx_draw", "fx_win"] as const;

export type AvatarLookSlot = (typeof AVATAR_LOOK_SLOTS)[number];
export type CosmeticSlot = (typeof COSMETIC_SLOTS)[number];
export type FxSlot = (typeof FX_SLOTS)[number];
/**
 * Catalogue slots. The cosmetic and fx slots never enter an avatar loadout;
 * the server rejects them in `src/avatar/loadout.cpp`.
 */
export type AvatarSlot = AvatarLookSlot | CosmeticSlot | FxSlot;

export function isAvatarLookSlot(slot: string): slot is AvatarLookSlot {
	return (AVATAR_LOOK_SLOTS as readonly string[]).includes(slot);
}

export function isCosmeticSlot(slot: string): slot is CosmeticSlot {
	return (COSMETIC_SLOTS as readonly string[]).includes(slot);
}

export function isFxSlot(slot: string): slot is FxSlot {
	return (FX_SLOTS as readonly string[]).includes(slot);
}
export type PartSlot = "eyes" | "mouth" | "head_top" | "mask" | "bodywear";
export type Socket = "eyes" | "mouth" | "head_top" | "body_center";
/** Every rarity, lowest first. The Shop sorts by this order. */
export const RARITIES = ["basic", "common", "rare", "epic", "special"] as const;
export type Rarity = (typeof RARITIES)[number];
export type RegionCount = 0 | 1 | 2 | 3 | 4 | 5 | 6;
export type TintMode = "mask" | "multiply" | "none";
/** Zero-based tint region: 3 * fileIndex + channelIndex. The UI shows 1..6. */
export type RegionIndex = 0 | 1 | 2 | 3 | 4 | 5;

export type ItemAsset =
	| { kind: "strip"; path: string; masks?: string[] }
	| {
			kind: "still";
			path: string;
			bob: [number, number][]; // 5 entries
			masks?: string[];
			faces?: SkinFaceArt; // card_face only: per-face art over the `path` folder
	  };

export interface CatalogueItem {
	id: string; // "uni:eyes_dot"
	slot: AvatarSlot;
	name: string; // English fallback; i18n key is `avatar_item_<id with : -> _>`
	asset: ItemAsset;
	regions: RegionCount;
	tint?: TintMode; // absent = "mask"; "multiply" needs regions 1 and no masks; "none" needs regions 0, no masks, no default_colors
	default_colors?: string[]; // "#rrggbb" or swatch id per stored color; not on a shape
	rarity: Rarity;
	price: number; // integer >= 0
	socket?: Socket; // parts in "still" format need it
	shapes?: string[]; // supported shape ids; undefined = all
	starter?: boolean;
	hidden?: boolean; // not shown in the shop, still equippable if owned
	unlisted?: boolean; // not shown until granted
	available_from?: string; // ISO UTC
	available_until?: string; // ISO UTC, exclusive
	added?: string; // ISO UTC; "new" for 30 days after
	sale?: ItemSale;
	secret?: { hint: string }; // never listed in the shop
	min_client?: string; // "major.minor.patch"; older clients hide the item
	requires?: string[]; // feature names the client must know
}

export interface ItemSale {
	price: number; // below the item price
	from: string; // ISO UTC
	until: string; // ISO UTC, exclusive
}

export interface CurationRow {
	title: string;
	itemIds: string[];
	from?: string; // ISO UTC
	until?: string; // ISO UTC, exclusive
}

export interface Curation {
	hero: string[];
	rows: CurationRow[];
}

export interface Swatch {
	id: string;
	hex: string; // "#rrggbb"
	price?: number; // absent = not sold alone
	rarity?: Rarity;
	hidden?: boolean;
	unlisted?: boolean;
	pattern?: "none"; // the reset sentinel stores "no colour", so defaults apply
}
export interface Palette {
	id: string;
	name: string;
	swatches: Swatch[];
	price: number;
	starter?: boolean;
	min_client?: string;
	requires?: string[];
}

export interface Catalogue {
	version: 1;
	shape_sockets: Record<string, Record<Socket, [number, number]>>;
	palettes: Palette[];
	items: CatalogueItem[];
	curation: Curation;
}

export interface SlotChoice {
	item: string;
	colours: string[]; // swatch ids
}
export interface Loadout {
	shape: string; // shape item id
	skin: string; // swatch id
	slots: Partial<Record<Exclude<AvatarSlot, "shape">, SlotChoice>>;
}
