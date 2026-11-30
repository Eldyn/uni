/**
 * The calm mode of the Workshop browse screen, as plain data.
 *
 * Calm mode drops every animation and hover lift of the screen, so a page of
 * cards costs no frames on a weak device. The quality tier, the OS
 * reduced-motion setting and the in-game animation switch each ask for it; any
 * one of them is enough. Kept apart from the component so the rule is testable
 * without a browser.
 */

import type { QualityTier } from "$stores/presentation.svelte";

/** @brief Whether the browse screen runs without animation or hover lift. */
export function isCalm(
	tier: QualityTier,
	reducedMotion: boolean,
	animationsEnabled: boolean
): boolean {
	return tier === "low" || reducedMotion || !animationsEnabled;
}
