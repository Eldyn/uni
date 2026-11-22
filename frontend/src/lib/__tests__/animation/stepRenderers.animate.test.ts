import { describe, expect, it, vi } from "vitest";
import { animateRenderer } from "$components/game/animation/stepRenderers/animate";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { RenderContext } from "$components/game/animation/renderContext";

function runtimeWith(): EntityRuntime {
	const runtime = new EntityRuntime();
	runtime.define("probe", { components: { "visual.sprite": { sprite: "x" } } });
	const id = runtime.spawn("probe", { as: "p1" });
	expect(id).not.toBe(0);
	return runtime;
}

function ctx(runtime: EntityRuntime): RenderContext {
	return { entityRuntime: runtime } as RenderContext;
}

describe("animateRenderer", () => {
	it("writes a request onto the resolved entity and completes", () => {
		const runtime = runtimeWith();
		const animate = vi.spyOn(runtime, "animate");
		const handle = animateRenderer(
			{
				op: "animate",
				target: "entity:p1",
				payload: { clip: "hit", loop: "once", speed: 2, fade: 0 }
			},
			ctx(runtime)
		);
		expect(animate).toHaveBeenCalledWith(1, {
			clip: "hit",
			loop: "once",
			speed: 2,
			fade: 0,
			restart: true
		});
		expect(handle.persistent).toBe(false);
		expect(handle.blocking).toBeNull();
	});

	it("warns and skips an unknown target", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const runtime = runtimeWith();
		const handle = animateRenderer(
			{ op: "animate", target: "entity:missing", payload: { clip: "hit" } },
			ctx(runtime)
		);
		expect(warn).toHaveBeenCalled();
		expect(handle.blocking).toBeNull();
		warn.mockRestore();
	});

	it("warns and skips a missing clip", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const runtime = runtimeWith();
		animateRenderer({ op: "animate", target: "entity:p1", payload: {} }, ctx(runtime));
		expect(warn).toHaveBeenCalled();
		warn.mockRestore();
	});
});
