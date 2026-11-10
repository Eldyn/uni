import { describe, expect, it } from "vitest";
import { validateBundle } from "$lib/content/validateBundle";

const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { readdirSync, readFileSync } = await nodeModule("fs");
const { dirname, join, resolve } = await nodeModule("path");
const { fileURLToPath } = await nodeModule("url");

const fixtureRoot = resolve(
	dirname(fileURLToPath(import.meta.url)),
	"../../../../../tests/fixtures/content"
);

function fixturesIn(kind: "valid" | "invalid"): [string, unknown][] {
	return readdirSync(join(fixtureRoot, kind))
		.filter((name: string) => name.endsWith(".json"))
		.sort()
		.map((name: string) => [name, JSON.parse(readFileSync(join(fixtureRoot, kind, name), "utf8"))]);
}

// INFO: the C++ doctest in tests/unit must walk the same files and agree.
describe("shared content fixtures", () => {
	it("has fixtures to walk", () => {
		expect(fixturesIn("valid").length).toBeGreaterThan(0);
		expect(fixturesIn("invalid").length).toBeGreaterThan(0);
	});

	it.each(fixturesIn("valid"))("accepts valid/%s", (_name, bundle) => {
		expect(validateBundle(bundle)).toEqual([]);
	});

	it.each(fixturesIn("invalid"))("rejects invalid/%s", (_name, bundle) => {
		expect(validateBundle(bundle).length).toBeGreaterThan(0);
	});
});
