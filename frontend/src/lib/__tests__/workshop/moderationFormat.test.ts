// The moderation helpers: the byte cap on the reason, the status labels, the
// two status questions the actions ask and the failure-to-sentence map.

import { describe, expect, it } from "vitest";
import {
	MODERATION_REASON_MAX_BYTES,
	isAwaitingReview,
	isPublished,
	isReasonValid,
	moderationFailureMessage,
	moderationStatusLabel,
	normaliseReason,
	reasonBytes
} from "$lib/workshop/moderationFormat";
import type { ModerationPreview } from "$stores/workshopModerationStore.svelte";

function preview(overrides: Partial<ModerationPreview> = {}): ModerationPreview {
	return {
		mod_id: "eldyn:cards",
		name: "Cards Deluxe",
		author: "eldyn",
		version: "1.0.0",
		visibility: "public",
		status: "draft",
		bundle_bytes: 0,
		created_s: 0,
		updated_s: 0,
		update: false,
		summary: "",
		description_md: "",
		credits: null,
		tags: [],
		published_s: 0,
		needs_identity: false,
		art: { available: false, capsule_url: null, gallery_urls: [] },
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

	it("caps the trimmed reason at 500 bytes, the server's limit", () => {
		expect(MODERATION_REASON_MAX_BYTES).toBe(500);
		expect(isReasonValid("a".repeat(500))).toBe(true);
		expect(isReasonValid("a".repeat(501))).toBe(false);
		expect(isReasonValid(" ".repeat(600) + "fine")).toBe(true);
	});

	it("counts multi-byte text by bytes, not characters", () => {
		// INFO: "é" is two UTF-8 bytes, so 300 of them pass a 500-character
		//       check and fail the server's byte check.
		expect(reasonBytes("é".repeat(300))).toBe(600);
		expect(isReasonValid("é".repeat(300))).toBe(false);
		expect(isReasonValid("é".repeat(250))).toBe(true);
	});
});

describe("moderation status", () => {
	it("labels every status the server sends", () => {
		expect(moderationStatusLabel("draft", "en")).toBe("Pending");
		expect(moderationStatusLabel("published", "en")).toBe("Published");
		expect(moderationStatusLabel("rejected", "en")).toBe("Rejected");
		expect(moderationStatusLabel("taken_down", "en")).toBe("Taken down");
		expect(moderationStatusLabel("blocked", "en")).toBe("Blocked");
	});

	it("asks for a decision only on a draft and a takedown only on a live item", () => {
		expect(isAwaitingReview(preview())).toBe(true);
		expect(isPublished(preview())).toBe(false);
		expect(isAwaitingReview(preview({ status: "published" }))).toBe(false);
		expect(isPublished(preview({ status: "published" }))).toBe(true);
		expect(isPublished(preview({ status: "taken_down" }))).toBe(false);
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
