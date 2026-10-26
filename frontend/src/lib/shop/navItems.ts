/**
 * @file navItems.ts
 * @brief The contextual nav entries the Shop and My Collection screens hand to
 * the shell: the shop feeds and the collection sections, in display order.
 */

import { locales } from "$lib/paraglide/runtime.js";
import * as m from "$lib/paraglide/messages.js";
import type { NavContextItem } from "$stores/navContext.svelte";
import type { CollectionSection, ShopFeed } from "$stores/shopSpace.svelte";

type Locale = (typeof locales)[number];

const SHOP_ITEM_COLOR = "var(--yellowCard)";
const COLLECTION_ITEM_COLOR = "var(--accent)";

interface ShopFeedItem extends NavContextItem {
	id: ShopFeed;
}

interface CollectionSectionItem extends NavContextItem {
	id: CollectionSection;
}

export function shopNavItems(locale: Locale): ShopFeedItem[] {
	const color = SHOP_ITEM_COLOR;
	return [
		{
			id: "home",
			label: m.shop_feed_home({}, { locale }),
			icon: "pixelart-icons-font-home",
			color
		},
		{
			id: "new",
			label: m.shop_feed_new({}, { locale }),
			icon: "pixelart-icons-font-zap",
			color
		},
		{
			id: "popular",
			label: m.shop_feed_popular({}, { locale }),
			icon: "pixelart-icons-font-heart",
			color
		},
		{
			id: "sale",
			label: m.shop_feed_sale({}, { locale }),
			icon: "pixelart-icons-font-label",
			color
		},
		{
			id: "cheapest",
			label: m.shop_feed_cheapest({}, { locale }),
			icon: "pixelart-icons-font-coins",
			color
		},
		{
			id: "wishlist",
			label: m.shop_feed_wishlist({}, { locale }),
			icon: "pixelart-icons-font-bookmark",
			color
		}
	];
}

export function collectionNavItems(locale: Locale): CollectionSectionItem[] {
	const color = COLLECTION_ITEM_COLOR;
	return [
		{
			id: "avatar",
			label: m.collection_section_avatar({}, { locale }),
			icon: "pixelart-icons-font-human",
			color
		},
		{
			id: "cards",
			label: m.collection_section_cards({}, { locale }),
			icon: "pixelart-icons-font-card",
			color
		},
		{
			id: "board",
			label: m.collection_section_board({}, { locale }),
			icon: "pixelart-icons-font-grid-2x2-2",
			color
		},
		{
			id: "rules",
			label: m.collection_section_rules({}, { locale }),
			icon: "pixelart-icons-font-book-open",
			color
		},
		{
			id: "background",
			label: m.collection_section_background({}, { locale }),
			icon: "pixelart-icons-font-image",
			color
		},
		{
			id: "palettes",
			label: m.collection_section_palettes({}, { locale }),
			icon: "pixelart-icons-font-colors-swatch",
			color
		},
		{
			id: "fx",
			label: m.collection_section_fx({}, { locale }),
			icon: "pixelart-icons-font-sparkles",
			color
		}
	];
}
