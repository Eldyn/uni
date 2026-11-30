/**
 * @file wizardModel.ts
 * @brief The upload wizard's steps, its gating and the step a refusal belongs
 * to. Pure, so the rules are testable without a browser.
 */

import type { WorkshopFailureCode, WorkshopVisibility } from "$stores/workshopStore.svelte";

/** One step of the upload wizard, in the order the stepper shows them. */
export type WizardStepId = "bundle" | "identity" | "art" | "access" | "review";

/** The five steps, in order. */
export const WIZARD_STEPS: readonly WizardStepId[] = [
	"bundle",
	"identity",
	"art",
	"access",
	"review"
];

/** A fresh wizard starts private, so a mistake publishes nothing. */
export const DEFAULT_WIZARD_VISIBILITY: WorkshopVisibility = "private";

/** At most this many gallery pictures reach a preview. */
export const MAX_GALLERY_PICTURES = 6;

/** The step's position in the order, zero-based. */
function stepIndex(step: WizardStepId): number {
	return WIZARD_STEPS.indexOf(step);
}

/** The step after `step`, or `step` itself at the end. */
export function nextStep(step: WizardStepId): WizardStepId {
	return WIZARD_STEPS[Math.min(WIZARD_STEPS.length - 1, stepIndex(step) + 1)];
}

/** The step before `step`, or `step` itself at the start. */
export function previousStep(step: WizardStepId): WizardStepId {
	return WIZARD_STEPS[Math.max(0, stepIndex(step) - 1)];
}

/**
 * Every step is reachable once the bundle preview succeeded; before that only
 * the bundle step is. The review step still refuses to submit a bad choice.
 */
export function canEnterStep(step: WizardStepId, hasBundle: boolean): boolean {
	return step === "bundle" || hasBundle;
}

/** The step a server refusal sends the author back to. */
export function stepForFailure(code: WorkshopFailureCode | string): WizardStepId {
	switch (code) {
		case "invalid_art":
			return "art";
		case "too_many":
			return "access";
		case "invalid_bundle":
		case "bad_json":
		case "request_id":
		case "request_id_reused":
		case "exists":
		case "official_id":
		case "mod_id_mismatch":
			return "bundle";
		default:
			return "review";
	}
}

/** True when a whitelist choice needs at least one player to mean anything. */
export function needsWhitelist(visibility: WorkshopVisibility): boolean {
	return visibility === "whitelist";
}

/** True when others wait for review before they can see the mod. */
export function waitsForReview(visibility: WorkshopVisibility): boolean {
	return visibility === "public" || visibility === "friends";
}

/** Adds a username once, keeping the author's order. */
export function addUsername(names: readonly string[], username: string): string[] {
	const trimmed = username.trim();
	if (trimmed === "" || names.includes(trimmed)) return [...names];
	return [...names, trimmed];
}

/** Removes a username, if it is on the list. */
export function removeUsername(names: readonly string[], username: string): string[] {
	return names.filter((value) => value !== username);
}
