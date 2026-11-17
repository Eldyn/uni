import { afterEach, beforeEach, describe, expect, it } from "vitest";
// @ts-expect-error ESM script helper without type declarations
import { buildBundle } from "../../../../scripts/lib/publishBundle.mjs";

const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { createHash } = await nodeModule("crypto");
const { mkdirSync, mkdtempSync, rmSync, writeFileSync } = await nodeModule("fs");
const { tmpdir } = await nodeModule("os");
const { join } = await nodeModule("path");

const PNG_BYTES = new TextEncoder().encode("\x89PNG\r\n\x1a\nfake-pixels");
const OTHER_BYTES = new TextEncoder().encode("\x89PNG\r\n\x1a\nother-pixels");

function sha256Of(bytes: Uint8Array): string {
	return createHash("sha256").update(bytes).digest("hex");
}

function writeJson(path: string, value: unknown) {
	mkdirSync(join(path, ".."), { recursive: true });
	writeFileSync(path, JSON.stringify(value));
}

let workDirectory: string;
let catalogueDirectory: string;
let publicDirectory: string;

beforeEach(() => {
	workDirectory = mkdtempSync(join(tmpdir(), "publish-bundle-"));
	catalogueDirectory = join(workDirectory, "catalogue");
	publicDirectory = join(workDirectory, "public");
	writeJson(join(catalogueDirectory, "meta.json"), { version: 1 });
	writeJson(join(catalogueDirectory, "featured.json"), {
		hero: ["uni:eyes_dot"],
		rows: []
	});
	writeJson(join(catalogueDirectory, "items/eyes/uni_eyes_dot.json"), {
		id: "uni:eyes_dot",
		order: 10,
		slot: "eyes",
		name: "Dot",
		asset: { kind: "strip", path: "eyes/uni_eyes_dot.png", masks: ["eyes/dot_mask.png"] },
		regions: 1,
		rarity: "common",
		price: 0
	});
	writeJson(join(catalogueDirectory, "items/card_back/uni_card_back_stars.json"), {
		id: "uni:card_back_stars",
		order: 10,
		slot: "card_back",
		name: "Stars",
		asset: { kind: "strip", path: "cards/backs/stars.png" },
		regions: 0,
		rarity: "common",
		price: 100
	});
	writeJson(join(catalogueDirectory, "rules/official.json"), { mods: ["wild_skip"] });
	writeJson(join(catalogueDirectory, "rules/uni_rules_party.json"), {
		id: "uni:rules_party",
		name: "Party",
		mods: ["party"],
		rarity: "common",
		price: 100,
		order: 10
	});
	mkdirSync(join(publicDirectory, "avatar/eyes"), { recursive: true });
	mkdirSync(join(publicDirectory, "cards/backs"), { recursive: true });
	writeFileSync(join(publicDirectory, "avatar/eyes/uni_eyes_dot.png"), PNG_BYTES);
	writeFileSync(join(publicDirectory, "avatar/eyes/dot_mask.png"), OTHER_BYTES);
	writeFileSync(join(publicDirectory, "cards/backs/stars.png"), PNG_BYTES);
});

afterEach(() => {
	rmSync(workDirectory, { recursive: true, force: true });
});

function build(options: Record<string, unknown> = {}) {
	return buildBundle({ catalogueDirectory, publicDirectory, ...options });
}

describe("buildBundle", () => {
	it("shapes the bundle as catalogue, rules and curation", () => {
		const { bundle } = build();
		expect(Object.keys(bundle).sort()).toEqual(["catalogue", "rules"]);
		expect(bundle.catalogue.curation.hero).toEqual(["uni:eyes_dot"]);
		expect(bundle.catalogue.featured).toBeUndefined();
		expect(bundle.rules.official).toEqual(["wild_skip"]);
		expect(bundle.rules.items.map((rule: { id: string }) => rule.id)).toEqual(["uni:rules_party"]);
	});

	it("adds content_version only when asked", () => {
		expect(build({ contentVersion: 7 }).bundle.content_version).toBe(7);
		expect("content_version" in build().bundle).toBe(false);
	});

	it("rewrites path and masks to content:<sha256> and lists the files to upload", () => {
		const { bundle, assets } = build();
		const eyes = bundle.catalogue.items.find((item: { id: string }) => item.id === "uni:eyes_dot");
		expect(eyes.asset.path).toBe(`content:${sha256Of(PNG_BYTES)}`);
		expect(eyes.asset.masks).toEqual([`content:${sha256Of(OTHER_BYTES)}`]);
		expect([...assets.keys()].sort()).toEqual([sha256Of(PNG_BYTES), sha256Of(OTHER_BYTES)].sort());
		expect(assets.get(sha256Of(OTHER_BYTES))).toBe(
			join(publicDirectory, "avatar/eyes/dot_mask.png")
		);
	});

	it("reads table cosmetics from the public root, not the avatar root", () => {
		const { bundle } = build();
		const back = bundle.catalogue.items.find(
			(item: { id: string }) => item.id === "uni:card_back_stars"
		);
		expect(back.asset.path).toBe(`content:${sha256Of(PNG_BYTES)}`);
	});

	it("keeps a folder asset as a built-in path and reports it", () => {
		mkdirSync(join(publicDirectory, "cards/skins/midnight"), { recursive: true });
		writeJson(join(catalogueDirectory, "items/card_face/uni_card_face_midnight.json"), {
			id: "uni:card_face_midnight",
			order: 10,
			slot: "card_face",
			name: "Midnight",
			asset: { kind: "strip", path: "cards/skins/midnight" },
			regions: 0,
			rarity: "common",
			price: 100
		});
		const { bundle, builtIn } = build();
		const face = bundle.catalogue.items.find(
			(item: { id: string }) => item.id === "uni:card_face_midnight"
		);
		expect(face.asset.path).toBe("cards/skins/midnight");
		expect(builtIn).toEqual(["cards/skins/midnight"]);
	});

	it("hashes per-face PNG art of a card face skin and keeps its folder built-in", () => {
		mkdirSync(join(publicDirectory, "cards/skins/dusk"), { recursive: true });
		writeFileSync(join(publicDirectory, "cards/skins/dusk/skip.png"), OTHER_BYTES);
		writeJson(join(catalogueDirectory, "items/card_face/uni_card_face_dusk.json"), {
			id: "uni:card_face_dusk",
			order: 20,
			slot: "card_face",
			name: "Dusk",
			asset: {
				kind: "still",
				path: "cards/skins/dusk",
				faces: { skip: "cards/skins/dusk/skip.png", "7": `content:${sha256Of(PNG_BYTES)}` }
			},
			regions: 0,
			rarity: "common",
			price: 100
		});
		const { bundle, assets, builtIn } = build();
		const face = bundle.catalogue.items.find(
			(item: { id: string }) => item.id === "uni:card_face_dusk"
		);
		expect(face.asset.path).toBe("cards/skins/dusk");
		expect(face.asset.faces).toEqual({
			skip: `content:${sha256Of(OTHER_BYTES)}`,
			"7": `content:${sha256Of(PNG_BYTES)}`
		});
		expect(assets.get(sha256Of(OTHER_BYTES))).toBe(
			join(publicDirectory, "cards/skins/dusk/skip.png")
		);
		expect(builtIn).toEqual(["cards/skins/dusk"]);
	});

	it("fails when a per-face file is missing", () => {
		writeJson(join(catalogueDirectory, "items/card_face/uni_card_face_dusk.json"), {
			id: "uni:card_face_dusk",
			order: 20,
			slot: "card_face",
			name: "Dusk",
			asset: { kind: "still", path: "cards", faces: { skip: "cards/skins/dusk/skip.png" } },
			regions: 0,
			rarity: "common",
			price: 100
		});
		mkdirSync(join(publicDirectory, "cards"), { recursive: true });
		expect(() => build()).toThrow(/cards\/skins\/dusk\/skip\.png/);
	});

	it("fails when an asset file is missing", () => {
		rmSync(join(publicDirectory, "avatar/eyes/dot_mask.png"));
		expect(() => build()).toThrow(/eyes\/dot_mask\.png/);
	});

	it("does not touch the catalogue tree it read", () => {
		const first = build().bundle;
		const second = build().bundle;
		expect(second).toEqual(first);
	});
});
