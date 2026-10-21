import { describe, expect, it } from "vitest";
import { RuleSetItemSchema, parseRuleCatalogue } from "$lib/shop/rules";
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

	it("official.json names only known mod folders", () => {
		const knownMods = readdirSync(modsDirectory, { withFileTypes: true })
			.filter((entry: { isDirectory(): boolean }) => entry.isDirectory())
			.map((entry: { name: string }) => entry.name);
		expect(official.mods.filter((mod: string) => !knownMods.includes(mod))).toEqual([]);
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
