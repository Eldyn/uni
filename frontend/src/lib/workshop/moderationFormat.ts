/**
 * @file moderationFormat.ts
 * @brief Presentation helpers for the moderation screen: status labels, the
 * reason rules and the one place a failure code becomes a localised sentence.
 */

import * as m from "$lib/paraglide/messages.js";
import type {
	ModerationFailureCode,
	ModerationItemStatus,
	ModerationPreview
} from "$stores/workshopModerationStore.svelte";

/**
 * Longest reject or takedown reason the server takes. `Moderate` compares
 * `reason.size()` against `kMaxModerationReasonBytes`, so the cap counts UTF-8
 * bytes of the trimmed text, not characters.
 */
export const MODERATION_REASON_MAX_BYTES = 500;

/** The bytes of the reason as it is sent, which is what the server counts. */
export function reasonBytes(raw: string): number {
	return new TextEncoder().encode(raw.trim()).length;
}

/** True when `raw` holds a reason the server would accept. */
export function isReasonValid(raw: string): boolean {
	const size = reasonBytes(raw);
	return size > 0 && size <= MODERATION_REASON_MAX_BYTES;
}

/** The reason as it is sent: without the surrounding whitespace. */
export function normaliseReason(raw: string): string {
	return raw.trim();
}

/** The localised name of one review status. */
export function moderationStatusLabel(status: ModerationItemStatus, locale: string): string {
	switch (status) {
		case "draft":
			return m.workshop_mod_status_draft({}, { locale });
		case "published":
			return m.workshop_mod_status_published({}, { locale });
		case "rejected":
			return m.workshop_mod_status_rejected({}, { locale });
		case "taken_down":
			return m.workshop_mod_status_taken_down({}, { locale });
		case "blocked":
			return m.workshop_mod_status_blocked({}, { locale });
	}
}

/** True when the item waits for a decision, so approve and reject apply. */
export function isAwaitingReview(preview: ModerationPreview): boolean {
	return preview.status === "draft";
}

/** True when the item is live, so a takedown applies. */
export function isPublished(preview: ModerationPreview): boolean {
	return preview.status === "published";
}

/**
 * One localised sentence for a failure. The server's own English detail is
 * never returned, so a refused route stays unnamed on screen.
 */
export function moderationFailureMessage(code: ModerationFailureCode, locale: string): string {
	switch (code) {
		case "reason_required":
			return m.workshop_mod_error_reason_required({}, { locale });
		case "reason_invalid":
			return m.workshop_mod_error_reason_invalid({}, { locale });
		case "not_found":
			return m.workshop_mod_error_not_found({}, { locale });
		case "conflict":
			return m.workshop_mod_error_conflict({}, { locale });
		case "not_available":
			return m.workshop_mod_error_not_available({}, { locale });
		default:
			return m.workshop_mod_action_failed({}, { locale });
	}
}
