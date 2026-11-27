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

const bombPattern = /\bbomb\b/i;

function findBombLiterals(): string[] {
	const findings: string[] = [];
	for (const [path, text] of Object.entries(sourceFiles)) {
		if (skippedDirs.some((dir) => path.includes(dir))) continue;
		if (path.endsWith(".test.ts")) continue;
		text.split("\n").forEach((line: string, index: number) => {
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

	it("the pattern finds a planted literal and skips unrelated words", () => {
		expect(bombPattern.test('const kind = "bomb";')).toBe(true);
		expect(bombPattern.test("explosion")).toBe(false);
	});
});
