import { describe, expect, it } from "vitest";
import { entityShaderFrame, integrateTravel } from "$components/game/three/entityShader";
import type { Entity } from "$components/game/entity/registry";

function entity(components: Record<string, unknown>, state: Record<string, unknown> = {}): Entity {
	return { instanceId: 1, defId: "test:glow", components, state };
}

const clock = { time: 3, age: 2, delta: 0.016 };

describe("entityShaderFrame", () => {
	it("passes the clock and zero defaults", () => {
		expect(entityShaderFrame(entity({ "visual.shader": {} }), clock)).toEqual({
			uTime: 3,
			uDelta: 0.016,
			uAge: 2,
			uLifetime: 0,
			uProgress: 0,
			uVelocity: [0, 0, 0],
			uSpeed: 0,
			uOutcomeValue: 0,
			uOutcomeIndex: 0,
			uActiveColor: [1, 1, 1],
			uTargetPosition: [0, 0, 0],
			uOriginPosition: [0, 0, 0]
		});
	});

	it("maps the ttl to lifetime and progress", () => {
		const frame = entityShaderFrame(entity({ "lifetime.ttl": { seconds: 4 } }, { age: 2 }), clock);
		expect(frame.uLifetime).toBe(4);
		expect(frame.uProgress).toBe(0.5);
	});

	it("maps ballistic velocity to speed and keeps the vector", () => {
		const frame = entityShaderFrame(
			entity({ "movement.ballistic": {} }, { velocity: [3, 4, 0] }),
			clock
		);
		expect(frame.uVelocity).toEqual([3, 4, 0]);
		expect(frame.uSpeed).toBe(5);
	});

	it("reads the outcome value and index", () => {
		const frame = entityShaderFrame(entity({}, { outcome: { value: 7, index: 2 } }), clock);
		expect(frame.uOutcomeValue).toBe(7);
		expect(frame.uOutcomeIndex).toBe(2);
	});

	it("resolves movement anchors into origin and target", () => {
		const frame = entityShaderFrame(
			entity(
				{ "movement.linear": { from: "hand", to: "table" } },
				{ anchors: { hand: [1, 2, 3], table: [4, 5, 6] } }
			),
			clock
		);
		expect(frame.uOriginPosition).toEqual([1, 2, 3]);
		expect(frame.uTargetPosition).toEqual([4, 5, 6]);
	});

	it("degrades malformed state to the defaults", () => {
		const frame = entityShaderFrame(
			entity(
				{ "movement.arc": { from: "missing", to: "missing" }, "lifetime.ttl": { seconds: 0 } },
				{ velocity: "fast", outcome: "none" }
			),
			clock
		);
		expect(frame.uVelocity).toEqual([0, 0, 0]);
		expect(frame.uOutcomeValue).toBe(0);
		expect(frame.uProgress).toBe(0);
		expect(frame.uOriginPosition).toEqual([0, 0, 0]);
	});
});

describe("integrateTravel", () => {
	it("adds velocity times delta in place", () => {
		const travel: [number, number, number] = [1, 0, 0];
		const out = integrateTravel(travel, [2, -1, 4], 0.05);
		expect(out).toBe(travel);
		expect(travel[0]).toBeCloseTo(1.1);
		expect(travel[1]).toBeCloseTo(-0.05);
		expect(travel[2]).toBeCloseTo(0.2);
	});

	it("keeps the phase when the entity stops", () => {
		const travel: [number, number, number] = [0.5, 0, 0];
		integrateTravel(travel, [0, 0, 0], 0.016);
		expect(travel).toEqual([0.5, 0, 0]);
	});

	it("clamps a long stall and ignores non-finite input", () => {
		const travel: [number, number, number] = [0, 0, 0];
		integrateTravel(travel, [10, Number.NaN, 0], 5);
		expect(travel[0]).toBeCloseTo(1);
		expect(travel[1]).toBe(0);
		integrateTravel(travel, [10, 0, 0], Number.NaN);
		expect(travel[0]).toBeCloseTo(1);
	});
});
