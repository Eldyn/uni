import { describe, expect, it } from "vitest";
import {
	emptyWorkshopFilter,
	filterWorkshopMods,
	formatBundleBytes,
	formatWorkshopTime,
	shortBundleHash,
	statusBadgeKey,
	statusExplanationKey
} from "$lib/workshop/workshopFormat";
import type { WorkshopMod } from "$stores/workshopStore.svelte";

const BASE: WorkshopMod = {
	mod_id: "eldyn:cards",
	version: "1.0.0",
	visibility: "private",
	status: "draft",
	bundle_bytes: 1024,
	updated_s: 1_760_000_000,
	published_s: 0,
	entitlement_required: false,
	owned: true,
	name: "Cards Deluxe",
	summary: "",
	author: { id: 1, username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: []
};

describe("formatBundleBytes", () => {
	it.each([
		[0, "0 B"],
		[512, "512 B"],
		[1024, "1.0 KiB"],
		[1536, "1.5 KiB"],
		[1024 * 1024, "1.0 MiB"]
	])("formats %i as %s", (bytes, label) => {
		expect(formatBundleBytes(bytes)).toBe(label);
	});
});

describe("formatWorkshopTime", () => {
	it("shows a dash for a never-published mod", () => {
		expect(formatWorkshopTime(0, "en")).toBe("—");
	});

	it("formats a real timestamp in the viewer's locale", () => {
		const text = formatWorkshopTime(1_760_000_000, "en");
		expect(text).not.toBe("—");
		expect(text.length).toBeGreaterThan(4);
	});
});

describe("shortBundleHash", () => {
	it("keeps short hashes whole and cuts long ones", () => {
		expect(shortBundleHash("abc")).toBe("abc");
		expect(shortBundleHash("0123456789abcdefFEDCBA")).toBe("0123456789abcdef…");
	});
});

describe("status badges and explanations", () => {
	it("calls a public draft pending review", () => {
		expect(statusBadgeKey({ status: "draft", visibility: "public" })).toBe(
			"workshop_status_review"
		);
		expect(statusExplanationKey({ status: "draft", visibility: "public" })).toBe(
			"workshop_why_review"
		);
	});

	it("explains a private draft and a blocked mod", () => {
		expect(statusExplanationKey({ status: "draft", visibility: "private" })).toBe(
			"workshop_why_draft"
		);
		expect(statusExplanationKey({ status: "blocked", visibility: "public" })).toBe(
			"workshop_why_blocked"
		);
	});

	it("has no excuse for a published mod", () => {
		expect(statusExplanationKey({ status: "published", visibility: "public" })).toBeNull();
	});
});

describe("filterWorkshopMods", () => {
	const mods: WorkshopMod[] = [
		{ ...BASE, mod_id: "eldyn:cards", status: "draft", visibility: "private" },
		{
			...BASE,
			mod_id: "rival:boards",
			status: "published",
			visibility: "public",
			owned: false
		},
		{
			...BASE,
			mod_id: "rival:blocked",
			status: "blocked",
			visibility: "public",
			owned: false
		}
	];

	it("keeps every mod with the empty filter", () => {
		expect(filterWorkshopMods(mods, emptyWorkshopFilter())).toHaveLength(3);
	});

	it("searches the mod id case-insensitively", () => {
		const result = filterWorkshopMods(mods, { ...emptyWorkshopFilter(), query: "RIVAL" });
		expect(result.map((mod) => mod.mod_id)).toEqual(["rival:boards", "rival:blocked"]);
	});

	it("filters by status, visibility and ownership together", () => {
		const result = filterWorkshopMods(mods, {
			query: "",
			status: "published",
			visibility: "public",
			mineOnly: false
		});
		expect(result.map((mod) => mod.mod_id)).toEqual(["rival:boards"]);

		const mine = filterWorkshopMods(mods, { ...emptyWorkshopFilter(), mineOnly: true });
		expect(mine.map((mod) => mod.mod_id)).toEqual(["eldyn:cards"]);
	});
});
