import { describe, it, expect, vi, afterEach } from "vitest";
import CountingCardMesh from "./CountingCardMesh.svelte";
import { resetCounts, snapshotCounts, propWrites, flushTotal } from "./turnFlushProbe";
import { gsap } from "gsap";
import { moveRenderer } from "$components/game/animation/stepRenderers/move";

vi.mock("$components/game/three/CardMesh3D.svelte", () => ({ default: CountingCardMesh }));

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import CardView3D from "$components/game/three/CardView3D.svelte";
import { CardRegistry, type FlightHandle } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose } from "$components/game/animation/renderContext";

const BLUE_FOUR = { type: "blue", value: "4", members: {}, properties: {} };

async function settle(): Promise<void> {
	for (let i = 0; i < 4; i++) {
		await tick();
		flushSync();
	}
}

function meshCounts(): Record<string, number> {
	return Object.fromEntries(
		Object.entries(snapshotCounts()).filter(([key]) => key.startsWith("CardMesh3D."))
	);
}

async function mount(handle: FlightHandle) {
	render(CardView3D, { props: { handle } });
	await settle();
	resetCounts();
}

describe("CardView3D", () => {
	afterEach(() => {
		cleanup();
		resetCounts();
	});

	function seed(registry: CardRegistry): FlightHandle {
		registry.ensureEntry("1", createDefaultFlightPose({ x: 1, y: 0, z: 2 }), BLUE_FOUR);
		return registry.handleFor("1")!;
	}

	it("writes no prop when nothing about its card changed", async () => {
		const registry = new CardRegistry();
		await mount(seed(registry));

		registry.setPose("1", { x: 1 });
		registry.setDecoration("1", undefined);
		await settle();

		expect(meshCounts()).toEqual({});
		// The registry's own equality gates are what keep this card out of the
		// probe: an unconditional write would bump a revision and count a run.
		expect(flushTotal("cardViewRuns")).toBe(0);
		expect(flushTotal("poseSolves")).toBe(0);
	});

	it("counts a tweened card as one run", async () => {
		const registry = new CardRegistry();
		await mount(seed(registry));

		registry.bumpPose("1");
		await settle();

		expect(flushTotal("cardViewRuns")).toBe(1);
		expect(flushTotal("poseSolves")).toBe(1);
	});

	it("pushes only the position when its pose moves", async () => {
		const registry = new CardRegistry();
		await mount(seed(registry));

		registry.setPose("1", { x: 2 });
		await settle();

		expect(meshCounts()).toEqual({ "CardMesh3D.position": 1 });
		// The face plan is keyed on the `card` object, so a pose change reuses it.
		expect(meshCounts()["CardMesh3D.card"]).toBeUndefined();
	});

	it("moves only the card whose pose changed", async () => {
		const registry = new CardRegistry();
		seed(registry);
		registry.ensureEntry("2", createDefaultFlightPose({ x: 4, y: 0, z: 2 }), BLUE_FOUR);
		render(CardView3D, { props: { handle: registry.handleFor("1")! } });
		render(CardView3D, { props: { handle: registry.handleFor("2")! } });
		await settle();
		resetCounts();

		registry.setPose("1", { x: 5 });
		await settle();

		const writes = snapshotCounts();
		expect(flushTotal("cardViewRuns")).toBe(1);
		expect(writes["cardViewRuns:1"]).toBe(1);
		expect(writes["cardViewRuns:2"]).toBeUndefined();
		expect(flushTotal("poseSolves")).toBe(1);
		expect(propWrites()).toBeLessThanOrEqual(2);
	});

	it("counts a registry lift tween as a run", async () => {
		const registry = new CardRegistry();
		const handle = seed(registry);
		const pose = handle.pose;
		await mount(handle);

		// A hover starts the registry's own lift tween, which writes the pose
		// object directly and must still count the card as a run.
		registry.setDecoration("1", { hovered: true });
		registry.tick(1 / 60);
		const tween = gsap.getTweensOf(pose)[0];
		expect(tween).toBeDefined();
		resetCounts();
		tween.progress(0.5);
		await settle();

		expect(flushTotal("cardViewRuns")).toBe(1);
	});

	it("counts the runs of a card flying to the discard", async () => {
		const registry = new CardRegistry();
		const handle = seed(registry);
		await mount(handle);

		const timeline = moveRenderer(
			{ target: "1", op: "move", payload: { to: "discard-pile" } } as never,
			{
				getPose: () => handle.pose,
				resolveAnchor: () => [5, 0, -3],
				bumpPose: (cardId) => registry.bumpPose(cardId)
			}
		);
		try {
			timeline.progress(0.5);
			await settle();
			expect(flushTotal("cardViewRuns")).toBeGreaterThan(0);
			expect(flushTotal("poseSolves")).toBeGreaterThan(0);

			timeline.progress(1);
			await settle();
			expect(handle.pose.x).toBeCloseTo(5);
			expect(handle.pose.z).toBeCloseTo(-3);
			expect(meshCounts()["CardMesh3D.position"]).toBeGreaterThan(0);
		} finally {
			timeline.kill();
		}
	});

	it("pushes the card when its meta changes", async () => {
		const registry = new CardRegistry();
		const handle = seed(registry);
		await mount(handle);

		registry.ensureEntry("1", createDefaultFlightPose({ x: 1 }), { type: "red", value: "9" });
		await settle();

		expect(meshCounts()["CardMesh3D.card"]).toBe(1);
		expect(meshCounts()["CardMesh3D.position"]).toBeUndefined();
	});

	it("pushes the decoration fields when the decoration changes", async () => {
		const registry = new CardRegistry();
		await mount(seed(registry));

		registry.setDecoration("1", { dimmed: true });
		await settle();

		expect(meshCounts()["CardMesh3D.dimmed"]).toBe(1);
		expect(meshCounts()["CardMesh3D.card"]).toBeUndefined();
		expect(meshCounts()["CardMesh3D.position"]).toBeUndefined();
	});
});
