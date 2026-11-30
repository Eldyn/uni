import { existsSync, readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";
import { standardArtUrls } from "$components/game/three/cardFaceAtlas";
import { CARD_LAYER_FACES, CARD_VALUE_FACES } from "$lib/cards/skinFaces";

const REPO_ROOT = resolve(__dirname, "../../../../..");

/** The face order both the atlas and the C++ catalogue must match. */
const FACE_ORDER = [...CARD_LAYER_FACES, ...CARD_VALUE_FACES];

/** The face names the C++ catalogue accepts, read from its own list. */
function catalogueFaceNames(): string[] {
	const source = readFileSync(resolve(REPO_ROOT, "src/avatar/catalogue.cpp"), "utf8");
	const block = source.match(/SkinFaceNames\(\)[\s\S]*?\{([\s\S]*?)\};/);
	if (!block) throw new Error("SkinFaceNames block not found in catalogue.cpp");
	return [...block[1].matchAll(/"([^"]+)"/g)].map((match) => match[1]);
}

describe("card face lists", () => {
	it("keeps the client list, the atlas and the C++ catalogue in the same order", () => {
		expect(catalogueFaceNames()).toEqual(FACE_ORDER);
		const atlasNames = standardArtUrls()
			.map((source) => source.name)
			.filter((name) => name !== "back");
		expect(atlasNames).toEqual(FACE_ORDER);
	});

	it("has a base art PNG for every value face", () => {
		for (const face of CARD_VALUE_FACES) {
			const path = resolve(REPO_ROOT, `frontend/public/assets/cards/${face}.png`);
			expect(existsSync(path), `missing ${face}.png`).toBe(true);
		}
	});
});
