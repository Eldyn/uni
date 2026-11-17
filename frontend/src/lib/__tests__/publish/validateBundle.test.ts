import { describe, expect, it } from "vitest";
import { validateBundle } from "$lib/content/validateBundle";
// @ts-expect-error ESM script helper without type declarations
import { buildBundle } from "../../../../scripts/lib/publishBundle.mjs";

const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { dirname, join, resolve } = await nodeModule("path");
const { fileURLToPath } = await nodeModule("url");

const frontendRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../../..");
const SHA = "a".repeat(64);

function repoBundle(): Record<string, any> {
	return buildBundle({
		catalogueDirectory: join(frontendRoot, "../avatar/catalogue"),
		publicDirectory: join(frontendRoot, "public/assets")
	}).bundle;
}

describe("validateBundle", () => {
	it("accepts the repo catalogue as a bundle", () => {
		expect(validateBundle(repoBundle())).toEqual([]);
	});

	it("accepts a rule set as a hero", () => {
		const bundle = repoBundle();
		bundle.catalogue.curation.hero.push(bundle.rules.items[0].id);
		expect(validateBundle(bundle)).toEqual([]);
	});

	it("rejects an unknown hero id and an unknown row id", () => {
		const bundle = repoBundle();
		bundle.catalogue.curation.hero.push("uni:nope");
		bundle.catalogue.curation.rows.push({ title: "Row", itemIds: ["uni:nope2"] });
		const errors = validateBundle(bundle).join("\n");
		expect(errors).toContain("uni:nope");
		expect(errors).toContain("uni:nope2");
	});

	it("rejects a bad content_version", () => {
		for (const contentVersion of [0, -1, 1.5, "2"]) {
			const bundle = { ...repoBundle(), content_version: contentVersion };
			expect(validateBundle(bundle).join("\n")).toContain("content_version");
		}
		expect(validateBundle({ ...repoBundle(), content_version: 3 })).toEqual([]);
	});

	it("rejects a malformed content: reference", () => {
		const bundle = repoBundle();
		bundle.catalogue.items[0].asset.path = "content:abc";
		expect(validateBundle(bundle).join("\n")).toContain("content:<64 hex>");
		bundle.catalogue.items[0].asset.path = `content:${SHA}`;
		expect(validateBundle(bundle)).toEqual([]);
	});

	it("rejects a malformed content: reference in card face faces", () => {
		const bundle = repoBundle();
		const face = bundle.catalogue.items.find((item: any) => item.slot === "card_face");
		face.asset.faces = { skip: "content:abc" };
		expect(validateBundle(bundle).join("\n")).toContain("content:<64 hex>");
		face.asset.faces = { skip: `content:${SHA}` };
		expect(validateBundle(bundle)).toEqual([]);
	});

	it("rejects a bundle that is not an object with catalogue and rules", () => {
		expect(validateBundle(null).length).toBeGreaterThan(0);
		expect(validateBundle({ catalogue: {} }).length).toBeGreaterThan(0);
	});

	it("rejects an official rule set that carries gating", () => {
		const bundle = repoBundle();
		const starter = bundle.rules.items.find((rule: any) => rule.starter);
		if (starter) {
			starter.min_client = "0.7.0";
			expect(validateBundle(bundle).length).toBeGreaterThan(0);
		}
	});
});
