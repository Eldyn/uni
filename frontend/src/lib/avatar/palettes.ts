/**
 * @file palettes.ts
 * @brief Palette lookups shared by the Wardrobe picker and the Shop.
 */
import type { Palette, Swatch } from "./types";

/** The palette that holds the swatch, or undefined. */
export function paletteOfSwatch(
	palettes: readonly Palette[],
	swatchId: string | undefined
): Palette | undefined {
	if (!swatchId) return undefined;
	return palettes.find((palette) => palette.swatches.some((swatch) => swatch.id === swatchId));
}

/** True when the account can use none of the palette's swatches. */
export function isPaletteLocked(palette: Palette, locked: ReadonlySet<string>): boolean {
	return palette.swatches.length > 0 && palette.swatches.every((swatch) => locked.has(swatch.id));
}

/** The palette to open: the chosen swatch's, else the first one not locked. */
export function defaultPaletteId(
	palettes: readonly Palette[],
	swatchId: string | undefined,
	locked: ReadonlySet<string>
): string | undefined {
	const palette =
		paletteOfSwatch(palettes, swatchId) ??
		palettes.find((entry) => !isPaletteLocked(entry, locked)) ??
		palettes[0];
	return palette?.id;
}

/** True for a starter palette, or one the account bought. */
export function isPaletteOwned(palette: Palette, owned: ReadonlySet<string>): boolean {
	return palette.starter === true || owned.has(palette.id);
}

/** True when the palette is owned, or the swatch is a starter or owned alone. */
export function isSwatchOwned(
	palette: Palette,
	swatch: Swatch,
	owned: ReadonlySet<string>
): boolean {
	return isPaletteOwned(palette, owned) || owned.has(swatch.id);
}

/** The swatch ids the account cannot use; the "none" reset is never locked. */
export function lockedSwatchIds(
	palettes: readonly Palette[],
	owned: ReadonlySet<string>
): Set<string> {
	const locked = new Set<string>();
	for (const palette of palettes) {
		for (const swatch of palette.swatches) {
			if (swatch.pattern === "none" || isSwatchOwned(palette, swatch, owned)) continue;
			locked.add(swatch.id);
		}
	}
	return locked;
}

/** What the palette costs, or null when it is not sold. */
export function palettePrice(palette: Palette): number | null {
	if (palette.starter === true || palette.price <= 0) return null;
	return palette.price;
}

/** True when the shop sells the palette and the account does not own it. */
export function isPaletteBuyable(palette: Palette, owned: ReadonlySet<string>): boolean {
	return palettePrice(palette) !== null && !isPaletteOwned(palette, owned);
}
