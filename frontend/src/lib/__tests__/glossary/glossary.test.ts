import { beforeEach, describe, expect, it } from "vitest";
import { getGlossaryEntry, hasGlossaryKeyword } from "$lib/glossary/glossary";
import { storeCardDefs } from "$lib/stores/cardDefs.svelte";
import { storeModGlossary } from "$lib/stores/modGlossary.svelte";
import { storeModTexts } from "$lib/stores/modTexts.svelte";
import { SHIPPED_LOCALES, prepareCoreTexts } from "./coreTextsHarness";

describe("namespaced glossary", () => {
	beforeEach(async () => {
		await prepareCoreTexts("en");
	});

	it("resolves a namespaced mechanic", () => {
		expect(getGlossaryEntry("uni:turn", "en")?.title).toBe("Turn");
		expect(hasGlossaryKeyword("uni:turn")).toBe(true);
	});

	it("resolves a uni card kind through the automatic entry of the card", () => {
		const entry = getGlossaryEntry("uni:red_draw2", "en");
		expect(entry?.title).toBe("Red Draw Two (+2)");
		expect(entry?.description).toContain("[k=uni:draw]");
	});

	it("lets the glossary entry of wild replace the automatic entry of the wild card", () => {
		expect(getGlossaryEntry("uni:wild", "en")?.description).toContain(
			"The player chooses the active"
		);
	});

	it("falls back to the per-card key when no card-defs table is installed", () => {
		expect(getGlossaryEntry("uni:red_draw2", "en")?.title).toBe("Red Draw Two (+2)");
		storeCardDefs.reset();
		const fallback = getGlossaryEntry("uni:red_draw2", "en");
		expect(fallback?.title).toBe("Draw Two (+2)");
		expect(fallback?.title).not.toContain("{");
		expect(fallback?.description).not.toContain("{");
	});

	it("resolves every rule mod entry in each locale", async () => {
		for (const locale of SHIPPED_LOCALES) {
			await prepareCoreTexts(locale);
			for (const rule of [
				"seven_zero",
				"draw_stacking",
				"force_play",
				"jump_in",
				"progressive",
				"no_bluffing"
			]) {
				const entry = getGlossaryEntry(`uni:${rule}`, locale);
				expect(entry?.title, `${rule} title in ${locale}`).toBeTruthy();
				expect(entry?.description, `${rule} description in ${locale}`).toBeTruthy();
			}
		}
	});

	it("describes progressive as draw until playable, then choose", () => {
		expect(getGlossaryEntry("uni:progressive", "en")?.description).toContain(
			"choose whether to play it or keep it"
		);
	});

	it("returns null for an unknown keyword", () => {
		expect(getGlossaryEntry("uni:nope", "en")).toBeNull();
		expect(getGlossaryEntry("nope", "en")).toBeNull();
		expect(hasGlossaryKeyword("uni:nope")).toBe(false);
	});
});

describe("glossary before the uni texts arrive", () => {
	beforeEach(() => {
		storeModTexts.reset();
		storeModGlossary.reset();
	});

	it("gives null, never a raw key, with no listing at all", () => {
		expect(getGlossaryEntry("uni:turn", "en")).toBeNull();
		expect(hasGlossaryKeyword("uni:turn")).toBe(false);
	});
});
