import { beforeEach, describe, expect, it, vi } from "vitest";
import { getGlossaryEntry, hasGlossaryKeyword } from "$lib/glossary/glossary";
import { storeCardDefs } from "$lib/stores/cardDefs.svelte";
import { storeModGlossary } from "$lib/stores/modGlossary.svelte";
import { storeModTexts } from "$lib/stores/modTexts.svelte";
import { textsUrl } from "$lib/i18n/modTexts";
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

	it("falls back to the per-card key when the kind slot members are incomplete", () => {
		storeCardDefs.ingestDefs({
			defs_digest: "incomplete-slot-members",
			mods: [{ id: "uni", index: 0, version: "1.0.0", texts: [] }],
			kinds: [
				{
					index: 0,
					string_id: "uni:red_draw2",
					label_key: "uni:draw2.label",
					description_key: "uni:draw2.description",
					slot_members: {}
				}
			],
			attributes: [{ id: "uni:color", visibility: "public", extensible: true }],
			members: [{ id: "uni:red", attribute: "uni:color", display_name: "uni:color.red" }],
			properties: []
		});
		const entry = getGlossaryEntry("uni:red_draw2", "en");
		expect(entry?.title).toBe("Draw Two (+2)");
		expect(entry?.title).not.toContain("{");
		expect(entry?.description).not.toContain("{");
	});

	it("gives null, never a raw key, when the per-card fallback is absent too", async () => {
		const body = JSON.stringify({
			"ghost_mod:kind.label": "{color} Ghost",
			"ghost_mod:kind.description": "A ghost."
		});
		const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(body));
		const hash = Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join(
			""
		);
		vi.stubGlobal(
			"fetch",
			vi.fn(async (url: string) =>
				url === textsUrl("ghost_mod", "en", hash)
					? new Response(body)
					: new Response("not found", { status: 404 })
			)
		);
		const payload = {
			mods: [
				{
					id: "ghost_mod",
					texts: [{ locale: "en", hash, size: body.length }],
					glossary: [
						{
							id: "ghost_mod:card",
							label_key: "ghost_mod:kind.label",
							description_key: "ghost_mod:kind.description",
							source: "card"
						}
					]
				}
			]
		};
		storeModTexts.ingestDefs(payload);
		storeModGlossary.ingestDefs(payload);
		await vi.waitFor(() =>
			expect(storeModTexts.resolve("ghost_mod:kind.label", {})).toBe("{color} Ghost")
		);
		expect(storeModGlossary.has("ghost_mod:card")).toBe(true);
		expect(getGlossaryEntry("ghost_mod:card", "en")).toBeNull();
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
