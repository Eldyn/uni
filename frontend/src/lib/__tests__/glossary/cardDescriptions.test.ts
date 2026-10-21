import { afterEach, beforeEach, describe, it, expect, vi } from "vitest";
import { storeModTexts } from "$lib/stores/modTexts.svelte";
import { storeModGlossary } from "$lib/stores/modGlossary.svelte";
import { storeCardDefs } from "$lib/stores/cardDefs.svelte";
import { SHIPPED_LOCALES, prepareCoreTexts } from "./coreTextsHarness";
import {
	getCardDescription,
	getCardTitle,
	getCardInfo,
	cardInfoByKind,
	cardValueFromKind
} from "$lib/glossary/cardDescriptions";
import { ValueMap } from "$lib/generated/schemas";
import type { CardValue } from "$stores/game.svelte";
import cardCatalog from "../../../../../tests/fixtures/card_catalog/uni.json";

const CARD_KINDS = (cardCatalog as { kind_id: string }[]).map((card) => card.kind_id);

/** A text key shown verbatim instead of its text, such as `uni:skip.label`. */
const RAW_KEY = /^uni:[a-z0-9_]+\.(label|description)$/;

describe("cardDescriptions", () => {
	beforeEach(async () => {
		await prepareCoreTexts("en");
	});

	it("returns valid descriptions for all card values in ValueMap", async () => {
		for (const locale of ["en", "it"] as const) {
			await prepareCoreTexts(locale);
			for (const val of ValueMap) {
				const description = getCardDescription(val as CardValue);
				expect(description, `${locale} ${val}`).toBeTruthy();
				expect(description!.length).toBeGreaterThan(10);
			}
		}
	});

	it("contains keyword markup in action card descriptions", () => {
		const skipDesc = getCardDescription("skip");
		expect(skipDesc).toContain("[k=uni:skip]");
		expect(skipDesc).toContain("[k=uni:turn]");

		const draw2Desc = getCardDescription("+2");
		expect(draw2Desc).toContain("[k=uni:draw]");
		expect(draw2Desc).toContain("[k=uni:draw_pile]");

		const wildDesc = getCardDescription("jolly");
		expect(wildDesc).toContain("[k=uni:wild]");
		expect(wildDesc).toContain("[k=uni:color]");
	});

	it("returns formatted title for colored and wild cards", () => {
		const redSkip = getCardInfo({ type: "red", value: "skip" as CardValue });
		expect(redSkip?.title).toBe("Red Skip");

		const blue5 = getCardInfo({ type: "blue", value: "5" as CardValue });
		expect(blue5?.title).toBe("Blue 5");

		const wild = getCardInfo({ type: "black", value: "jolly" as CardValue });
		expect(wild?.title).toBe("Wild");

		const wild4 = getCardInfo({ type: "black", value: "jolly_draw4" as CardValue });
		expect(wild4?.title).toBe("Wild Draw Four (+4)");
	});

	it("maps a uni kind id back to a card value", () => {
		expect(cardValueFromKind("uni:red_draw2")).toBe("+2");
		expect(cardValueFromKind("uni:green_skip")).toBe("skip");
		expect(cardValueFromKind("uni:wild_draw4")).toBe("jolly_draw4");
		expect(cardValueFromKind("uni:blue_7")).toBe("7");
		expect(cardValueFromKind("mymod:thing")).toBeNull();
		expect(cardValueFromKind("uni:bogus")).toBeNull();
	});

	it("resolves card info from a kind id", () => {
		expect(cardInfoByKind("uni:red_draw2")?.title).toBe(getCardTitle({ type: "red", value: "+2" }));
		expect(cardInfoByKind("mymod:thing")).toBeNull();
	});

	it("gives the per-kind title of a card kind", () => {
		expect(cardInfoByKind("uni:blue_7")?.title).toBe("Blue 7");
		expect(cardInfoByKind("uni:red_draw2")?.title).toBe("Red Draw Two (+2)");
	});
});

describe("cardValueFromKind under the uni namespace", () => {
	beforeEach(async () => {
		await prepareCoreTexts("en");
	});

	it("reads a uni kind", () => {
		expect(cardValueFromKind("uni:red_5")).toBe("5");
		expect(cardValueFromKind("uni:wild_draw4")).toBe("jolly_draw4");
		expect(cardInfoByKind("uni:red_draw2")?.title).toBeTruthy();
	});

	it("still rejects other namespaces", () => {
		expect(cardValueFromKind("seven_zero:red_5")).toBeNull();
	});
});

describe("per-kind texts in every shipped locale", () => {
	for (const locale of SHIPPED_LOCALES) {
		it(`locale ${locale} resolves every card kind without a raw key or placeholder`, async () => {
			await prepareCoreTexts(locale);
			for (const kindId of CARD_KINDS) {
				const info = cardInfoByKind(kindId);
				expect(info, `${locale} ${kindId}`).not.toBeNull();
				expect(info!.title, `${locale} ${kindId} title`).not.toContain("{");
				expect(info!.description, `${locale} ${kindId} description`).not.toContain("{");
				expect(info!.title, `${locale} ${kindId} title`).not.toContain("uni:");
				expect(info!.description, `${locale} ${kindId} description`).not.toMatch(
					/uni:[a-z0-9_]+\.[a-z0-9_]+/
				);
				expect(info!.title, `${locale} ${kindId} title`).not.toMatch(RAW_KEY);
				expect(info!.description, `${locale} ${kindId} description`).not.toMatch(RAW_KEY);
				const value = cardValueFromKind(kindId);
				if (value !== null && /^\d+$/.test(value)) {
					expect(info!.title, `${locale} ${kindId} numbered title`).not.toMatch(/^\d+$/);
					expect(info!.title, `${locale} ${kindId} numbered title`).toContain(value);
				}
			}
		});
	}

	it("fills the color placeholder and uses the per-kind description", async () => {
		await prepareCoreTexts("en");
		const info = cardInfoByKind("uni:red_skip");
		expect(info?.title).toBe("Red Skip");
		expect(info?.description).toContain("Causes the next player");
	});

	it("renders a numbered title from the localized kind label, not its per-card text", async () => {
		await prepareCoreTexts("de");
		expect(cardInfoByKind("uni:blue_7")?.title).toBe("Blau 7");
		await prepareCoreTexts("ja");
		expect(cardInfoByKind("uni:blue_7")?.title).toBe("青 7");
	});
});

describe("member words in kind texts", () => {
	beforeEach(async () => {
		await prepareCoreTexts("en");
	});

	afterEach(() => {
		vi.restoreAllMocks();
	});

	it("falls back to the local id of a member without a display_name", () => {
		expect(storeCardDefs.lookupMember("uni:5")?.display_name).toBe("");
		expect(cardInfoByKind("uni:blue_5")?.title).toBe("Blue 5");
	});

	it("falls back to the local id when the member text is missing, never to a raw key", () => {
		vi.spyOn(console, "error").mockImplementation(() => {});
		storeCardDefs.ingestDefs({
			defs_digest: "missing-color-text",
			mods: [{ id: "uni", index: 0, version: "1.0.0", texts: [] }],
			kinds: [
				{
					index: 0,
					string_id: "uni:red_skip",
					label_key: "uni:skip.label",
					description_key: "uni:skip.description",
					slot_members: { color: "uni:red" }
				}
			],
			attributes: [{ id: "uni:color", visibility: "public", extensible: true }],
			members: [{ id: "uni:red", attribute: "uni:color", display_name: "uni:color.absent" }],
			properties: []
		});
		const title = getCardTitle({ type: "red", value: "skip" as CardValue });
		expect(title).toBe("red Skip");
		expect(title).not.toContain("uni:");
	});
});

describe("per-card fallback and loading", () => {
	beforeEach(async () => {
		await prepareCoreTexts("en");
	});

	it("uses the per-card key when the kind declares no text keys", () => {
		storeCardDefs.ingestDefs({
			defs_digest: "per-card-fallback",
			mods: [{ id: "uni", index: 0, version: "1.0.0", texts: [] }],
			kinds: [
				{
					index: 0,
					string_id: "uni:red_draw2",
					label_key: "",
					description_key: "",
					slot_members: { color: "uni:red" }
				}
			],
			attributes: [{ id: "uni:color", visibility: "public", extensible: true }],
			members: [{ id: "uni:red", attribute: "uni:color", display_name: "uni:color.red" }],
			properties: []
		});
		expect(getCardTitle({ type: "red", value: "+2" as CardValue })).toBe("Draw Two (+2)");
		expect(getCardDescription("+2")).toContain("Forces the next player");
	});

	it("gives null for per-kind texts while they load, with the defs table present", () => {
		storeModTexts.reset();
		expect(storeCardDefs.lookupByStringId("uni:red_skip")).toBeDefined();
		expect(cardInfoByKind("uni:red_skip")).toBeNull();
		expect(getCardTitle({ type: "blue", value: "5" as CardValue })).toBe("Blue 5");
	});
});

describe("card texts before the uni texts arrive", () => {
	beforeEach(() => {
		storeModTexts.reset();
		storeModGlossary.reset();
		storeCardDefs.reset();
	});

	it("gives null, never a raw key", () => {
		expect(getCardDescription("skip")).toBeNull();
		expect(getCardTitle({ type: "red", value: "skip" as CardValue })).toBeNull();
		expect(getCardInfo({ type: "red", value: "skip" as CardValue })).toBeNull();
		expect(cardInfoByKind("uni:red_skip")).toBeNull();
	});

	it("keeps the colour title of a number card, which needs no text", () => {
		expect(getCardTitle({ type: "blue", value: "5" as CardValue })).toBe("Blue 5");
	});
});
