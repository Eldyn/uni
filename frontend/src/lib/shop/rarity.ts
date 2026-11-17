/**
 * @file rarity.ts
 * @brief Rarity colours and paraglide label keys for the shop and wardrobe.
 */

import { RARITIES } from "$lib/avatar/types";
import type { Palette, Rarity } from "$lib/avatar/types";
import { HOME_BACKGROUND_HINT_HEX, hexToCss } from "$lib/shaders/homePalette";

/** The border and badge colour for each rarity. */
export const RARITY_COLOURS: Record<Rarity, string> = {
	basic: hexToCss(HOME_BACKGROUND_HINT_HEX),
	common: "#9ca3af",
	rare: "#4ade80",
	epic: "#60a5fa",
	special: "#c084fc"
};

/**
 * The rarity label color. Basic is too dark to read as text, so it takes
 * `basicColour`: the scheme text on a panel, `var(--backdrop-text)` on the
 * Shop backdrop.
 */
export function rarityLabelColour(rarity: Rarity, basicColour = "var(--text)"): string {
	return rarity === "basic" ? basicColour : RARITY_COLOURS[rarity];
}

/**
 * The relative luminance every tile background is darkened to. White text and
 * the item art keep their contrast against it, whichever rarity supplies the
 * hue.
 */
const TILE_LUMINANCE = 0.12;

/** One sRGB channel (0..255) converted to linear light. */
function channelToLinear(value: number): number {
	const channel = value / 255;
	return channel <= 0.04045 ? channel / 12.92 : ((channel + 0.055) / 1.055) ** 2.4;
}

/** One linear-light channel converted back to an sRGB byte. */
function channelToSrgb(value: number): number {
	const channel = value <= 0.0031308 ? value * 12.92 : 1.055 * value ** (1 / 2.4) - 0.055;
	return Math.round(Math.min(1, Math.max(0, channel)) * 255);
}

/** The CSS hex of `hex`, scaled in linear light to the tile luminance. */
function darkenToTileLuminance(hex: string): string {
	const channels = [1, 3, 5].map((offset) => Number.parseInt(hex.slice(offset, offset + 2), 16));
	const linear = channels.map(channelToLinear);
	const luminance = 0.2126 * linear[0] + 0.7152 * linear[1] + 0.0722 * linear[2];
	if (luminance <= TILE_LUMINANCE) return hex;

	const scale = TILE_LUMINANCE / luminance;
	const darkened = linear.map((channel) => channelToSrgb(channel * scale));
	return `#${darkened.map((channel) => channel.toString(16).padStart(2, "0")).join("")}`;
}

/**
 * The background of an item tile: the rarity colour darkened to a fixed
 * luminance, so art and text stay readable on every rarity.
 */
export function rarityTileBackground(rarity: Rarity): string {
	return darkenToTileLuminance(RARITY_COLOURS[rarity]);
}

/** Sort order: basic, common, rare, epic, special. */
export function compareRarity(a: Rarity, b: Rarity): number {
	return RARITIES.indexOf(a) - RARITIES.indexOf(b);
}

/** A starter palette is basic; any other takes its highest swatch rarity. */
export function paletteRarity(palette: Palette): Rarity {
	if (palette.starter === true) return "basic";
	return palette.swatches.reduce<Rarity>((top, swatch) => {
		const rarity = swatch.rarity ?? "common";
		return compareRarity(rarity, top) > 0 ? rarity : top;
	}, "common");
}

/** The paraglide message key that names a rarity. */
export type RarityLabelKey = `shop_rarity_${Rarity}`;

/** The paraglide message key for a rarity label. */
export function rarityLabelKey(rarity: Rarity): RarityLabelKey {
	return `shop_rarity_${rarity}` as RarityLabelKey;
}
