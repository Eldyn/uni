import { describe, it, expect, vi } from "vitest";
import { flushSync } from "svelte";
import { gsap } from "gsap";
import {
	createCardRegistry,
	cardMetaFrom,
	CardRegistry,
	groupStarts,
	stepPosition
} from "$components/game/animation/cardRegistry.svelte";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import {
	disableFlushProbe,
	enableFlushProbe,
	flushProbeCounts,
	resetFlushProbe
} from "$components/game/animation/flushProbe";
import type { AnimationBeat, AnimationStep } from "$components/game/animation/types";

/** Test helper: mirrors the transitional wrapper baseBeats.svelte.ts uses
 *  around its own anchors objects (Task A7 Step 5) — turns a plain
 *  Record into the resolver function enqueue now requires. */
function resolverFor(
	anchors: Record<string, [number, number, number]>
): (name: string) => [number, number, number] {
	return (name) => {
		const anchor = anchors[name];
		if (!anchor) throw new Error(`no anchor registered for "${name}"`);
		return anchor;
	};
}

describe("CardRegistry", () => {
	it("plays beats in order and fires each step's onLand via enqueue's return", async () => {
		const queue = createCardRegistry();
		const order: string[] = [];

		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		queue.registerCardMeta("card-2", { type: "blue", value: "7" });

		const done = queue.enqueue(
			[
				[{ op: "move", target: "card-1", payload: { to: "discard-pile" } }],
				[{ op: "move", target: "card-2", payload: { to: "discard-pile" } }]
			],
			resolverFor({ "discard-pile": [1, 0, 1] })
		);
		queue.onBeatComplete = (index) => order.push(`beat-${index}`);

		queue.skipCurrent();
		await Promise.resolve();
		queue.skipCurrent();
		await done;

		expect(order).toEqual(["beat-0", "beat-1"]);
	});

	it("unknown op logs a warning and still advances the queue", async () => {
		const queue = createCardRegistry();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		queue.registerCardMeta("card-1", { type: "red", value: "5" });

		const done = queue.enqueue(
			[[{ op: "not-a-real-op", target: "card-1", payload: {} }]],
			resolverFor({})
		);
		await done;

		expect(warn).toHaveBeenCalledWith(expect.stringContaining("not-a-real-op"));
		warn.mockRestore();
	});

	it("skipping still resolves the beat instead of hanging", async () => {
		const queue = createCardRegistry();
		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		const done = queue.enqueue(
			[[{ op: "move", target: "card-1", payload: { to: "discard-pile" } }]],
			resolverFor({ "discard-pile": [1, 0, 1] })
		);
		queue.skipCurrent();
		await expect(done).resolves.toBeUndefined();
	});

	it("a card seeded via seedPose before enqueue still gets a rendered flight", async () => {
		const queue = createCardRegistry();
		queue.registerCardMeta("card-1", { type: "red", value: "5" });

		// baseBeats.svelte.ts calls seedPose (populating #poses) before enqueue
		// ever runs — getPose's activeFlights push must not be gated on #poses.
		queue.seedPose("card-1", {
			x: 1,
			y: 0,
			z: 2,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		});

		const done = queue.enqueue(
			[[{ op: "move", target: "card-1", payload: { to: "discard-pile" } }]],
			resolverFor({ "discard-pile": [5, 0, 5] })
		);

		expect(queue.activeFlights).toHaveLength(1);
		expect(queue.activeFlights[0].id).toBe("card-1");
		expect(queue.activeFlights[0].pose.x).toBe(1);

		queue.skipCurrent();
		await done;
	});

	it("seedPose mutates an existing pose in place instead of orphaning an activeFlights entry that already points at it", async () => {
		const queue = createCardRegistry();

		// Mirrors the real race: an owner's registration effect (LocalHand3D's
		// ensureEntry, Task A10) can run BEFORE baseBeats.svelte.ts's seedPose
		// call for the same newly-drawn card id — ensureEntry creates the pose
		// object and pushes it into activeFlights first.
		const idlePose = queue.ensureEntry(
			"card-1",
			{ x: 0, y: 0.04, z: 5, spinDeg: 0, flipDeg: 0, scale: 1, turned: false, opacity: 1 },
			{ type: "red", value: "5" }
		);

		// seedPose then runs — it must update the SAME object activeFlights
		// already references, not swap in a new one the flight never sees.
		queue.seedPose("card-1", {
			x: -3,
			y: 0.64,
			z: 4.94,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: true,
			opacity: 1
		});

		expect(queue.activeFlights).toHaveLength(1);
		const flight = queue.activeFlights[0];
		expect(flight.pose).toBe(idlePose); // same object identity, not replaced
		expect(flight.pose.x).toBe(-3);
		expect(flight.pose.y).toBeCloseTo(0.64);
		expect(flight.pose.z).toBeCloseTo(4.94);
		expect(flight.pose.turned).toBe(true);
	});

	it("the seeded pose object is the same reactive instance GSAP tweens, so the mounted flight updates live", async () => {
		const queue = createCardRegistry();
		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		queue.seedPose("card-1", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		});

		const done = queue.enqueue(
			[[{ op: "move", target: "card-1", payload: { to: "discard-pile" } }]],
			resolverFor({ "discard-pile": [9, 0, 9] })
		);

		const flightPose = queue.activeFlights[0].pose;
		// GSAP tweens the object returned by getPose in-place; that must be the
		// exact same object identity handed to the mounted flight, not a copy.
		flightPose.x = 42;
		expect(queue.activeFlights[0].pose.x).toBe(42);

		queue.skipCurrent();
		await done;
	});

	it("a renderer throwing on a bad step doesn't wedge the queue — other steps and later beats still run", async () => {
		const queue = createCardRegistry();
		const error = vi.spyOn(console, "error").mockImplementation(() => {});
		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		queue.registerCardMeta("card-2", { type: "blue", value: "7" });

		const done = queue.enqueue(
			[
				// move step missing payload.to — moveRenderer throws synchronously.
				[{ op: "move", target: "card-1", payload: {} }],
				[{ op: "move", target: "card-2", payload: { to: "discard-pile" } }]
			],
			resolverFor({ "discard-pile": [1, 0, 1] })
		);

		queue.skipCurrent();
		await Promise.resolve();
		queue.skipCurrent();
		await expect(done).resolves.toBeUndefined();

		expect(error).toHaveBeenCalled();
		error.mockRestore();
	});

	it("an unresolvable anchor thrown from a renderer doesn't wedge the queue", async () => {
		const queue = createCardRegistry();
		const error = vi.spyOn(console, "error").mockImplementation(() => {});
		queue.registerCardMeta("card-1", { type: "red", value: "5" });

		const done = queue.enqueue(
			[[{ op: "move", target: "card-1", payload: { to: "unregistered-anchor" } }]],
			resolverFor({})
		);

		await expect(done).resolves.toBeUndefined();
		expect(error).toHaveBeenCalled();
		error.mockRestore();
	});
});

describe("CardRegistry pose providers", () => {
	it("keeps a real entry idle at its provider's pose instead of deleting it when a beat retires it", () => {
		const registry = new CardRegistry();
		registry.registerCardMeta("42", { type: "red", value: "5" });
		registry.seedPose("42", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		});
		registry.setPoseProvider("42", () => [9, 0.02, 3]);

		const beat: AnimationBeat = [{ op: "move", target: "42", payload: { to: "somewhere" } }];
		const resolveAnchor = () => [9, 0, 3] as [number, number, number];

		const done = registry.enqueue([beat], resolveAnchor);
		flushSync();
		// GSAP timelines run on rAF; force-complete via skipCurrent for a
		// synchronous, deterministic test (same pattern skip-related tests
		// elsewhere in this codebase already use).
		registry.skipCurrent();
		return done.then(() => {
			expect(registry.activeFlights.some((f) => f.id === "42")).toBe(true);
			const flight = registry.activeFlights.find((f) => f.id === "42")!;
			expect(flight.pose.x).toBeCloseTo(9);
			expect(flight.pose.y).toBeCloseTo(0.02);
			expect(flight.pose.z).toBeCloseTo(3);
		});
	});

	it("releaseLanded hands a landed card back to its owner while the rest of its beat plays", () => {
		const registry = new CardRegistry();
		for (const id of ["A", "B"]) {
			registry.registerCardMeta(id, { type: "red", value: "5" });
			registry.seedPose(id, {
				x: 0,
				y: 0,
				z: 0,
				spinDeg: 0,
				flipDeg: 0,
				scale: 1,
				turned: false,
				opacity: 1
			});
		}
		registry.setPoseProvider("A", () => [4, 0.02, 2]);

		const beat: AnimationBeat = [
			{ op: "move", target: "A", payload: { to: "slot" } },
			{ op: "move", target: "B", payload: { to: "slot" }, atS: 0.1 }
		];
		const done = registry.enqueue([beat], () => [9, 0, 3]);
		flushSync();
		expect(registry.isBeatTarget("A")).toBe(true);

		registry.releaseLanded("A");
		expect(registry.isInTransit("A")).toBe(false);
		expect(registry.isBeatTarget("A")).toBe(false);
		expect(registry.isInTransit("B")).toBe(true);
		expect(registry.getPose("A")!.x).toBeCloseTo(4);
		expect(registry.getPose("A")!.z).toBeCloseTo(2);

		registry.skipCurrent();
		return done.then(() => {
			expect(registry.isInTransit("B")).toBe(false);
			expect(registry.isBeatTarget("A")).toBe(false);
			expect(registry.isBeatTarget("B")).toBe(false);
		});
	});

	it("deletes an anonymous entry (no provider registered) on retire, as before", () => {
		const registry = new CardRegistry();
		registry.seedPose("draw:bob:0", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: true,
			opacity: 1
		});

		const beat: AnimationBeat = [{ op: "move", target: "draw:bob:0", payload: { to: "seat:bob" } }];
		const resolveAnchor = () => [1, 0, -2] as [number, number, number];

		const done = registry.enqueue([beat], resolveAnchor);
		flushSync();
		registry.skipCurrent();
		return done.then(() => {
			expect(registry.activeFlights.some((f) => f.id === "draw:bob:0")).toBe(false);
		});
	});

	it("isInTransit reflects whether an entry currently has a live pose entry from an unfinished beat", () => {
		const registry = new CardRegistry();
		registry.seedPose("7", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		});
		expect(registry.isInTransit("7")).toBe(false);

		const beat: AnimationBeat = [{ op: "move", target: "7", payload: { to: "x" } }];
		registry.enqueue([beat], () => [1, 0, 1]);
		flushSync();
		expect(registry.isInTransit("7")).toBe(true);
	});

	it("reserves a queued beat's targets up front, so an owner can't delete the seeded pose while it waits", async () => {
		const registry = new CardRegistry();
		const seed = (id: string) =>
			registry.seedPose(id, {
				x: 0,
				y: 0,
				z: 0,
				spinDeg: 0,
				flipDeg: 0,
				scale: 1,
				turned: false,
				opacity: 1
			});
		seed("A");
		seed("B");

		// A starts playing immediately; B is queued behind it and hasn't begun.
		const doneA = registry.enqueue([[{ op: "move", target: "A", payload: { to: "x" } }]], () => [
			1, 0, 1
		]);
		const doneB = registry.enqueue([[{ op: "move", target: "B", payload: { to: "y" } }]], () => [
			2, 0, 2
		]);

		// The regression: without the up-front reservation, B was only marked
		// in-transit when its own beat started, leaving a window in which the
		// hand's cleanup effect saw it leave the row, removed it, and the
		// flight then recreated it at the origin as the dummy white "0".
		expect(registry.isInTransit("B")).toBe(true);
		expect(registry.getPose("B")).toBeDefined();

		registry.skipCurrent(); // finish A, pump B
		registry.skipCurrent(); // finish B
		await doneA;
		await doneB;
		flushSync();
		expect(registry.isInTransit("B")).toBe(false);
	});

	it("isInTransit is reactive and triggers effects when transit state changes", async () => {
		const registry = new CardRegistry();
		registry.seedPose("7", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		});

		let observed = false;
		let runs = 0;
		const cleanup = $effect.root(() => {
			$effect(() => {
				runs++;
				observed = registry.isInTransit("7");
			});
		});
		flushSync();
		expect(runs).toBe(1);
		expect(observed).toBe(false);

		const done = registry.enqueue([[{ op: "move", target: "7", payload: { to: "x" } }]], () => [
			1, 0, 1
		]);
		flushSync();
		expect(runs).toBe(2);
		expect(observed).toBe(true);

		registry.skipCurrent();
		await done;
		flushSync();
		expect(runs).toBe(3);
		expect(observed).toBe(false);

		cleanup();
	});

	it("setDecoration updates decoration in-place without replacing activeFlights array reference", () => {
		const registry = new CardRegistry();
		registry.ensureEntry(
			"c1",
			{ x: 0, y: 0, z: 0, spinDeg: 0, flipDeg: 0, scale: 1, turned: false, opacity: 1 },
			{ type: "red", value: "5" }
		);
		const originalArray = registry.activeFlights;
		registry.setDecoration("c1", { hovered: true });
		expect(registry.activeFlights).toBe(originalArray);
		expect(registry.activeFlights[0].decoration?.hovered).toBe(true);
	});

	it("ensureEntry and setDecoration called inside an effect do not cause a reactive cycle", () => {
		const registry = new CardRegistry();
		let runCount = 0;
		const cleanup = $effect.root(() => {
			$effect(() => {
				runCount++;
				registry.ensureEntry(
					"c1",
					{ x: 0, y: 0, z: 0, spinDeg: 0, flipDeg: 0, scale: 1, turned: false, opacity: 1 },
					{ type: "red", value: "5" }
				);
				registry.applyIdlePoseIfNotInTransit("c1");
				registry.setDecoration("c1", { hovered: true });
			});
		});
		flushSync();
		expect(runCount).toBe(1);
		cleanup();
	});

	it("clearDecoration deletes decoration outright instead of merging", () => {
		const registry = new CardRegistry();
		registry.ensureEntry(
			"42",
			{ x: 0, y: 0, z: 0, spinDeg: 0, flipDeg: 0, scale: 1, turned: false, opacity: 1 },
			{ type: "red", value: "5" }
		);
		registry.setDecoration("42", { hovered: true, hoverSpinDeg: 9, pushX: 1.5 });

		const handleBefore = registry.activeFlights.find((f) => f.id === "42");
		expect(handleBefore?.decoration?.hoverSpinDeg).toBe(9);

		registry.clearDecoration("42");
		const handleAfter = registry.activeFlights.find((f) => f.id === "42");
		expect(handleAfter?.decoration).toBeUndefined();

		// Subsequent setDecoration starts from empty, not merging previous hoverSpinDeg
		registry.setDecoration("42", { pushX: 2 });
		expect(handleAfter?.decoration?.pushX).toBe(2);
		expect(handleAfter?.decoration?.hoverSpinDeg).toBeUndefined();
	});
});

describe("CardRegistry register seam and effect handles", () => {
	it("register() adds a renderer that enqueue then runs", async () => {
		const queue = createCardRegistry();
		const renderer = vi.fn((_step: AnimationStep) => gsap.timeline());
		queue.register("spawnEntity", renderer);

		const done = queue.enqueue(
			[[{ op: "spawnEntity", target: "e1", payload: { entity: "dice" } }]],
			resolverFor({})
		);

		expect(renderer).toHaveBeenCalledTimes(1);
		queue.skipCurrent();
		await done;
	});

	it("a persistent, non-blocking handle does not block beat advance", async () => {
		const queue = createCardRegistry();
		const completed: number[] = [];
		queue.onBeatComplete = (index) => completed.push(index);
		queue.register("emitSound", () => ({ skip() {}, blocking: null, persistent: true }));

		await queue.enqueue([[{ op: "emitSound", target: "screen" }]], resolverFor({}));

		expect(completed).toEqual([0]);
	});

	it("an injected EntityRuntime is the same instance the spawnEntity op spawns into", async () => {
		const runtime = new EntityRuntime();
		runtime.define("dice", { components: {} });

		const registry = createCardRegistry(runtime);
		expect(registry.entityRuntime).toBe(runtime);

		await registry.enqueue(
			[[{ op: "spawnEntity", target: "screen", payload: { entity: "dice", as: "d1" } }]],
			resolverFor({})
		);

		// The shared instance: the future entity renderer observing this
		// runtime sees exactly what the step renderer spawned.
		expect(runtime.liveCount).toBe(1);
		expect(runtime.resolve("entity:d1")).toBeDefined();
	});

	it("skipCurrent calls every step's skip() before advancing", async () => {
		const queue = createCardRegistry();
		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		const skipped = vi.fn();
		queue.register("emitSound", () => ({ skip: skipped, blocking: null, persistent: true }));

		const done = queue.enqueue(
			[
				[
					{ op: "move", target: "card-1", payload: { to: "discard-pile" } },
					{ op: "emitSound", target: "screen" }
				]
			],
			resolverFor({ "discard-pile": [1, 0, 1] })
		);

		queue.skipCurrent();
		await done;

		expect(skipped).toHaveBeenCalledTimes(1);
	});
});

describe("CardRegistry groupId placement", () => {
	it("shares a group's first atS across its steps", () => {
		const beat: AnimationBeat = [
			{ op: "move", target: "a", atS: 0.4, groupId: "burst" },
			{ op: "move", target: "b", atS: 0.1, groupId: "burst" },
			{ op: "move", target: "c", atS: 0.7 }
		];
		const starts = groupStarts(beat);

		expect(stepPosition(beat[0], starts)).toBe(0.4);
		// b's own atS (0.1) is ignored in favour of the group's shared origin.
		expect(stepPosition(beat[1], starts)).toBe(0.4);
		// Ungrouped steps keep their own atS.
		expect(stepPosition(beat[2], starts)).toBe(0.7);
	});

	it("defaults a grouped step with no group atS to 0", () => {
		const beat: AnimationBeat = [{ op: "move", target: "a", groupId: "g" }];
		const starts = groupStarts(beat);
		expect(stepPosition(beat[0], starts)).toBe(0);
	});
});

describe("CardRegistry queue abandonment", () => {
	const beatFor = (card: string): AnimationBeat[] => [
		[{ op: "move", target: card, payload: { to: "discard-pile" } }]
	];
	const anchors = resolverFor({ "discard-pile": [1, 0, 1] });

	it("tells a listener when a flush abandons the queue", async () => {
		const queue = createCardRegistry();
		const listener = vi.fn();
		queue.onQueueAbandoned(listener);
		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		queue.registerCardMeta("card-2", { type: "red", value: "6" });
		const first = queue.enqueue(beatFor("card-1"), anchors);
		const second = queue.enqueue(beatFor("card-2"), anchors);

		queue.flushImmediately();
		await Promise.all([first, second]);

		expect(listener).toHaveBeenCalledTimes(1);
	});

	it("tells a listener when the registry is disposed", () => {
		const queue = createCardRegistry();
		const listener = vi.fn();
		queue.onQueueAbandoned(listener);

		queue.dispose();

		expect(listener).toHaveBeenCalledTimes(1);
	});

	it("tells a listener when the cap drops a waiting batch", async () => {
		const { storeFxBudget } = await import("$stores/fxBudget.svelte");
		const previous = storeFxBudget.queueMax;
		storeFxBudget.queueMax = 2;
		const queue = createCardRegistry();
		const listener = vi.fn();
		queue.onQueueAbandoned(listener);
		const warn = vi.spyOn(console, "warn").mockImplementation(() => undefined);
		for (const card of ["card-1", "card-2", "card-3", "card-4"]) {
			queue.registerCardMeta(card, { type: "red", value: "5" });
			void queue.enqueue(beatFor(card), anchors);
		}

		expect(listener).toHaveBeenCalled();
		warn.mockRestore();
		storeFxBudget.queueMax = previous;
		queue.flushImmediately();
	});

	it("does not tell a listener about a single skip", async () => {
		const queue = createCardRegistry();
		const listener = vi.fn();
		queue.onQueueAbandoned(listener);
		queue.registerCardMeta("card-1", { type: "red", value: "5" });
		const done = queue.enqueue(beatFor("card-1"), anchors);

		queue.skipCurrent();
		await done;

		expect(listener).not.toHaveBeenCalled();
	});

	it("stops telling a listener after it unsubscribes", () => {
		const queue = createCardRegistry();
		const listener = vi.fn();
		const unsubscribe = queue.onQueueAbandoned(listener);
		unsubscribe();

		queue.flushImmediately();

		expect(listener).not.toHaveBeenCalled();
	});

	it("keeps going when a listener throws", () => {
		const queue = createCardRegistry();
		const error = vi.spyOn(console, "error").mockImplementation(() => undefined);
		const later = vi.fn();
		queue.onQueueAbandoned(() => {
			throw new Error("listener failed");
		});
		queue.onQueueAbandoned(later);

		queue.flushImmediately();

		expect(later).toHaveBeenCalledTimes(1);
		error.mockRestore();
	});

	it("carries members and properties into the flight meta", () => {
		const meta = cardMetaFrom({
			type: "red",
			value: "5",
			kind: "uni:red_5",
			members: { color: "uni:blue" },
			properties: { "uni:revealed": true }
		});

		expect(meta.members).toEqual({ color: "uni:blue" });
		expect(meta.properties).toEqual({ "uni:revealed": true });
	});

	it("registerCardMeta replaces the members and properties on the live handle", () => {
		const queue = createCardRegistry();
		queue.ensureEntry(
			"card-1",
			{ x: 0, y: 0, z: 0, spinDeg: 0, flipDeg: 0, scale: 1, turned: false, opacity: 1 },
			{ type: "red", value: "5", members: {}, properties: {} }
		);

		queue.registerCardMeta("card-1", {
			type: "red",
			value: "5",
			members: { color: "uni:blue" },
			properties: { "uni:revealed": true }
		});

		expect(queue.activeFlights[0].card.members).toEqual({ color: "uni:blue" });
		expect(queue.activeFlights[0].card.properties).toEqual({ "uni:revealed": true });
	});

	it("preserves display-only meta when live card state changes", () => {
		const queue = createCardRegistry();
		queue.ensureEntry(
			"card-1",
			{ x: 0, y: 0, z: 0, spinDeg: 0, flipDeg: 0, scale: 1, turned: false, opacity: 1 },
			{ type: "wild", value: "0", wildColor: "red" }
		);
		queue.registerCardMeta("card-1", {
			type: "wild",
			value: "0",
			wildColor: "red"
		});

		queue.updateCardState("card-1", { color: "uni:blue" }, { "uni:revealed": true });

		expect(queue.activeFlights[0].card.wildColor).toBe("red");
		expect(queue.activeFlights[0].card.members).toEqual({ color: "uni:blue" });
		expect(queue.activeFlights[0].card.properties).toEqual({ "uni:revealed": true });
	});

	it("probe counts every dummy wild/0 creation attempt", () => {
		const queue = createCardRegistry();
		const pose = { x: 0, y: 0, z: 0, spinDeg: 0, flipDeg: 0, scale: 1, turned: true, opacity: 1 };
		enableFlushProbe();
		resetFlushProbe();
		try {
			queue.ensureEntry("back-0", pose, null);
			queue.ensureEntry("back-1", pose, null);
			queue.ensureEntry("back-0", pose, null);

			expect(flushProbeCounts()["wildZeroCreated"]).toBe(2);
		} finally {
			disableFlushProbe();
		}
	});

	it("drops one visual per beat and still lands the step callback", async () => {
		const queue = createCardRegistry();
		const onLand = vi.fn();
		vi.useFakeTimers({ toFake: ["setTimeout", "clearTimeout", "Date"] });
		enableFlushProbe();
		resetFlushProbe();
		try {
			const done = queue.enqueue(
				[
					[
						{
							op: "move",
							target: "missing-card",
							payload: { to: "discard-pile", duration: 0.01, onComplete: onLand }
						},
						{ op: "flip", target: "missing-card", payload: {} }
					]
				],
				resolverFor({ "discard-pile": [1, 0, 1] })
			);

			expect(queue.handleFor("missing-card")).toBeUndefined();
			expect(queue.activeFlights).toHaveLength(0);
			expect(flushProbeCounts()["wildZeroDrops"]).toBe(1);

			await vi.advanceTimersByTimeAsync(2000);
			await done;
			expect(onLand).toHaveBeenCalledTimes(1);
		} finally {
			vi.useRealTimers();
			disableFlushProbe();
		}
	});

	it("mounts a turned start pose with no meta as a back, not a drop", async () => {
		const queue = createCardRegistry();
		queue.register("backStep", (step, ctx) => {
			const pose = ctx.getPose(step.target, {
				x: 0,
				y: 0,
				z: 0,
				spinDeg: 0,
				flipDeg: 0,
				scale: 1,
				turned: true,
				opacity: 1
			});
			return gsap.timeline().to(pose, { x: 1, duration: 0.01 });
		});
		enableFlushProbe();
		resetFlushProbe();
		try {
			const done = queue.enqueue(
				[[{ op: "backStep", target: "back-card", payload: {} }]],
				resolverFor({})
			);

			expect(queue.handleFor("back-card")?.pose.turned).toBe(true);
			expect(queue.handleFor("back-card")?.card).toMatchObject({ type: "wild", value: "0" });
			expect(flushProbeCounts()["wildZeroCreated"]).toBe(1);
			expect(flushProbeCounts()["wildZeroDrops"]).toBeUndefined();

			queue.flushImmediately();
			await done;
		} finally {
			disableFlushProbe();
		}
	});

	it("drops a face-up seeded pose with no meta instead of creating a handle", async () => {
		const queue = createCardRegistry();
		queue.seedPose("seeded-card", {
			x: 1,
			y: 0,
			z: 2,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		});
		vi.useFakeTimers({ toFake: ["setTimeout", "clearTimeout", "Date"] });
		enableFlushProbe();
		resetFlushProbe();
		try {
			const onLand = vi.fn();
			const done = queue.enqueue(
				[
					[
						{
							op: "move",
							target: "seeded-card",
							payload: { to: "discard-pile", duration: 0.01, onComplete: onLand }
						}
					]
				],
				resolverFor({ "discard-pile": [1, 0, 1] })
			);

			expect(queue.handleFor("seeded-card")).toBeUndefined();
			expect(queue.activeFlights).toHaveLength(0);
			expect(flushProbeCounts()["wildZeroDrops"]).toBe(1);

			await vi.advanceTimersByTimeAsync(2000);
			await done;
			expect(onLand).toHaveBeenCalledTimes(1);
		} finally {
			vi.useRealTimers();
			disableFlushProbe();
		}
	});

	it("skips a face-up handle from ensureEntry(..., null), keeps a turned one", () => {
		const queue = createCardRegistry();
		const faceUp = {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: false,
			opacity: 1
		};
		const turned = { ...faceUp, turned: true };
		enableFlushProbe();
		resetFlushProbe();
		try {
			queue.ensureEntry("bare-card", faceUp, null);
			expect(queue.handleFor("bare-card")).toBeUndefined();

			queue.ensureEntry("ring-back", turned, null);
			expect(queue.handleFor("ring-back")?.card).toMatchObject({ type: "wild", value: "0" });
			expect(flushProbeCounts()["wildZeroCreated"]).toBe(1);
		} finally {
			disableFlushProbe();
		}
	});

	it("probe counts every batch dropped by the queue cap", async () => {
		const queue = createCardRegistry();
		const previousMax = storeFxBudget.queueMax;
		storeFxBudget.queueMax = 2;
		enableFlushProbe();
		resetFlushProbe();
		try {
			for (let i = 1; i <= 3; i++) {
				const id = `cap-card-${i}`;
				queue.registerCardMeta(id, { type: "red", value: String(i) });
				queue.enqueue(
					[[{ op: "move", target: id, payload: { to: "discard-pile" } }]],
					resolverFor({ "discard-pile": [1, 0, 1] })
				);
			}

			expect(flushProbeCounts()["queueDrops"]).toBe(1);

			queue.flushImmediately();
		} finally {
			storeFxBudget.queueMax = previousMax;
			disableFlushProbe();
		}
	});
});

describe("CardRegistry hand card lister", () => {
	it("lists only the seat's cards that already have a pose", () => {
		const registry = new CardRegistry();
		expect(registry.handCardIds("bob")).toEqual([]);
		registry.seedPose("ring:bob:0", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: true,
			opacity: 1
		});
		registry.setHandCardLister((username) =>
			username === "bob" ? ["ring:bob:0", "ring:bob:1"] : []
		);
		expect(registry.handCardIds("bob")).toEqual(["ring:bob:0"]);
		expect(registry.handCardIds("alice")).toEqual([]);
		registry.markInTransit("ring:bob:0", true);
		expect(registry.handCardIds("bob")).toEqual([]);
		registry.markInTransit("ring:bob:0", false);
		registry.setHandCardLister(null);
		expect(registry.handCardIds("bob")).toEqual([]);
	});

	it("holds a pose in transit and releases it", () => {
		const registry = new CardRegistry();
		registry.holdPose("ring:bob:0", true);
		expect(registry.isInTransit("ring:bob:0")).toBe(true);
		registry.holdPose("ring:bob:0", false);
		expect(registry.isInTransit("ring:bob:0")).toBe(false);
	});

	it("counts a hold so another owner's transit release cannot clear it", () => {
		const registry = new CardRegistry();
		registry.seedPose("ring:bob:0", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: true,
			opacity: 1
		});
		registry.setPoseProvider("ring:bob:0", () => [7, 0, 0]);
		registry.holdPose("ring:bob:0", true);
		registry.holdPose("ring:bob:0", true);
		registry.markInTransit("ring:bob:0", false);
		registry.applyIdlePoseIfNotInTransit("ring:bob:0");
		expect(registry.getPose("ring:bob:0")?.x).toBe(0);
		registry.holdPose("ring:bob:0", false);
		registry.applyIdlePoseIfNotInTransit("ring:bob:0");
		expect(registry.getPose("ring:bob:0")?.x).toBe(0);
		registry.holdPose("ring:bob:0", false);
		expect(registry.isInTransit("ring:bob:0")).toBe(false);
		expect(registry.getPose("ring:bob:0")?.x).toBe(7);
	});

	it("releases a hold left behind by a renderer that throws", async () => {
		const registry = createCardRegistry();
		registry.seedPose("ring:bob:0", {
			x: 0,
			y: 0,
			z: 0,
			spinDeg: 0,
			flipDeg: 0,
			scale: 1,
			turned: true,
			opacity: 1
		});
		registry.setPoseProvider("ring:bob:0", () => [9, 0, 0]);
		registry.register("probeThrow", () => {
			registry.holdPose("ring:bob:0", true);
			throw new Error("probe failure");
		});
		const error = vi.spyOn(console, "error").mockImplementation(() => {});
		await registry.enqueue([[{ op: "probeThrow", target: "screen" }]], resolverFor({}));
		expect(registry.isInTransit("ring:bob:0")).toBe(false);
		expect(registry.getPose("ring:bob:0")?.x).toBe(9);
		error.mockRestore();
	});
});
