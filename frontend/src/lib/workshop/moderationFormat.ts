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
 * Longest reject or takedown reason the screen sends. The server is the
 * authority; a longer answer comes back as `reason_invalid`.
 */
export const MODERATION_REASON_MAX_CHARS = 500;

/** True when `raw` holds a reason that is worth sending. */
export function isReasonValid(raw: string): boolean {
	const trimmed = raw.trim();
	return trimmed.length > 0 && trimmed.length <= MODERATION_REASON_MAX_CHARS;
}

/** The reason as it is sent: without the surrounding whitespace. */
export function normaliseReason(raw: string): string {
	return raw.trim();
}

/** The localised name of one review status. */
export function moderationStatusLabel(status: ModerationItemStatus, locale: string): string {
	if (status === "published") return m.workshop_mod_status_published({}, { locale });
	if (status === "rejected") return m.workshop_mod_status_rejected({}, { locale });
	if (status === "taken_down") return m.workshop_mod_status_taken_down({}, { locale });
	return m.workshop_mod_status_pending({}, { locale });
}

/** True when the item has a version waiting for a decision. */
export function hasPendingVersion(preview: ModerationPreview): boolean {
	return preview.status === "pending" || preview.versions.some((v) => v.status === "pending");
}

/** True when a version is live and can be taken down. */
export function hasPublishedVersion(preview: ModerationPreview): boolean {
	return preview.status === "published" || preview.versions.some((v) => v.status === "published");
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
		case "unauthorized":
		case "forbidden":
			return m.workshop_mod_error_unauthorized({}, { locale });
		default:
			return m.workshop_mod_action_failed({}, { locale });
	}
}
