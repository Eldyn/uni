import { describe, it, expect } from "vitest";
import { CardRegistry } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose } from "$components/game/animation/renderContext";
import { flipRenderer } from "$components/game/animation/stepRenderers/flip";
import { moveRenderer } from "$components/game/animation/stepRenderers/move";
import { shakeRenderer } from "$components/game/animation/stepRenderers/shake";
import { vi } from "vitest";
import { enableFlushProbe } from "$components/game/animation/flushProbe";

function seed(registry: CardRegistry) {
	return registry.ensureEntry("1", createDefaultFlightPose({ x: 0, y: 0, z: 0 }), {
		type: "blue",
		value: "4",
		members: {},
		properties: {}
	});
}

enableFlushProbe();

describe("card registry revisions", () => {
	it("bumps the pose revision only for a real pose change", () => {
		const registry = new CardRegistry();
		seed(registry);
		const revisions = registry.handleFor("1")!.revisions;

		registry.setPose("1", { x: 0 });
		expect(revisions.pose).toBe(0);

		registry.setPose("1", { x: 1 });
		expect(revisions.pose).toBe(1);

		registry.setPose("1", { x: 1 });
		expect(revisions.pose).toBe(1);
	});

	it("keeps the card revision and the meta object when the same card arrives again", () => {
		const registry = new CardRegistry();
		seed(registry);
		const handle = registry.handleFor("1")!;
		const meta = handle.card;

		seed(registry);
		expect(handle.revisions.card).toBe(1);
		expect(handle.card).toBe(meta);

		registry.ensureEntry("1", createDefaultFlightPose({ x: 0 }), {
			type: "red",
			value: "9"
		});
		expect(handle.revisions.card).toBe(2);
		expect(handle.card.type).toBe("red");
	});

	it("bumps the decoration revision only when the decoration really changes", () => {
		const registry = new CardRegistry();
		seed(registry);
		const revisions = registry.handleFor("1")!.revisions;

		registry.setDecoration("1", { dimmed: false });
		expect(revisions.decoration).toBe(1);
		registry.setDecoration("1", { dimmed: false });
		expect(revisions.decoration).toBe(1);
		registry.setDecoration("1", { dimmed: true });
		expect(revisions.decoration).toBe(2);
	});

	it("bumps the pose revision when a renderer tweens the pose object", () => {
		const registry = new CardRegistry();
		const pose = seed(registry);
		const timeline = flipRenderer({ target: "1", op: "flip", payload: {} } as never, {
			getPose: () => pose,
			resolveAnchor: () => [0, 0, 0],
			bumpPose: (cardId) => registry.bumpPose(cardId)
		});
		try {
			timeline.progress(0.25);
			expect(registry.handleFor("1")!.revisions.pose).toBeGreaterThan(0);
		} finally {
			timeline.kill();
		}
	});

	it("counts a card flying to the discard, and lands it where the anchor is", () => {
		const registry = new CardRegistry();
		const pose = seed(registry);
		const bumps = vi.fn();
		const timeline = moveRenderer(
			{ target: "1", op: "move", payload: { to: "discard-pile" } } as never,
			{ getPose: () => pose, resolveAnchor: () => [5, 0, -3], bumpPose: bumps }
		);
		try {
			timeline.progress(0.5);
			expect(bumps).toHaveBeenCalled();
			timeline.progress(1);
			expect(pose.x).toBeCloseTo(5);
			expect(pose.z).toBeCloseTo(-3);
		} finally {
			timeline.kill();
		}
	});

	it("counts a landing shake", () => {
		const registry = new CardRegistry();
		const pose = seed(registry);
		const bumps = vi.fn();
		const timeline = shakeRenderer({ target: "1", op: "shake", payload: {} } as never, {
			getPose: () => pose,
			resolveAnchor: () => [0, 0, 0],
			bumpPose: bumps
		});
		try {
			timeline.progress(0.5);
			expect(bumps).toHaveBeenCalled();
		} finally {
			timeline.kill();
		}
	});

	it("counts every target of a skipped beat, with its pose already landed", () => {
		const registry = new CardRegistry();
		const pose = seed(registry);
		// An owner that keeps the card after the flight, like the discard pile.
		registry.setPoseProvider("1", () => [5, 0, -3]);

		void registry.enqueue([[{ op: "move", target: "1", payload: { to: "discard-pile" } }]], () => [
			5, 0, -3
		]);
		const before = registry.handleFor("1")!.revisions.pose;
		registry.skipCurrent();

		expect(registry.handleFor("1")!.revisions.pose).toBeGreaterThan(before);
		expect(pose.x).toBeCloseTo(5);
		expect(pose.z).toBeCloseTo(-3);
		registry.dispose();
	});

	it("bumps the interaction revision when a lift or push value really changes", () => {
		const registry = new CardRegistry();
		const pose = seed(registry);
		const revisions = registry.handleFor("1")!.revisions;

		registry.tick(1 / 60);
		const settled = revisions.interaction;
		registry.tick(1 / 60);
		expect(revisions.interaction).toBe(settled);

		registry.setDecoration("1", { hovered: true, instant: true });
		registry.tick(1 / 60);
		expect(pose.liftT).toBe(1);
		expect(revisions.interaction).toBeGreaterThan(settled);
	});

	it("drops every revision when the entry retires", () => {
		const registry = new CardRegistry();
		seed(registry);
		registry.removeEntry("1");
		expect(registry.handleFor("1")).toBeUndefined();
		seed(registry);
		expect(registry.handleFor("1")!.revisions.pose).toBe(0);
	});
});
