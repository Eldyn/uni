import { describe, expect, it } from "vitest";
import { KNOWN_FEATURES, compareVersions, gateContent } from "$lib/content/gate";
import { liveDocument } from "./contentFixtures";

type Gated = Record<string, unknown>;

function withGate(id: string, gate: Gated) {
	return {
		id,
		slot: "eyes",
		name: id,
		asset: { kind: "strip", path: `eyes/${id.replace(":", "_")}.png` },
		regions: 1,
		rarity: "common",
		price: 50,
		...gate
	};
}

function itemIds(document: { catalogue: Record<string, unknown> }): string[] {
	return (document.catalogue.items as { id: string }[]).map((item) => item.id);
}

describe("compareVersions", () => {
	it("orders by major, minor then patch", () => {
		expect(compareVersions("0.7.0", "0.6.9")).toBeGreaterThan(0);
		expect(compareVersions("0.7.0", "0.7.0")).toBe(0);
		expect(compareVersions("0.7.1", "0.10.0")).toBeLessThan(0);
		expect(compareVersions("1.0.0", "0.99.99")).toBeGreaterThan(0);
	});

	it("ignores a prerelease suffix on the app version", () => {
		expect(compareVersions("0.7.0-rc.1", "0.7.0")).toBe(0);
	});
});

describe("gateContent", () => {
	it("starts with no known features", () => {
		expect(KNOWN_FEATURES.size).toBe(0);
	});

	it("keeps everything when nothing is gated", () => {
		const document = liveDocument();
		const gated = gateContent(document, "0.7.0");
		expect(itemIds(gated)).toEqual(itemIds(document));
	});

	it("removes an item that needs a newer client", () => {
		const document = liveDocument({ items: [withGate("uni:future", { min_client: "0.8.0" })] });
		expect(itemIds(gateContent(document, "0.7.0"))).not.toContain("uni:future");
		expect(itemIds(gateContent(document, "0.8.0"))).toContain("uni:future");
	});

	it("removes an item that requires an unknown feature", () => {
		const document = liveDocument({ items: [withGate("uni:neon", { requires: ["neon"] })] });
		expect(itemIds(gateContent(document, "9.0.0"))).not.toContain("uni:neon");
		expect(itemIds(gateContent(document, "9.0.0", new Set(["neon"])))).toContain("uni:neon");
	});

	it("removes hidden ids from the hero and the rows", () => {
		const document = liveDocument({
			items: [withGate("uni:future", { min_client: "0.8.0" })],
			hero: ["uni:future", "uni:rules_live"]
		});
		(document.catalogue.curation as { rows: unknown[] }).rows = [
			{ title: "New", itemIds: ["uni:future", "uni:eyes_live"] }
		];
		const gated = gateContent(document, "0.7.0");
		const curation = gated.catalogue.curation as {
			hero: string[];
			rows: { itemIds: string[] }[];
		};
		expect(curation.hero).toEqual(["uni:rules_live"]);
		expect(curation.rows[0].itemIds).toEqual(["uni:eyes_live"]);
	});

	it("gates palettes and drops items that point at their swatches", () => {
		const document = liveDocument({
			items: [withGate("uni:tinted", { default_colors: ["neon:pink"] })]
		});
		(document.catalogue.palettes as unknown[]).push({
			id: "neon",
			name: "Neon",
			price: 100,
			min_client: "0.8.0",
			swatches: [{ id: "neon:pink", hex: "#ff00ff" }]
		});
		const gated = gateContent(document, "0.7.0");
		const paletteIds = (gated.catalogue.palettes as { id: string }[]).map((entry) => entry.id);
		expect(paletteIds).toEqual(["basic"]);
		expect(itemIds(gated)).not.toContain("uni:tinted");
	});

	it("gates rule sets and drops them from the hero", () => {
		const document = liveDocument();
		(document.rules.items as Gated[])[0].min_client = "0.8.0";
		const gated = gateContent(document, "0.7.0");
		expect(gated.rules.items).toEqual([]);
		expect((gated.catalogue.curation as { hero: string[] }).hero).toEqual([]);
	});

	it("does not change the input", () => {
		const document = liveDocument({ items: [withGate("uni:future", { min_client: "0.8.0" })] });
		const before = JSON.stringify(document);
		gateContent(document, "0.7.0");
		expect(JSON.stringify(document)).toBe(before);
	});

	it("passes a malformed document through for the parser to reject", () => {
		expect(gateContent({ catalogue: 3, rules: null }, "0.7.0")).toEqual({
			catalogue: 3,
			rules: null
		});
	});
});
