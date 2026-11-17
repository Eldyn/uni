import { describe, expect, it } from "vitest";
import {
	RuleSetItemSchema,
	isRuleSetAvailable,
	parseRuleCatalogue,
	readableModId
} from "$lib/shop/rules";
// @ts-expect-error plain ESM helper without types
import { readRuleCatalogue } from "../../../../scripts/lib/avatarCatalogue.mjs";

// The catalogue lives outside the Vite root, so it is read from disk through
// Node built-ins; the browser condition vitest runs with would otherwise
// shadow node:fs (same pattern as the other repo-wide file tests).
const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { readFileSync, readdirSync } = await nodeModule("fs");
const { dirname, join, resolve } = await nodeModule("path");
const { fileURLToPath } = await nodeModule("url");

const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../../../..");
const rulesDirectory = join(repoRoot, "avatar/catalogue/rules");
const modsDirectory = join(repoRoot, "mods");

const ruleFiles = readdirSync(rulesDirectory)
	.filter((name: string) => name.endsWith(".json"))
	.sort();
const official = JSON.parse(readFileSync(join(rulesDirectory, "official.json"), "utf8"));

describe("rule catalogue file", () => {
	it("every file under avatar/catalogue/rules parses with the schema", () => {
		for (const name of ruleFiles) {
			const json = JSON.parse(readFileSync(join(rulesDirectory, name), "utf8"));
			if (name === "official.json") continue;
			expect(() => RuleSetItemSchema.parse(json), name).not.toThrow();
		}
		const catalogue = parseRuleCatalogue(readRuleCatalogue(rulesDirectory));
		expect(catalogue.official).toEqual(official.mods);
		expect(catalogue.items).toHaveLength(ruleFiles.length - 1);
	});

	it("accepts a single item and a bundle sharing a mod", () => {
		const catalogue = parseRuleCatalogue(readRuleCatalogue(rulesDirectory));
		const single = catalogue.items.find((item) => item.id === "uni:rules_rebound");
		const bundle = catalogue.items.find((item) => item.id === "uni:rules_house_pack");
		expect(single?.mods).toEqual(["rebound"]);
		expect(bundle?.mods).toEqual(["rebound", "wild_skip"]);
	});

	it("reads every shop mod id as its manifest name", () => {
		const catalogue = parseRuleCatalogue(readRuleCatalogue(rulesDirectory));
		const shopMods = new Set(catalogue.items.flatMap((item) => item.mods));
		for (const mod of shopMods) {
			const manifest = JSON.parse(readFileSync(join(modsDirectory, mod, "mod.json"), "utf8"));
			expect(readableModId(mod), mod).toBe(manifest.mod.name);
		}
	});

	it("official.json names only known mod folders", () => {
		const knownMods = readdirSync(modsDirectory, { withFileTypes: true })
			.filter((entry: { isDirectory(): boolean }) => entry.isDirectory())
			.map((entry: { name: string }) => entry.name);
		expect(official.mods.filter((mod: string) => !knownMods.includes(mod))).toEqual([]);
	});

	it("parses the shop-gating fields and defaults them off", () => {
		const item = {
			id: "uni:rules_party",
			name: "Party Rules",
			mods: ["progressive"],
			rarity: "rare",
			price: 250,
			order: 10,
			unlisted: true,
			available_from: 1_700_000_000,
			available_until: 1_700_086_400
		};
		const parsed = RuleSetItemSchema.parse(item);
		expect(parsed.unlisted).toBe(true);
		expect(parsed.available_from).toBe(1_700_000_000);
		expect(parsed.available_until).toBe(1_700_086_400);

		const plain = RuleSetItemSchema.parse({
			id: "uni:rules_plain",
			name: "Plain Rules",
			mods: ["progressive"],
			rarity: "common",
			price: 100,
			order: 20
		});
		expect(plain.starter).toBe(false);
		expect(plain.hidden).toBe(false);
		expect(plain.unlisted).toBe(false);
		expect(plain.available_from).toBeUndefined();
		expect(plain.available_until).toBeUndefined();
	});

	it("is available only inside its window and when listed", () => {
		const item = RuleSetItemSchema.parse({
			id: "uni:rules_party",
			name: "Party Rules",
			mods: ["progressive"],
			rarity: "rare",
			price: 250,
			order: 10,
			available_from: 1_700_000_000,
			available_until: 1_700_086_400
		});

		expect(isRuleSetAvailable(item, 1_699_999_999_000)).toBe(false);
		expect(isRuleSetAvailable(item, 1_700_000_000_000)).toBe(true);
		expect(isRuleSetAvailable(item, 1_700_086_400_000)).toBe(true);
		expect(isRuleSetAvailable(item, 1_700_086_401_000)).toBe(false);
		expect(isRuleSetAvailable({ ...item, unlisted: true }, 1_700_000_000_000)).toBe(false);
	});

	it("an item with empty mods is rejected", () => {
		const item = {
			id: "uni:rules_party",
			name: "Party Rules",
			mods: ["progressive", "draw_stacking"],
			requires_mods: [],
			rarity: "rare",
			price: 250,
			starter: false,
			hidden: false,
			order: 10
		};
		expect(() => RuleSetItemSchema.parse(item)).not.toThrow();
		expect(() => RuleSetItemSchema.parse({ ...item, mods: [] })).toThrow();
	});
});

describe("rule set gating", () => {
	const ruleSet = {
		id: "uni:rules_gated",
		name: "Gated",
		mods: ["party"],
		rarity: "common",
		price: 100,
		order: 10
	};

	it("accepts min_client and requires", () => {
		const parsed = RuleSetItemSchema.parse({ ...ruleSet, min_client: "0.7.0", requires: ["x"] });
		expect(parsed.min_client).toBe("0.7.0");
		expect(parsed.requires).toEqual(["x"]);
	});

	it("rejects a malformed min_client or empty requires entry", () => {
		expect(() => RuleSetItemSchema.parse({ ...ruleSet, min_client: "0.7" })).toThrow();
		expect(() => RuleSetItemSchema.parse({ ...ruleSet, requires: [""] })).toThrow();
	});

	it("rejects gating on a starter rule set", () => {
		const starter = { ...ruleSet, starter: true };
		expect(() => RuleSetItemSchema.parse({ ...starter, min_client: "0.7.0" })).toThrow();
		expect(() => RuleSetItemSchema.parse({ ...starter, requires: ["x"] })).toThrow();
	});
});
