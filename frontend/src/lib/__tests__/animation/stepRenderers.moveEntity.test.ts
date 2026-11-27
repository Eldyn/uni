import { describe, expect, it, vi } from "vitest";
import { moveEntityRenderer } from "$components/game/animation/stepRenderers/moveEntity";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { RenderContext } from "$components/game/animation/renderContext";

function runtimeWith(): EntityRuntime {
	const runtime = new EntityRuntime();
	runtime.define("probe", { components: {} });
	const id = runtime.spawn("probe", { as: "p1" });
	if (id === 0) throw new Error("spawn failed");
	return runtime;
}

function ctx(runtime: EntityRuntime): RenderContext {
	return {
		entityRuntime: runtime,
		resolveAnchor: (name: string) => {
			if (name === "seat:a") return [0, 0, 0];
			if (name === "seat:b") return [5, 0, 5];
			throw new Error(`unknown anchor ${name}`);
		}
	} as RenderContext;
}

describe("moveEntityRenderer", () => {
	it("arcs the entity to the named anchor and writes the final position", () => {
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { from: "seat:a", to: "seat:b", height: 1, duration: 0.4 }
			},
			ctx(runtime)
		);
		expect(timeline.duration()).toBeCloseTo(0.4, 3);
		timeline.progress(1, false);
		expect(runtime.get(1)?.state.position).toEqual([5, 0, 5]);
	});

	it("warns and skips without a payload.to", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{ op: "moveEntity", target: "entity:p1", payload: {} },
			ctx(runtime)
		);
		expect(warn).toHaveBeenCalled();
		expect(timeline.duration()).toBe(0);
		warn.mockRestore();
	});

	it("warns and skips an anchor that throws", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { from: "table", to: "seat:b" }
			},
			ctx(runtime)
		);
		expect(warn).toHaveBeenCalled();
		expect(timeline.duration()).toBe(0);
		warn.mockRestore();
	});

	it("warns and skips an unknown target", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{ op: "moveEntity", target: "entity:missing", payload: { to: "seat:b" } },
			ctx(runtime)
		);
		expect(warn).toHaveBeenCalled();
		expect(timeline.duration()).toBe(0);
		warn.mockRestore();
	});

	it("keeps the legacy peak at the half-way point", () => {
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { from: "seat:a", to: "seat:b", height: 1, duration: 0.4 }
			},
			ctx(runtime)
		);
		timeline.progress(0.5, false);
		expect((runtime.get(1)?.state.position as number[])[1]).toBeCloseTo(1, 5);
	});

	it("adds the offset to the end anchor as a landing lift", () => {
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { from: "seat:a", to: "seat:b", offset: [0, 0.35, 0], duration: 0.2 }
			},
			ctx(runtime)
		);
		timeline.progress(1, false);
		expect(runtime.get(1)?.state.position).toEqual([5, 0.35, 5]);
	});

	it("moves relative to the start when only an offset is given", () => {
		const runtime = runtimeWith();
		runtime.setState(1, { position: [1, 0, 2] });
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { offset: [0, 0.8, 0], height: 0, duration: 0.2 }
			},
			ctx(runtime)
		);
		timeline.progress(1, false);
		expect(runtime.get(1)?.state.position).toEqual([1, 0.8, 2]);
	});

	it("runs one parabola with arc: true", () => {
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { from: "seat:a", to: "seat:b", arc: true, ease: "none", height: 2 }
			},
			ctx(runtime)
		);
		timeline.progress(0.25, false);
		const quarter = runtime.get(1)?.state.position as number[];
		expect(quarter[0]).toBeCloseTo(1.25, 5);
		expect(quarter[1]).toBeCloseTo(1.5, 5);
		timeline.progress(0.5, false);
		expect((runtime.get(1)?.state.position as number[])[1]).toBeCloseTo(2, 5);
	});

	it("spins and scales across the flight", () => {
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: {
					to: "seat:b",
					spinDeg: 180,
					spinAxis: "z",
					scaleFrom: 0.5,
					scaleTo: 1.5,
					ease: "none",
					arc: true
				}
			},
			ctx(runtime)
		);
		const state = (): Record<string, unknown> => runtime.get(1)?.state ?? {};
		expect(state().spinAxis).toBe("z");
		expect(state().scale).toBeCloseTo(0.5, 5);
		timeline.progress(0.5, false);
		expect(state().angle).toBeCloseTo(Math.PI / 2, 5);
		expect(state().scale).toBeCloseTo(1, 5);
		timeline.progress(1, false);
		expect(state().angle).toBeCloseTo(Math.PI, 5);
		expect(state().scale).toBeCloseTo(1.5, 5);
	});

	it("leaves angle and scale alone without spin or scale fields", () => {
		const runtime = runtimeWith();
		const angleBefore = runtime.get(1)?.state.angle;
		const timeline = moveEntityRenderer(
			{ op: "moveEntity", target: "entity:p1", payload: { to: "seat:b" } },
			ctx(runtime)
		);
		timeline.progress(1, false);
		expect(runtime.get(1)?.state.angle).toBe(angleBefore);
		expect(runtime.get(1)?.state.scale).toBeUndefined();
	});

	it("writes a velocity in flight and zero on landing", () => {
		const runtime = runtimeWith();
		const timeline = moveEntityRenderer(
			{
				op: "moveEntity",
				target: "entity:p1",
				payload: { from: "seat:a", to: "seat:b", arc: true, ease: "none", duration: 1 }
			},
			ctx(runtime)
		);
		timeline.progress(0.5, false);
		const velocity = runtime.get(1)?.state.velocity as number[];
		expect(velocity[0]).toBeCloseTo(5, 3);
		expect(velocity[2]).toBeCloseTo(5, 3);
		timeline.progress(1, false);
		expect(runtime.get(1)?.state.velocity).toEqual([0, 0, 0]);
	});
});
