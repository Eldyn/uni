// The moderation helpers: the reason rule, the status labels, the two version
// questions the actions ask and the failure-to-sentence map.

import { describe, expect, it } from "vitest";
import {
	MODERATION_REASON_MAX_CHARS,
	hasPendingVersion,
	hasPublishedVersion,
	isReasonValid,
	moderationFailureMessage,
	moderationStatusLabel,
	normaliseReason
} from "$lib/workshop/moderationFormat";
import type { ModerationPreview } from "$stores/workshopModerationStore.svelte";

function preview(overrides: Partial<ModerationPreview> = {}): ModerationPreview {
	return {
		mod_id: "eldyn:cards",
		name: "Cards Deluxe",
		author: "eldyn",
		version: "1.0.0",
		status: "pending",
		updated_s: 0,
		description: "",
		art_url: null,
		art_available: false,
		bundle_bytes: 0,
		versions: [],
		...overrides
	};
}

describe("moderation reason", () => {
	it("rejects whitespace and accepts trimmed text", () => {
		expect(isReasonValid("   ")).toBe(false);
		expect(isReasonValid("stolen art")).toBe(true);
		expect(normaliseReason("  stolen art  ")).toBe("stolen art");
	});

	it("rejects a reason longer than the cap", () => {
		expect(isReasonValid("a".repeat(MODERATION_REASON_MAX_CHARS))).toBe(true);
		expect(isReasonValid("a".repeat(MODERATION_REASON_MAX_CHARS + 1))).toBe(false);
	});
});

describe("moderation status", () => {
	it("labels every status in English", () => {
		expect(moderationStatusLabel("pending", "en")).toBe("Pending");
		expect(moderationStatusLabel("published", "en")).toBe("Published");
		expect(moderationStatusLabel("rejected", "en")).toBe("Rejected");
		expect(moderationStatusLabel("taken_down", "en")).toBe("Taken down");
	});

	it("finds a pending version and a live version", () => {
		expect(hasPendingVersion(preview())).toBe(true);
		expect(hasPublishedVersion(preview())).toBe(false);
		expect(
			hasPendingVersion(
				preview({
					status: "published",
					versions: [{ version: "2.0.0", status: "pending", bundle_bytes: 1, created_s: 1 }]
				})
			)
		).toBe(true);
		expect(
			hasPublishedVersion(
				preview({
					status: "pending",
					versions: [{ version: "1.0.0", status: "published", bundle_bytes: 1, created_s: 1 }]
				})
			)
		).toBe(true);
	});
});

describe("moderation failures", () => {
	it("maps every code to a localised sentence", () => {
		expect(moderationFailureMessage("reason_required", "en")).toBe("A reason is required.");
		expect(moderationFailureMessage("reason_invalid", "en")).toBe(
			"The server did not accept that reason."
		);
		expect(moderationFailureMessage("not_found", "en")).toBe(
			"This item is gone. Reload the queue."
		);
		expect(moderationFailureMessage("conflict", "en")).toBe(
			"This item changed meanwhile. Reload the queue."
		);
		expect(moderationFailureMessage("not_available", "en")).toBe("You cannot do that here.");
		expect(moderationFailureMessage("server", "en")).toBe("The action failed. Try again.");
		expect(moderationFailureMessage("network", "en")).toBe("The action failed. Try again.");
	});
});
