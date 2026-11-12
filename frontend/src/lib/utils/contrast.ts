/**
 * @file contrast.ts
 * @brief WCAG 2 relative luminance and contrast ratio of sRGB hex colours.
 */

/** One sRGB channel (0..255) converted to linear light. */
function channelToLinear(value: number): number {
	const channel = value / 255;
	return channel <= 0.04045 ? channel / 12.92 : ((channel + 0.055) / 1.055) ** 2.4;
}

/** The WCAG relative luminance of a `#rrggbb` colour, from 0 to 1. */
export function relativeLuminance(hex: string): number {
	const match = /^#([0-9a-f]{6})$/i.exec(hex);
	if (!match) throw new Error(`relativeLuminance: not a #rrggbb colour: ${hex}`);
	const packed = Number.parseInt(match[1], 16);
	const red = channelToLinear((packed >> 16) & 255);
	const green = channelToLinear((packed >> 8) & 255);
	const blue = channelToLinear(packed & 255);
	return 0.2126 * red + 0.7152 * green + 0.0722 * blue;
}

/** The WCAG contrast ratio of two `#rrggbb` colours, from 1 to 21. */
export function contrastRatio(first: string, second: string): number {
	const firstLuminance = relativeLuminance(first);
	const secondLuminance = relativeLuminance(second);
	const lighter = Math.max(firstLuminance, secondLuminance);
	const darker = Math.min(firstLuminance, secondLuminance);
	return (lighter + 0.05) / (darker + 0.05);
}
