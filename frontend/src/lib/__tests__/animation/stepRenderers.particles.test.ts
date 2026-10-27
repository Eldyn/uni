import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import {
	createDefaultFlightPose,
	type RenderContext
} from "$components/game/animation/renderContext";
import {
	emitParticlesRenderer,
	PARTICLE_FALLBACK_ORIGIN
} from "$components/game/animation/stepRenderers/emitParticles";
import { storeParticles } from "$components/game/three/particles/particles.svelte";
import { PARTICLE_EMITTER_DEFAULTS } from "$components/game/three/particles/particleEmitter";
import type { AnimationStep } from "$components/game/animation/types";

/** A context whose anchor table mirrors the live controller: an unknown name
 *  throws, which the renderer has to absorb. */
function ctxWith(
	anchors: Record<string, [number, number, number]> = {},
	fastForwarding = false
): RenderContext {
	return {
		getPose: () => createDefaultFlightPose(),
		resolveAnchor(name) {
			const anchor = anchors[name];
			if (!anchor) throw new Error(`no anchor for ${name}`);
			return anchor;
		},
		fastForwarding
	};
}

function burstStep(target = "screen", particles: unknown = {}): AnimationStep {
	return { op: "emitParticles", target, payload: { particles } };
}

describe("emitParticles renderer", () => {
	afterEach(() => {
		vi.restoreAllMocks();
	});

	it("spawns an inline burst, blocks for its lifetime and does not warn", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const handle = emitParticlesRenderer(
			burstStep("screen", { count: 12, lifetime: 0.4, color: "#00FF00", speed: 2 }),
			ctxWith()
		);

		expect(spawn).toHaveBeenCalledTimes(1);
		expect(spawn).toHaveBeenCalledWith(
			expect.objectContaining({
				count: 12,
				lifetime: 0.4,
				color: "#00ff00",
				speed: 2,
				size: PARTICLE_EMITTER_DEFAULTS.size
			}),
			PARTICLE_FALLBACK_ORIGIN
		);
		expect(warn).not.toHaveBeenCalled();
		expect(handle.persistent).toBe(false);
		expect(handle.blocking).not.toBeNull();
		expect(handle.blocking!.duration()).toBeCloseTo(0.4, 6);
	});

	it("spawns fully-defaulted particles for an empty inline object", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		emitParticlesRenderer(burstStep("screen", {}), ctxWith());

		expect(spawn).toHaveBeenCalledWith(PARTICLE_EMITTER_DEFAULTS, PARTICLE_FALLBACK_ORIGIN);
		expect(warn).not.toHaveBeenCalled();
	});

	it("uses the resolver anchor for a named target", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		emitParticlesRenderer(burstStep("discard-pile"), ctxWith({ "discard-pile": [1, 1.2, -3] }));

		expect(spawn).toHaveBeenCalledWith(expect.anything(), [1, 1.2, -3]);
		expect(warn).not.toHaveBeenCalled();
	});

	it('bursts at the board center for "table" without asking the resolver', () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const resolveAnchor = vi.fn<RenderContext["resolveAnchor"]>(() => [9, 9, 9]);

		emitParticlesRenderer(burstStep("table"), {
			getPose: () => createDefaultFlightPose(),
			resolveAnchor
		});

		expect(resolveAnchor).not.toHaveBeenCalled();
		expect(spawn).toHaveBeenCalledWith(expect.anything(), PARTICLE_FALLBACK_ORIGIN);
	});

	it("falls back to the board center with one warning when the target has no anchor", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const handle = emitParticlesRenderer(burstStep("card-42"), ctxWith());

		expect(spawn).toHaveBeenCalledWith(expect.anything(), PARTICLE_FALLBACK_ORIGIN);
		expect(warn).toHaveBeenCalledTimes(1);
		expect(warn).toHaveBeenCalledWith(expect.stringContaining("card-42"));
		expect(handle.blocking).not.toBeNull();
	});

	it("tolerates a resolver that throws", () => {
		vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		vi.spyOn(console, "warn").mockImplementation(() => {});
		const ctx: RenderContext = {
			getPose: () => createDefaultFlightPose(),
			resolveAnchor: () => {
				throw new Error("boom");
			}
		};

		expect(() => emitParticlesRenderer(burstStep("seat:bob"), ctx)).not.toThrow();
	});

	it("warns and spawns nothing when the inline params are invalid or missing", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const primitives = emitParticlesRenderer(burstStep("screen", "spark"), ctxWith());
		const missing = emitParticlesRenderer({ op: "emitParticles", target: "screen" }, ctxWith());

		for (const handle of [primitives, missing]) {
			expect(handle.blocking).toBeNull();
			expect(handle.persistent).toBe(false);
		}
		expect(spawn).not.toHaveBeenCalled();
		expect(warn).toHaveBeenCalledTimes(2);
		expect(warn).toHaveBeenCalledWith(expect.stringContaining("payload.particles"));
	});

	it("warns once and no-ops for the reserved bare emitter id", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const handle = emitParticlesRenderer(
			{ op: "emitParticles", target: "screen", payload: { emitter: "spark" } },
			ctxWith()
		);

		expect(handle.blocking).toBeNull();
		expect(spawn).not.toHaveBeenCalled();
		expect(warn).toHaveBeenCalledTimes(1);
		expect(warn).toHaveBeenCalledWith(expect.stringContaining("no registry"));
	});

	it("spawns nothing while the queue is fast-forwarding", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const handle = emitParticlesRenderer(burstStep("screen"), ctxWith({}, true));

		expect(spawn).not.toHaveBeenCalled();
		expect(warn).not.toHaveBeenCalled();
		expect(handle.blocking).toBeNull();
	});

	it("skip clears the burst and kills the blocking timeline once", () => {
		vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const clear = vi.spyOn(storeParticles, "clear").mockImplementation(() => {});

		const handle = emitParticlesRenderer(burstStep("screen", { lifetime: 0.5 }), ctxWith());
		const beat = gsap.timeline();
		beat.add(handle.blocking!);
		expect(beat.duration()).toBeCloseTo(0.5, 6);

		handle.skip();

		expect(clear).toHaveBeenCalledTimes(1);
		expect(beat.duration()).toBe(0);

		handle.skip();
		expect(clear).toHaveBeenCalledTimes(1);
	});
});
