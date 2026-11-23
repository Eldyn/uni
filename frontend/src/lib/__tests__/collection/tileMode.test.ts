import { beforeEach, describe, expect, it } from "vitest";
import { storeTileMode } from "$lib/collection/tileMode.svelte";

describe("storeTileMode", () => {
	beforeEach(() => {
		storeTileMode.reset();
	});

	it("starts in Item mode", () => {
		expect(storeTileMode.mode).toBe("item");
	});

	it("holds the Avatar choice for the session", () => {
		storeTileMode.mode = "avatar";
		expect(storeTileMode.mode).toBe("avatar");
	});

	it("resets to Item mode", () => {
		storeTileMode.mode = "avatar";
		storeTileMode.reset();
		expect(storeTileMode.mode).toBe("item");
	});
});
