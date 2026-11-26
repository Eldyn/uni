import { describe, it, expect } from "vitest";
import { probeBuildAllowed } from "$components/game/animation/flushProbe";

describe("probe build gate", () => {
	it("allows a development build and the profile mode only", () => {
		expect(probeBuildAllowed(true, "development")).toBe(true);
		expect(probeBuildAllowed(true, "production")).toBe(true);
		expect(probeBuildAllowed(false, "profile")).toBe(true);
		expect(probeBuildAllowed(false, "production")).toBe(false);
		expect(probeBuildAllowed(false, "development")).toBe(false);
	});
});
