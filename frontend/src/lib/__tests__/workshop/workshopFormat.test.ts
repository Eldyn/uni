import { describe, expect, it } from "vitest";
import {
	formatBundleBytes,
	formatWorkshopDate,
	formatWorkshopTime,
	shortBundleHash,
	statusBadgeKey,
	statusExplanationKey
} from "$lib/workshop/workshopFormat";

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

describe("formatWorkshopDate", () => {
	it("shows a dash for never and a date without a clock time", () => {
		expect(formatWorkshopDate(0, "en")).toBe("—");
		const shown = formatWorkshopDate(1_760_000_000, "en");
		expect(shown).toMatch(/2025/);
		expect(shown).not.toMatch(/:/);
	});
});
