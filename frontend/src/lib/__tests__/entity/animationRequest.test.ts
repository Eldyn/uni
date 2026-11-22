import { describe, expect, it } from "vitest";
import { parseAnimationPayload } from "$components/game/entity/animationRequest";

describe("parseAnimationPayload", () => {
	it("requires a clip name", () => {
		expect(parseAnimationPayload(undefined)).toBeNull();
		expect(parseAnimationPayload({})).toBeNull();
		expect(parseAnimationPayload({ clip: "" })).toBeNull();
		expect(parseAnimationPayload({ clip: 4 })).toBeNull();
	});

	it("clamps loop, speed and fade", () => {
		expect(parseAnimationPayload({ clip: "hit" })).toEqual({
			clip: "hit",
			loop: "repeat",
			speed: 1,
			fade: 0.15,
			restart: true
		});
		expect(
			parseAnimationPayload({ clip: "hit", loop: "once", speed: 9, fade: 9, restart: false })
		).toEqual({ clip: "hit", loop: "once", speed: 4, fade: 1, restart: false });
	});
});
