import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import { tick } from "svelte";
import MockThrelte from "./MockThrelte.svelte";

vi.mock("@threlte/core", () => ({
	T: new Proxy(
		{},
		{
			get: () => MockThrelte
		}
	),
	useTask: vi.fn()
}));

function makeFakeTexture() {
	const texture: {
		repeat: { set: ReturnType<typeof vi.fn> };
		offset: { x: number };
		needsUpdate: boolean;
		dispose: ReturnType<typeof vi.fn>;
		clone: () => unknown;
	} = {
		repeat: { set: vi.fn() },
		offset: { x: 0 },
		needsUpdate: false,
		dispose: vi.fn(),
		clone: () => makeFakeTexture()
	};
	return texture;
}

vi.mock("$components/game/three/avatarTexture", async (importOriginal) => ({
	...(await importOriginal<typeof import("$components/game/three/avatarTexture")>()),
	loadAvatarTexture: vi.fn(() => Promise.resolve(makeFakeTexture()))
}));

function settle(): Promise<void> {
	return new Promise((resolve) => setTimeout(resolve, 0));
}

import { render, cleanup } from "@testing-library/svelte";
import PlayerSeat3D from "$components/game/three/PlayerSeat3D.svelte";
import { loadAvatarTexture } from "$components/game/three/avatarTexture";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import {
	computeHandRingSlots,
	opponentRingRadiusWorld,
	ringSlotWorldPose,
	ringRadialScale,
	RING_RADIUS_EM,
	RING_STACK_STEP
} from "$components/game/layout/handRing";
import { storeAnimation } from "$stores/animation.svelte";
import {
	disableFlushProbe,
	enableFlushProbe,
	flushProbeCounts,
	resetFlushProbe
} from "$components/game/animation/flushProbe";

describe("PlayerSeat3D CardRegistry integration", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
	});

	it("registers opponent ring slots with correct world-space pose, spin, and scale", () => {
		const registry = new CardRegistry();
		const seat = { x: 3, z: -4, rotationY: 0.6 };
		const cardScale = 0.55;
		const avatarWorld = 0.78;

		render(PlayerSeat3D, {
			props: {
				player: { username: "alice", card_count: 3, is_bot: false },
				seat,
				color: "#00ff00",
				cardScale,
				avatarWorld
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		const ringRadiusWorld = opponentRingRadiusWorld(avatarWorld, cardScale);
		const radialScale = ringRadiusWorld / RING_RADIUS_EM;
		const slots = computeHandRingSlots(3);
		const baseSpinDeg = (seat.rotationY * 180) / Math.PI + 180;

		expect(registry.activeFlights).toHaveLength(3);

		for (let i = 0; i < 3; i++) {
			const flight = registry.activeFlights.find((f) => f.id === `ring:alice:${i}`);
			expect(flight).toBeDefined();

			const expectedWorld = ringSlotWorldPose(seat, slots[i], i, radialScale, 0.02);
			expect(flight!.pose.x).toBeCloseTo(expectedWorld[0]);
			expect(flight!.pose.y).toBeCloseTo(expectedWorld[1]);
			expect(flight!.pose.z).toBeCloseTo(expectedWorld[2]);

			expect(flight!.pose.spinDeg).toBeCloseTo(baseSpinDeg + slots[i].rotateDeg);
			expect(flight!.pose.scale).toBe(cardScale);
			expect(flight!.pose.turned).toBe(true);
			expect(flight!.decoration?.dimmed).toBe(true);
		}
	});

	it("renders real faces for a hand the server sent (spectator view)", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };
		const hand = [
			{ id: 11, type: "red", value: "5" },
			{ id: 12, type: "blue", value: "skip" }
		];

		render(PlayerSeat3D, {
			props: {
				player: { username: "bot_1", card_count: 2, is_bot: true, hand },
				seat,
				color: "#00ff00"
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		expect(registry.activeFlights).toHaveLength(2);
		const first = registry.activeFlights.find((f) => f.id === "ring:bot_1:0")!;
		const second = registry.activeFlights.find((f) => f.id === "ring:bot_1:1")!;
		expect(first.pose.turned).toBe(false);
		expect(second.pose.turned).toBe(false);
		expect(first.card.value).toBe("5");
		expect(second.card.value).toBe("skip");
	});

	it("keeps the ring as backs when the server withheld the hand", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };

		render(PlayerSeat3D, {
			props: {
				player: { username: "human_1", card_count: 2, is_bot: false },
				seat,
				color: "#00ff00"
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		expect(registry.activeFlights).toHaveLength(2);
		expect(registry.activeFlights.every((f) => f.pose.turned === true)).toBe(true);
	});

	it("updates dimmed decoration when isTurn or isValidTarget is true", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };

		const { rerender } = render(PlayerSeat3D, {
			props: {
				player: { username: "alice", card_count: 2, is_bot: false },
				seat,
				color: "#00ff00",
				isTurn: false,
				isValidTarget: false
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		expect(registry.activeFlights[0].decoration?.dimmed).toBe(true);

		rerender({
			player: { username: "alice", card_count: 2, is_bot: false },
			seat,
			color: "#00ff00",
			isTurn: true,
			isValidTarget: false
		});

		expect(registry.activeFlights[0].decoration?.dimmed).toBe(false);

		rerender({
			player: { username: "alice", card_count: 2, is_bot: false },
			seat,
			color: "#00ff00",
			isTurn: false,
			isValidTarget: true
		});

		expect(registry.activeFlights[0].decoration?.dimmed).toBe(false);
	});

	it("cleans up removed slots when card count shrinks", () => {
		const registry = new CardRegistry();
		const seat = { x: 1, z: 1, rotationY: 0 };

		const { rerender } = render(PlayerSeat3D, {
			props: {
				player: { username: "bob", card_count: 4, is_bot: false },
				seat,
				color: "#0000ff"
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		expect(registry.activeFlights).toHaveLength(4);
		expect(registry.activeFlights.map((f) => f.id)).toEqual([
			"ring:bob:0",
			"ring:bob:1",
			"ring:bob:2",
			"ring:bob:3"
		]);

		rerender({
			player: { username: "bob", card_count: 2, is_bot: false },
			seat,
			color: "#0000ff"
		});

		expect(registry.activeFlights).toHaveLength(2);
		expect(registry.activeFlights.map((f) => f.id)).toEqual(["ring:bob:0", "ring:bob:1"]);
	});

	it("subtracts inFlightDrawCount and hasHoldingCard from rendered ring slots", () => {
		const registry = new CardRegistry();
		const bus = new CardBus();
		bus.addInFlightDraw("charlie", 2);

		const seat = { x: 0, z: 0, rotationY: 0 };

		const { rerender } = render(PlayerSeat3D, {
			props: {
				player: { username: "charlie", card_count: 5, is_bot: false },
				seat,
				color: "#ffff00",
				hasHoldingCard: false
			},
			context: new Map<any, any>([
				[CARD_REGISTRY_KEY, registry],
				[CARD_BUS_KEY, bus]
			])
		});

		// 5 - 2 in flight = 3
		expect(registry.activeFlights).toHaveLength(3);

		// Now add hasHoldingCard = true: 5 - 2 - 1 = 2
		rerender({
			player: { username: "charlie", card_count: 5, is_bot: false },
			seat,
			color: "#ffff00",
			hasHoldingCard: true
		});

		expect(registry.activeFlights).toHaveLength(2);
	});

	it("holds the last stable face count when in-flight draws exceed the hand", async () => {
		const registry = new CardRegistry();
		const bus = new CardBus();
		const hand = [
			{ id: 11, type: "red", value: "5" },
			{ id: 12, type: "blue", value: "7" },
			{ id: 13, type: "green", value: "1" }
		];
		enableFlushProbe();
		resetFlushProbe();
		try {
			render(PlayerSeat3D, {
				props: {
					player: { username: "grace", card_count: 3, is_bot: false, hand },
					seat: { x: 0, z: 0, rotationY: 0 },
					color: "#ffff00"
				},
				context: new Map<any, any>([
					[CARD_REGISTRY_KEY, registry],
					[CARD_BUS_KEY, bus]
				])
			});

			expect(registry.activeFlights).toHaveLength(3);
			expect(registry.activeFlights.every((flight) => !flight.pose.turned)).toBe(true);
			expect(flushProbeCounts()["ringClamps"]).toBeUndefined();

			bus.addInFlightDraw("grace", 5);
			await tick();

			expect(registry.activeFlights).toHaveLength(3);
			expect(registry.activeFlights.every((flight) => !flight.pose.turned)).toBe(true);
			expect(flushProbeCounts()["ringClamps"]).toBeGreaterThan(0);
		} finally {
			disableFlushProbe();
		}
	});

	it("releases the ring hold when the hand changes and shows a real decrease", async () => {
		const registry = new CardRegistry();
		const bus = new CardBus();
		const hand = [
			{ id: 11, type: "red", value: "5" },
			{ id: 12, type: "blue", value: "7" },
			{ id: 13, type: "green", value: "1" },
			{ id: 14, type: "yellow", value: "3" }
		];
		const seat = { x: 0, z: 0, rotationY: 0 };
		const props = {
			player: { username: "heidi", card_count: 4, is_bot: false, hand },
			seat,
			color: "#ffff00"
		};

		const { rerender } = render(PlayerSeat3D, {
			props,
			context: new Map<any, any>([
				[CARD_REGISTRY_KEY, registry],
				[CARD_BUS_KEY, bus]
			])
		});
		expect(registry.activeFlights).toHaveLength(4);

		bus.addInFlightDraw("heidi", 6);
		await tick();
		expect(registry.activeFlights).toHaveLength(4);

		rerender({
			player: { username: "heidi", card_count: 3, is_bot: false, hand: hand.slice(0, 3) },
			seat,
			color: "#ffff00"
		});
		await tick();

		expect(registry.activeFlights).toHaveLength(3);
		expect(registry.activeFlights.every((flight) => !flight.pose.turned)).toBe(true);
	});

	it("releases the hold when the draw count falls", async () => {
		const registry = new CardRegistry();
		const bus = new CardBus();
		const hand = [
			{ id: 11, type: "red", value: "5" },
			{ id: 12, type: "blue", value: "7" },
			{ id: 13, type: "green", value: "1" },
			{ id: 14, type: "yellow", value: "3" }
		];
		const seat = { x: 0, z: 0, rotationY: 0 };

		const { rerender } = render(PlayerSeat3D, {
			props: {
				player: { username: "ivan", card_count: 4, is_bot: false, hand },
				seat,
				color: "#ffff00"
			},
			context: new Map<any, any>([
				[CARD_REGISTRY_KEY, registry],
				[CARD_BUS_KEY, bus]
			])
		});
		await tick();
		expect(registry.activeFlights).toHaveLength(4);

		bus.addInFlightDraw("ivan", 6);
		await tick();
		expect(registry.activeFlights).toHaveLength(4);
		bus.removeInFlightDraw("ivan", 1);
		await tick();
		// Same hand array; only the draw count moved, which must release the hold.
		hand.pop();
		rerender({
			player: { username: "ivan", card_count: 3, is_bot: false, hand },
			seat,
			color: "#ffff00"
		});
		await tick();

		expect(registry.activeFlights).toHaveLength(3);
	});

	it("releases the ring hold after a short timeout", async () => {
		vi.useFakeTimers();
		const registry = new CardRegistry();
		const bus = new CardBus();
		const hand = [
			{ id: 11, type: "red", value: "5" },
			{ id: 12, type: "blue", value: "7" },
			{ id: 13, type: "green", value: "1" },
			{ id: 14, type: "yellow", value: "3" }
		];
		const seat = { x: 0, z: 0, rotationY: 0 };
		try {
			const { rerender } = render(PlayerSeat3D, {
				props: {
					player: { username: "judy", card_count: 4, is_bot: false, hand },
					seat,
					color: "#ffff00"
				},
				context: new Map<any, any>([
					[CARD_REGISTRY_KEY, registry],
					[CARD_BUS_KEY, bus]
				])
			});
			await tick();
			expect(registry.activeFlights).toHaveLength(4);

			bus.addInFlightDraw("judy", 6);
			await tick();
			expect(registry.activeFlights).toHaveLength(4);

			// Same hand reference: only the timeout can release the stale count.
			hand.pop();
			rerender({
				player: { username: "judy", card_count: 3, is_bot: false, hand },
				seat,
				color: "#ffff00"
			});
			await tick();
			expect(registry.activeFlights).toHaveLength(4);

			await vi.advanceTimersByTimeAsync(2000);
			await tick();
			expect(registry.activeFlights).toHaveLength(0);

			// No new hold: a second wait must not put faces back.
			await vi.advanceTimersByTimeAsync(2000);
			await tick();
			expect(registry.activeFlights).toHaveLength(0);
		} finally {
			vi.useRealTimers();
		}
	});

	it("skips the hold for a hidden hand and keys it to the player", async () => {
		const registry = new CardRegistry();
		const bus = new CardBus();
		const hand = [
			{ id: 11, type: "red", value: "5" },
			{ id: 12, type: "blue", value: "7" },
			{ id: 13, type: "green", value: "1" },
			{ id: 14, type: "yellow", value: "3" }
		];
		const seat = { x: 0, z: 0, rotationY: 0 };

		const { rerender } = render(PlayerSeat3D, {
			props: { player: { username: "ken", card_count: 2, is_bot: false }, seat, color: "#ffff00" },
			context: new Map<any, any>([
				[CARD_REGISTRY_KEY, registry],
				[CARD_BUS_KEY, bus]
			])
		});
		await tick();
		expect(registry.activeFlights).toHaveLength(2);

		bus.addInFlightDraw("ken", 6);
		await tick();
		expect(registry.activeFlights).toHaveLength(0);

		rerender({
			player: { username: "liam", card_count: 2, is_bot: true, hand },
			seat,
			color: "#ffff00"
		});
		await tick();
		expect(registry.activeFlights).toHaveLength(4);
	});

	it("cleans up all registered entries when component is unmounted", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };

		render(PlayerSeat3D, {
			props: {
				player: { username: "dave", card_count: 3, is_bot: false },
				seat,
				color: "#ff00ff"
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		expect(registry.activeFlights).toHaveLength(3);

		cleanup();

		expect(registry.activeFlights).toHaveLength(0);
	});

	it("provides pose provider that recomputes slot world pose", () => {
		const registry = new CardRegistry();
		const seat = { x: 2, z: 4, rotationY: 0 };

		render(PlayerSeat3D, {
			props: {
				player: { username: "eve", card_count: 1, is_bot: false },
				seat,
				color: "#00ffff"
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		const flight = registry.activeFlights.find((f) => f.id === "ring:eve:0")!;
		expect(flight).toBeDefined();

		// Manually move pose away
		flight.pose.x = 999;
		flight.pose.y = 888;
		flight.pose.z = 777;

		// applyIdlePoseIfNotInTransit should restore via registered pose provider
		registry.applyIdlePoseIfNotInTransit("ring:eve:0");

		expect(flight.pose.x).not.toBe(999);
		expect(flight.pose.x).toBeCloseTo(2);
	});

	it("releases its ring cards from transit when the morph ends", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };
		const player = { username: "alice", card_count: 2, is_bot: false };
		const morph = {
			username: "alice",
			poses: [
				[9, 0, 9],
				[8, 0, 8]
			] as [number, number, number][],
			open: false
		};

		const { rerender } = render(PlayerSeat3D, {
			props: { player, seat, color: "#00ff00", ringMorph: morph, inheritProgress: 0 },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		expect(registry.isInTransit("ring:alice:0")).toBe(true);
		expect(registry.isInTransit("ring:alice:1")).toBe(true);

		// Animation off so the post-release idle re-sync clears the flag
		// synchronously rather than handing off to a displacement tween.
		const wasEnabled = storeAnimation.enabled;
		storeAnimation.enabled = false;
		rerender({ player, seat, color: "#00ff00", ringMorph: null, inheritProgress: 1 });
		storeAnimation.enabled = wasEnabled;

		expect(registry.isInTransit("ring:alice:0")).toBe(false);
		expect(registry.isInTransit("ring:alice:1")).toBe(false);
	});

	it("blends face → back and row spin → ring spin across the outgoing morph", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };
		const player = { username: "alice", card_count: 2, is_bot: false };
		const morph = {
			username: "alice",
			poses: [
				[9, 0, 9],
				[8, 0, 8]
			] as [number, number, number][],
			open: false
		};
		const slots = computeHandRingSlots(2);
		const baseSpinDeg = (seat.rotationY * 180) / Math.PI + 180;

		const { rerender } = render(PlayerSeat3D, {
			props: { player, seat, color: "#00ff00", ringMorph: morph, inheritProgress: 0 },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		// At the source it still reads as the hand-row card: face-up, row spin.
		expect(registry.getPose("ring:alice:0")!.flipDeg).toBeCloseTo(0);
		expect(registry.getPose("ring:alice:0")!.turned).toBe(false);
		expect(registry.getPose("ring:alice:0")!.spinDeg).toBeCloseTo(0);

		rerender({ player, seat, color: "#00ff00", ringMorph: morph, inheritProgress: 1 });

		// At the target it has turned fully onto its back and taken the ring
		// slot's own in-plane orientation.
		expect(registry.getPose("ring:alice:0")!.flipDeg).toBeCloseTo(180);
		expect(registry.getPose("ring:alice:0")!.turned).toBe(false);
		expect(registry.getPose("ring:alice:0")!.spinDeg).toBeCloseTo(baseSpinDeg + slots[0].rotateDeg);
	});

	it("registers no ring cards and retires existing ones when ringCardsHidden", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };
		const player = { username: "frank", card_count: 3, is_bot: false };

		const { rerender } = render(PlayerSeat3D, {
			props: { player, seat, color: "#ffffff" },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});
		expect(registry.activeFlights).toHaveLength(3);

		rerender({ player, seat, color: "#ffffff", ringCardsHidden: true });
		expect(registry.activeFlights).toHaveLength(0);

		rerender({ player, seat, color: "#ffffff", ringCardsHidden: false });
		expect(registry.activeFlights).toHaveLength(3);
	});

	it("retires the ring key the played card left behind", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };
		const hand = [{ id: 41, type: "blue", value: "4" }] as never;
		const player = { username: "hank", card_count: 1, is_bot: false, hand };

		const { rerender } = render(PlayerSeat3D, {
			props: { player: { ...player }, seat, color: "#ffffff" },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});
		expect(registry.activeFlights.map((h) => h.id)).toContain("ring:hank:0");

		// The real card has reached the discard pile, so the seat's count drops
		// and its hand no longer names it: the synthetic slot leaves with it.
		rerender({
			player: { username: "hank", card_count: 0, is_bot: false, hand: [] },
			seat,
			color: "#ffffff"
		});
		expect(registry.activeFlights.map((h) => h.id)).not.toContain("ring:hank:0");
	});

	it("keeps its displacement tween while the tween moves a ring card", async () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0.5 };
		const player = { username: "gina", card_count: 1, is_bot: false };
		const cardScale = 0.55;
		const slots = computeHandRingSlots(1);

		const { rerender } = render(PlayerSeat3D, {
			props: { player, seat, color: "#00ff00", cardScale, avatarWorld: 0.78 },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});
		await tick();
		await tick();

		rerender({ player, seat, color: "#00ff00", cardScale, avatarWorld: 0.95 });
		await tick();
		await tick();

		const pose = registry.getPose("ring:gina:0")!;
		const moving = gsap.getTweensOf(pose)[0];
		expect(moving).toBeDefined();
		const wider = ringSlotWorldPose(
			seat,
			slots[0],
			0,
			ringRadialScale(0.95, cardScale),
			RING_STACK_STEP
		);
		expect(moving.vars.x).toBeCloseTo(wider[0]);
		expect(moving.vars.z).toBeCloseTo(wider[2]);

		// A tween writes straight to the pose every frame; the layout must not
		// read that as a layout change and restart the ride.
		pose.z = pose.z - 0.05;
		await tick();
		expect(gsap.getTweensOf(pose)[0]).toBe(moving);

		// A second reactive change still re-corrects from wherever the ride is.
		rerender({ player, seat, color: "#00ff00", cardScale, avatarWorld: 1.1 });
		await tick();
		await tick();
		const next = gsap.getTweensOf(pose)[0];
		expect(next).not.toBe(moving);
		expect(next.vars.z).toBeCloseTo(
			ringSlotWorldPose(seat, slots[0], 0, ringRadialScale(1.1, cardScale), RING_STACK_STEP)[2]
		);
	});

	it("disposes the previous texture when the loadout changes", async () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };
		const base = { username: "alice", card_count: 1, is_bot: false };

		const { rerender } = render(PlayerSeat3D, {
			props: {
				player: { ...base, loadout: { shape: "uni:round", skin: "basic:red", slots: {} } },
				seat,
				color: "#00ff00"
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		await settle();
		const first = await vi.mocked(loadAvatarTexture).mock.results[0].value;

		await rerender({
			player: { ...base, loadout: { shape: "uni:round", skin: "basic:blue", slots: {} } },
			seat,
			color: "#00ff00"
		});
		await settle();

		expect(first.dispose).toHaveBeenCalledTimes(1);
	});

	it.each([
		["bot", { username: "bot_1", card_count: 3, is_bot: true }],
		[
			"human",
			{
				username: "alice",
				card_count: 3,
				is_bot: false,
				loadout: { shape: "uni:round", skin: "basic:red", slots: {} }
			}
		]
	])("loads the %s strip once across fresh-but-equal snapshots", async (_label, base) => {
		vi.mocked(loadAvatarTexture).mockClear();
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };

		const { rerender } = render(PlayerSeat3D, {
			props: { player: structuredClone(base), seat, color: "#00ff00" },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});
		await settle();

		// Every game-state snapshot hands the seat a brand-new player object.
		for (let turn = 0; turn < 8; turn++) {
			await rerender({
				player: { ...structuredClone(base), card_count: 3 + turn },
				seat,
				color: "#00ff00"
			});
			await settle();
		}

		expect(loadAvatarTexture).toHaveBeenCalledTimes(1);
	});

	it("renders avatar and name label as scene objects with no DOM overlay", () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0 };

		const { container } = render(PlayerSeat3D, {
			props: {
				player: { username: "star_player", card_count: 2, is_bot: false },
				seat,
				color: "#00ffcc",
				isTurn: true
			},
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});

		// The old implementation emitted an HTML overlay (<button>, <svg>,
		// <textPath>) that fell outside WebGL render order. The native-sprite
		// version must emit none of it.
		expect(container.querySelector(".avatar-box")).toBeNull();
		expect(container.querySelector(".seat-arc-container")).toBeNull();
		expect(container.querySelector(".seat-arc-text")).toBeNull();
		expect(container.querySelector("svg")).toBeNull();
		expect(container.querySelector("textPath")).toBeNull();
	});
});
