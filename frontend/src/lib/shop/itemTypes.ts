/**
 * @file itemTypes.ts
 * @brief The shop item types: how catalogue slots group into Avatar, Cards,
 * Board and Rules, and how each type looks in the shop.
 */

import type { AvatarSlot, CatalogueItem } from "$lib/avatar/types";

export type ShopType = "avatar" | "cards" | "board" | "rules";

export const SHOP_TYPES: readonly ShopType[] = ["avatar", "cards", "board", "rules"];

const CARD_SLOTS: ReadonlySet<AvatarSlot> = new Set(["card_face", "card_back"]);
const BOARD_SLOTS: ReadonlySet<AvatarSlot> = new Set(["playmat"]);

/** The type of a catalogue item. Rule sets are not catalogue items. */
export function shopTypeOf(item: CatalogueItem): ShopType {
	if (CARD_SLOTS.has(item.slot)) return "cards";
	if (BOARD_SLOTS.has(item.slot)) return "board";
	return "avatar";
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
		color: "var(--yellowCard)",
		glyph: "card",
		labelKey: "shop_type_cards",
		fallback: "Cards"
	},
	board: {
		color: "var(--yellowCard)",
		glyph: "grid-2x2-2",
		labelKey: "shop_type_board",
		fallback: "Board"
	},
	rules: {
		color: "var(--yellowCard)",
		glyph: "book-open",
		labelKey: "shop_type_rules",
		fallback: "Rules"
	}
};
