import { describe, it, expect } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";

const source = readFileSync(resolve(__dirname, "../../components/MainScreen.svelte"), "utf8");

const rulesFor = (selector: string) =>
	[...source.matchAll(new RegExp(`${selector.replace(/[.]/g, "\\.")}\\s*\\{([^}]*)\\}`, "g"))]
		.map((match) => match[1])
		.join("\n");

describe("MainScreen horizontal overflow", () => {
	it("keeps the oversized logo halo from widening the scroll area", () => {
		expect(rulesFor(".dither-halo")).toMatch(/135vw/);
		expect(rulesFor(".hero-zone")).toMatch(/overflow-x:\s*clip/);
	});

	it("clips only the hero, so the page still scrolls vertically", () => {
		expect(rulesFor(".hero-zone")).not.toMatch(/overflow(-y)?:\s*(hidden|clip)/);
		expect(rulesFor(".main-screen-root")).not.toMatch(/overflow-x/);
	});
});
