import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import {
	createDefaultFlightPose,
	type RenderContext
} from "$components/game/animation/renderContext";
import type { EffectHandle } from "$components/game/animation/effectHandle";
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

/** Mirrors how CardRegistry places a step: the handle's blocking timeline is
 *  added to the beat at the step's dispatch offset (its own `atS`, or its
 *  group's shared one). Tests drive this beat clock by hand — GSAP's root
 *  ticker never runs under vitest. */
function beatFor(handle: EffectHandle, atS = 0): gsap.core.Timeline {
	const beat = gsap.timeline();
	beat.add(handle.blocking!, atS);
	return beat;
}

/** Renders a burst and lets its timeline play to the end, returning the beat. */
function playToEnd(handle: EffectHandle, atS = 0): gsap.core.Timeline {
	const beat = beatFor(handle, atS);
	beat.progress(1);
	return beat;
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

		expect(handle.persistent).toBe(false);
		expect(handle.blocking).not.toBeNull();
		expect(handle.blocking!.duration()).toBeCloseTo(0.4, 6);

		playToEnd(handle);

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
	});

	it("spawns fully-defaulted particles for an empty inline object", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		playToEnd(emitParticlesRenderer(burstStep("screen", {}), ctxWith()));

		expect(spawn).toHaveBeenCalledWith(PARTICLE_EMITTER_DEFAULTS, PARTICLE_FALLBACK_ORIGIN);
		expect(warn).not.toHaveBeenCalled();
	});

	it("uses the resolver anchor for a named target", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		playToEnd(
			emitParticlesRenderer(burstStep("discard-pile"), ctxWith({ "discard-pile": [1, 1.2, -3] }))
		);

		expect(spawn).toHaveBeenCalledWith(expect.anything(), [1, 1.2, -3]);
		expect(warn).not.toHaveBeenCalled();
	});

	it('bursts at the board center for "table" without asking the resolver', () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const resolveAnchor = vi.fn<RenderContext["resolveAnchor"]>(() => [9, 9, 9]);

		playToEnd(
			emitParticlesRenderer(burstStep("table"), {
				getPose: () => createDefaultFlightPose(),
				resolveAnchor
			})
		);

		expect(resolveAnchor).not.toHaveBeenCalled();
		expect(spawn).toHaveBeenCalledWith(expect.anything(), PARTICLE_FALLBACK_ORIGIN);
	});

	it("falls back to the board center with one warning when the target has no anchor", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		const handle = emitParticlesRenderer(burstStep("card-42"), ctxWith());

		expect(warn).toHaveBeenCalledTimes(1);
		expect(warn).toHaveBeenCalledWith(expect.stringContaining("card-42"));
		expect(handle.blocking).not.toBeNull();

		playToEnd(handle);
		expect(spawn).toHaveBeenCalledWith(expect.anything(), PARTICLE_FALLBACK_ORIGIN);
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

	it("waits for the step's offset before spawning, then blocks its lifetime", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});

		const handle = emitParticlesRenderer(burstStep("screen", { lifetime: 0.6 }), ctxWith());
		const beat = beatFor(handle, 0.3);
		expect(beat.duration()).toBeCloseTo(0.9, 6);

		// Local time 0.18: the burst has not started yet.
		beat.progress(0.2);
		expect(spawn).not.toHaveBeenCalled();

		// Local time 0.45: past the 0.3 offset, inside the burst.
		beat.progress(0.5);
		expect(spawn).toHaveBeenCalledTimes(1);

		beat.progress(1);
		expect(spawn).toHaveBeenCalledTimes(1);
	});

	it("clear on skip only touches a burst that already spawned", () => {
		const spawn = vi.spyOn(storeParticles, "spawn").mockImplementation(() => {});
		const clear = vi.spyOn(storeParticles, "clear").mockImplementation(() => {});

		// Skipped while still before its offset: nothing of this burst is live,
		// so the field (and any earlier burst) is left alone.
		const early = emitParticlesRenderer(burstStep("screen", { lifetime: 0.5 }), ctxWith());
		const earlyBeat = beatFor(early, 0.3);
		earlyBeat.progress(0.1);
		early.skip();
		expect(spawn).not.toHaveBeenCalled();
		expect(clear).not.toHaveBeenCalled();
		expect(earlyBeat.duration()).toBe(0);

		// Skipped after the burst started: its particles are cleared.
		const late = emitParticlesRenderer(burstStep("screen", { lifetime: 0.5 }), ctxWith());
		const lateBeat = beatFor(late, 0.3);
		lateBeat.progress(0.5);
		expect(spawn).toHaveBeenCalledTimes(1);

		late.skip();
		expect(clear).toHaveBeenCalledTimes(1);
		expect(lateBeat.duration()).toBe(0);

		late.skip();
		expect(clear).toHaveBeenCalledTimes(1);
	});
});
