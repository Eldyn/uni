// The calm-mode rule of the Workshop browse screen: the quality tier, the OS
// reduced-motion setting and the in-game animation switch each ask for it, and
// any one of them is enough.

import { describe, expect, it } from "vitest";
import { isCalm } from "$lib/workshop/workshopCalm";

describe("isCalm", () => {
	it("is on for the low tier even with animations enabled", () => {
		expect(isCalm("low", false, true)).toBe(true);
	});

	it("is on for reduced motion even at the high tier", () => {
		expect(isCalm("high", true, true)).toBe(true);
	});

	it("is on when the player turned animations off", () => {
		expect(isCalm("high", false, false)).toBe(true);
	});

	it("is off only when the tier, the motion setting and the switch all allow it", () => {
		expect(isCalm("high", false, true)).toBe(false);
		expect(isCalm("medium", false, true)).toBe(false);
	});
});
