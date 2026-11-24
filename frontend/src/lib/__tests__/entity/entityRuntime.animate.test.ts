import { describe, expect, it } from "vitest";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { AnimationRequest } from "$components/game/entity/animationRequest";

function runtime(): { runtime: EntityRuntime; id: number } {
	const value = new EntityRuntime();
	value.define("probe", { components: {} });
	const id = value.spawn("probe", { as: "p1" });
	if (id === 0) throw new Error("spawn failed");
	return { runtime: value, id };
}

function request(runtime: EntityRuntime, id: number): AnimationRequest {
	return runtime.get(id)?.state.animation as AnimationRequest;
}

const idle = { clip: "idle", loop: "repeat", speed: 1, fade: 0.15, restart: true } as const;

describe("EntityRuntime.animate", () => {
	it("ignores an unknown instance", () => {
		const value = new EntityRuntime();
		expect(value.animate(999, { ...idle })).toBe(false);
	});

	it("writes the request with a monotonic token", () => {
		const { runtime: value, id } = runtime();
		expect(value.animate(id, { ...idle })).toBe(true);
		const first = request(value, id);
		expect(first).toMatchObject({ name: "idle", loop: "repeat", speed: 1, fade: 0.15 });
		expect(first.token).toBeGreaterThan(0);

		expect(value.animate(id, { ...idle, restart: true })).toBe(true);
		expect(request(value, id).token).toBe(first.token + 1);
	});

	it("does not bump the token for a same-clip non-restart", () => {
		const { runtime: value, id } = runtime();
		value.animate(id, { ...idle });
		const first = request(value, id);
		expect(value.animate(id, { ...idle, restart: false })).toBe(false);
		expect(request(value, id).token).toBe(first.token);
	});

	it("accepts a different clip with restart false", () => {
		const { runtime: value, id } = runtime();
		value.animate(id, { ...idle });
		const first = request(value, id);
		expect(value.animate(id, { ...idle, clip: "hit", restart: false })).toBe(true);
		expect(request(value, id).name).toBe("hit");
		expect(request(value, id).token).toBe(first.token + 1);
	});
});
