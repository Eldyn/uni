import { afterEach, describe, expect, it, vi } from "vitest";

vi.mock("virtual:avatar-catalogue", async () => {
	const { liveDocument } = await import("./contentFixtures");
	const document = liveDocument({ hero: [] });
	document.catalogue.items = (document.catalogue.items as { id: string }[]).filter(
		(item) => item.id !== "uni:eyes_live"
	);
	return { default: document.catalogue };
});
vi.mock("virtual:rule-catalogue", () => ({
	default: { official: ["wild_skip"], items: [] }
}));

import { getCatalogue, getItem, installContent, resetContentCache } from "$lib/avatar/catalogue";
import { getRuleSet } from "$lib/shop/rules";
import { liveDocument } from "./contentFixtures";

afterEach(() => resetContentCache());

describe("installContent", () => {
	it("serves the bundled content before anything is installed", () => {
		expect(getItem("uni:eyes_live")).toBeUndefined();
		expect(getRuleSet("uni:rules_live")).toBeUndefined();
	});

	it("replaces both catalogues with the live document", () => {
		installContent(liveDocument());
		expect(getItem("uni:eyes_live")?.price).toBe(100);
		expect(getRuleSet("uni:rules_live")?.name).toBe("Live rules");
		expect(getCatalogue().curation.hero).toEqual(["uni:rules_live"]);
	});

	it("checks hero ids against the live rule sets", () => {
		const document = liveDocument({ hero: ["uni:rules_missing"] });
		expect(() => installContent(document)).toThrow();
	});

	it("keeps the bundled content when the live catalogue is invalid", () => {
		const document = liveDocument();
		document.catalogue.items = [];
		expect(() => installContent(document)).toThrow();
		expect(getItem("uni:round")).toBeDefined();
		expect(getItem("uni:eyes_live")).toBeUndefined();
	});

	it("keeps the bundled rules when the live rules are invalid", () => {
		const document = liveDocument();
		document.rules = { official: [], items: [{ id: "bad" }] };
		expect(() => installContent(document)).toThrow();
		expect(getRuleSet("uni:rules_live")).toBeUndefined();
	});

	it("returns to the bundled content after a reset", () => {
		installContent(liveDocument());
		resetContentCache();
		expect(getItem("uni:eyes_live")).toBeUndefined();
		expect(getRuleSet("uni:rules_live")).toBeUndefined();
	});
});
