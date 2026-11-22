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
});
