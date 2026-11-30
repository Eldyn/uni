import { describe, expect, it } from "vitest";

/**
 * The client never names the Bomb. Content data names the card, the shader and
 * every step; a `bomb` literal in a production file would be a hardcoded card.
 * Test files and fixtures may name it.
 */

const sourceFiles = import.meta.glob(
	[
		"../../../**/*.ts",
		"../../../**/*.svelte",
		"!../../../**/__tests__/**",
		"!../../../**/generated/**",
		"!../../../**/paraglide/**"
	],
	{ eager: true, query: "?raw", import: "default" }
) as Record<string, string>;

const skippedDirs = ["/fixtures/"];

/**
 * INFO: `bomb` is also the name of a base card art layer (`cards/bomb.png`),
 *       so the two face-name lists and the face-label table name it as a face,
 *       not as card logic. Only a bare face name may appear — a list element or
 *       an object key — and only in those files. Any behaviour that uses the
 *       name, such as a comparison or an array membership, still fails.
 */
const faceNameFiles = [
	"/cards/skinFaces.ts",
	"/game/three/cardFaceAtlas.ts",
	"/shop/skinGallery.ts"
];
const faceNameDeclaration = /^"bomb",?$|^bomb\s*:/;

function isFaceNameDeclaration(path: string, line: string): boolean {
	return faceNameFiles.some((file) => path.endsWith(file)) && faceNameDeclaration.test(line.trim());
}

const bombPattern = /\bbomb\b/i;

function findBombLiterals(): string[] {
	const findings: string[] = [];
	for (const [path, text] of Object.entries(sourceFiles)) {
		if (skippedDirs.some((dir) => path.includes(dir))) continue;
		if (path.endsWith(".test.ts")) continue;
		text.split("\n").forEach((line: string, index: number) => {
			if (isFaceNameDeclaration(path, line)) return;
			if (bombPattern.test(line)) findings.push(`${path}:${index + 1}: ${line.trim()}`);
		});
	}
	return findings;
}

describe("bomb content", () => {
	it("scans the client sources", () => {
		expect(Object.keys(sourceFiles).length).toBeGreaterThan(100);
	});

	it("no production client file names the bomb card", () => {
		expect(findBombLiterals().slice(0, 40)).toEqual([]);
	});

	it("exempts only a bare face name, never behaviour", () => {
		expect(isFaceNameDeclaration("/cards/skinFaces.ts", '\t"bomb"')).toBe(true);
		expect(isFaceNameDeclaration("/game/three/cardFaceAtlas.ts", '\t"bomb",')).toBe(true);
		expect(
			isFaceNameDeclaration("/shop/skinGallery.ts", '\tbomb: { key: "profile_card_bomb" }')
		).toBe(true);
		expect(isFaceNameDeclaration("/shop/skinGallery.ts", '["jolly", "jolly_draw4", "bomb"]')).toBe(
			false
		);
		expect(isFaceNameDeclaration("/cards/skinFaces.ts", 'if (name === "bomb") return;')).toBe(
			false
		);
		expect(isFaceNameDeclaration("/cards/skinFaces.ts", 'kind: "bomb"')).toBe(false);
	});

	it("the pattern finds a planted literal and skips unrelated words", () => {
		expect(bombPattern.test('const kind = "bomb";')).toBe(true);
		expect(bombPattern.test("explosion")).toBe(false);
	});
});
