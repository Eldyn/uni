/**
 * @file itemTypes.ts
 * @brief The shop item types: how catalogue slots group into Avatar, Cards,
 * Board, Background, Rules and Effects, and how each type looks in the shop.
 */

import { isAvatarLookSlot, isFxSlot, type CatalogueItem } from "$lib/avatar/types";

export type ShopType = "avatar" | "cards" | "board" | "background" | "rules" | "fx";

/** The types the shop lists as tiles and rows. Effects are not sold in v1. */
export const SHOP_TYPES: readonly ShopType[] = ["avatar", "cards", "board", "background", "rules"];

/** The type of a catalogue item. Rule sets are not catalogue items. */
export function shopTypeOf(item: CatalogueItem): ShopType {
	if (isAvatarLookSlot(item.slot)) return "avatar";
	if (isFxSlot(item.slot)) return "fx";
	switch (item.slot) {
		case "card_face":
		case "card_back":
			return "cards";
		case "playmat":
			return "board";
		case "background":
			return "background";
	}
}

export const SHOP_TYPE_META: Record<
	ShopType,
	{ color: string; glyph: string; labelKey: string; fallback: string }
> = {
	avatar: {
		color: "var(--yellowCard)",
		glyph: "human",
		labelKey: "shop_type_avatar",
		fallback: "Avatar"
	},
	cards: {
		color: "var(--redCard)",
		glyph: "card",
		labelKey: "shop_type_cards",
		fallback: "Cards"
	},
	board: {
		color: "var(--greenCard)",
		glyph: "grid-2x2-2",
		labelKey: "shop_type_board",
		fallback: "Board"
	},
	background: {
		color: "var(--accent-violet)",
		glyph: "image",
		labelKey: "shop_type_background",
		fallback: "Background"
	},
	rules: {
		color: "var(--blueCard)",
		glyph: "book-open",
		labelKey: "shop_type_rules",
		fallback: "Rules"
	},
	fx: {
		color: "var(--gold)",
		glyph: "sparkles",
		labelKey: "shop_type_fx",
		fallback: "Effects"
	}
};
