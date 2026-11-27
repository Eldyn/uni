import { describe, it, expect, vi, afterEach } from "vitest";
import { createMatchEventBeatController } from "$components/game/animation/matchEventController.svelte";
import type { MatchEventBeat } from "$components/game/animation/baseBeats.svelte";
import type { CardBus } from "$components/game/card-bus.svelte";
import { storeGame } from "$stores/game.svelte";
import { promptDrawGate, PROMPT_DRAW_GRACE_PER_CARD_MS } from "$stores/promptDrawGate.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeAudio } from "$stores/audio.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storeTurnCue } from "$stores/turnCue.svelte";
import { storeDirectionRing } from "$stores/directionRing.svelte";
import { storeTurnSkip } from "$stores/turnSkip.svelte";
import { storeMatchIntro } from "$stores/matchIntro.svelte";
import { storeTableSpin } from "$stores/tableSpin.svelte";
import { storeMatRipple } from "$components/game/three/ripple/matRipple.svelte";
import type { BoardPlacement } from "$components/game/layout/boardPlacement";
import { drawPileTopPose } from "$components/game/layout/drawPile";
import { DRAW_HOVER_LIFT } from "$components/game/animation/baseBeats.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { storePresentation } from "$stores/presentation.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { ZERO_CAMERA_OFFSET } from "$components/game/layout/cameraRig";
import type { AnimationBeat } from "$components/game/animation/types";

const originalReducedMotion = storeWebglCapability.reducedMotion;
const originalAnimationEnabled = storeAnimation.enabled;
const originalQuality = storePresentation.quality;
const originalCameraImpulses = storeRenderSettings.cameraImpulses;
const originalMaxCameraImpulses = storeFxBudget.maxCameraImpulses;

const placement: BoardPlacement = {
	mat: {
		size: [10, 6],
		offsetX: 0,
		offsetZ: 0,
		quarterTurn: false,
		bounds: { left: -5, right: 5, far: -3, near: 3 }
	},
	handScale: 1,
	centerScale: 1,
	discardX: 0,
	discardZ: 0,
	localSeatZ: 5,
	localAvatarZ: 6,
	drawPileX: -3,
	drawPileZ: 5,
	drawPileScale: 1,
	drawPileBesideHand: true
};

/** Minimal fake bus recording the calls the play path makes. */
function fakeBus() {
	return {
		discardHistory: [] as never[],
		localHandSnapshot: { orderIds: [] as number[], scrollEm: 0, maxHalfSpanEm: 10 },
		previousLocalHandSnapshot: null as null | {
			orderIds: number[];
			scrollEm: number;
			maxHalfSpanEm: number;
		},
		activeType: "white",
		setActiveType: vi.fn(),
		setDiscardTop: vi.fn(),
		addInFlightPlay: vi.fn(),
		removeInFlightPlay: vi.fn(),
		addInFlightDraw: vi.fn(),
		removeInFlightDraw: vi.fn(),
		addPendingLocalDraw: vi.fn(),
		removePendingLocalDraw: vi.fn(),
		pendingLocalDrawIds: new Set<number>(),
		pendingLocalPlayDrawnId: null,
		setPendingLocalPlayDrawnId: vi.fn(),
		setHoldingOpponents: vi.fn(),
		retainTopDiscard: vi.fn()
	} as unknown as CardBus;
}

/** Discard-history fixture — only the ids/type/value matter to the reshuffle path. */
function discardHistory(ids: number[]) {
	return ids.map((id, i) => ({
		card: { id, type: "red", value: String(id) },
		seq: i + 1,
		jitter: [0, 0] as [number, number],
		rotationDeg: 0
	}));
}

/** Minimal fake registry recording the seeding + enqueue calls the play path makes. */
function fakeRegistry() {
	return {
		clearDecoration: vi.fn(),
		setDecoration: vi.fn(),
		seedPose: vi.fn(),
		registerCardMeta: vi.fn(),
		setPoseProvider: vi.fn(),
		isInTransit: vi.fn(() => false),
		removeEntry: vi.fn(),
		flushImmediately: vi.fn(),
		releaseLanded: vi.fn(),
		setHandCardLister: vi.fn(),
		getPose: vi.fn(() => undefined),
		enqueue: vi.fn().mockResolvedValue(undefined)
	} as unknown as import("$components/game/animation/cardRegistry.svelte").CardRegistry;
}

function baseState() {
	return {
		active_type: "red",
		current_turn: "me",
		play_direction: 1,
		top_card: { id: 2, type: "red", value: "7" },
		players: [
			{ username: "me", card_count: 4, is_bot: false, hand: [] },
			{ username: "bob", card_count: 3, is_bot: false, hand: [] }
		],
		pending_draws: 0,
		draw_pile_size: 10
	} as never;
}

/** Post-draw state: "me" holds [2,5,7,9] and the draw pile already shrank to 8
 *  (so the pre-draw pile the flight seeds from was 10). */
function localDrawState() {
	return {
		...baseState(),
		current_turn: "me",
		draw_pile_size: 8,
		players: [
			{
				username: "me",
				card_count: 4,
				is_bot: false,
				hand: [
					{ id: 2, type: "red", value: "7" },
					{ id: 5, type: "blue", value: "1" },
					{ id: 7, type: "green", value: "3" },
					{ id: 9, type: "yellow", value: "5" }
				]
			},
			{ username: "bob", card_count: 3, is_bot: false, hand: [] }
		]
	} as never;
}

/** Snapshot of the owner's held voluntary draw: "me" parks card 5. `hand` is
 *  empty in the transient case where the snapshot's hand has not caught up. */
function heldState(hand: { id: number; type: string; value: string }[] = [], drawPileSize = 9) {
	return {
		...baseState(),
		current_turn: "me",
		draw_pile_size: drawPileSize,
		pendingPlayDrawn: { player: "me", card: 5 },
		players: [
			{ username: "me", card_count: hand.length, is_bot: false, hand },
			{ username: "bob", card_count: 3, is_bot: false, hand: [] }
		]
	} as never;
}

/** Post-draw state for an opponent draw: bob holds one more card than the
 *  pre-draw count of 3, and the draw pile has already shrunk by `count`. */
function opponentDrawState(count: number, currentTurn = "bob") {
	return {
		...baseState(),
		current_turn: currentTurn,
		draw_pile_size: 10 - count,
		players: [
			{ username: "me", card_count: 4, is_bot: false, hand: [] },
			{ username: "bob", card_count: 3 + count, is_bot: false, hand: [] }
		]
	} as never;
}

function harness(
	overrides: Parameters<typeof createMatchEventBeatController>[0] extends infer D
		? Partial<D>
		: never = {}
) {
	let handler: ((beat: MatchEventBeat) => void) | null = null;
	const bus = fakeBus();
	const cardRegistry = fakeRegistry();
	const controller = createMatchEventBeatController({
		bus,
		cardRegistry,
		getPlacement: () => placement,
		getOpponentSeatAnchor: () => [0, 0, 0],
		subscribeBeats: (cb) => {
			handler = cb;
			return () => {
				handler = null;
			};
		},
		...overrides
	});
	return {
		bus,
		cardRegistry,
		controller,
		fire: (beat: MatchEventBeat) => handler!(beat),
		isSubscribed: () => handler !== null
	};
}

describe("createMatchEventBeatController", () => {
	afterEach(() => {
		storeGame.state = null;
		storeAuth.username = "";
		storeMatchIntro.end();
		storeCameraImpulse.clear();
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
		storeRenderSettings.cameraImpulses = originalCameraImpulses;
		storeFxBudget.maxCameraImpulses = originalMaxCameraImpulses;
		promptDrawGate.releaseAll();
		vi.restoreAllMocks();
	});

	it("subscribes for beats and dispose unsubscribes", () => {
		const h = harness();
		expect(h.isSubscribed()).toBe(true);
		h.controller.dispose();
		expect(h.isSubscribed()).toBe(false);
	});

	it("maps a seat to POV ids or opponent ring ids and clears its lister", () => {
		storeAuth.username = "me";
		const base = baseState() as unknown as { players: unknown[] };
		storeGame.state = {
			...base,
			players: [
				{
					username: "me",
					card_count: 2,
					is_bot: false,
					hand: [
						{ id: 11, type: "red", value: "3" },
						{ id: 12, type: "blue", value: "4" }
					]
				},
				{ username: "bob", card_count: 2, is_bot: false, hand: [] }
			]
		} as never;
		const h = harness();
		const lister = vi.mocked(h.cardRegistry.setHandCardLister).mock.calls[0][0];
		expect(lister?.("me")).toEqual(["11", "12"]);
		expect(lister?.("bob")).toEqual(["ring:bob:0", "ring:bob:1"]);
		expect(lister?.("ghost")).toEqual([]);
		h.controller.dispose();
		expect(h.cardRegistry.setHandCardLister).toHaveBeenLastCalledWith(null);
	});

	it("releases the gate when a local draw queue drains", async () => {
		storeAuth.username = "me";
		storeGame.state = localDrawState();
		promptDrawGate.hold(11);
		const h = harness();

		h.fire({
			seq: 11,
			kind: "draw",
			player: "me",
			count: 2,
			sourcePile: "draw_pile",
			cardIds: [5, 7],
			handSizeAfter: 4,
			fromDebt: false
		});
		await Promise.resolve();

		expect(promptDrawGate.hasBefore(11)).toBe(false);
	});

	it("rearms the gate cap when a local draw beat starts", () => {
		storeAuth.username = "me";
		storeGame.state = localDrawState();
		promptDrawGate.hold(16);
		const rearm = vi.spyOn(promptDrawGate, "rearm");
		const h = harness();

		h.fire({
			seq: 16,
			kind: "draw",
			player: "me",
			count: 3,
			sourcePile: "draw_pile",
			cardIds: [5, 7, 9],
			handSizeAfter: 4,
			fromDebt: false
		});

		expect(rearm).toHaveBeenCalledWith(16, 3 * PROMPT_DRAW_GRACE_PER_CARD_MS);
	});

	it("releases the gate for an opponent draw", () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(2);
		promptDrawGate.hold(12);
		const h = harness();

		h.fire({
			seq: 12,
			kind: "draw",
			player: "bob",
			count: 2,
			sourcePile: "draw_pile",
			cardIds: [],
			handSizeAfter: 5,
			fromDebt: false
		});

		expect(promptDrawGate.hasBefore(12)).toBe(false);
	});

	it("releases the gate when the queue is abandoned", () => {
		let abandon: (() => void) | undefined;
		const registry = {
			...fakeRegistry(),
			onQueueAbandoned: (cb: () => void) => {
				abandon = cb;
				return () => {};
			}
		} as unknown as ReturnType<typeof fakeRegistry>;
		promptDrawGate.hold(13);
		harness({ cardRegistry: registry });

		abandon?.();

		expect(promptDrawGate.hasBefore(13)).toBe(false);
	});

	it("releases the gate on dispose and on a settled board", () => {
		const first = harness();
		promptDrawGate.hold(14);
		first.controller.dispose();
		expect(promptDrawGate.hasBefore(14)).toBe(false);

		const second = harness();
		promptDrawGate.hold(15);
		second.controller.settleBoardAnimations(1);
		expect(promptDrawGate.hasBefore(15)).toBe(false);
	});

	it("syncState mirrors active_type onto the bus", () => {
		storeGame.state = baseState();
		const h = harness();
		h.controller.syncState();
		expect(h.bus.setActiveType).toHaveBeenCalledWith("red");
	});

	it("syncState seeds the initial discard top when nothing is seeded yet", () => {
		storeGame.state = baseState();
		const h = harness();
		h.controller.syncState();
		expect(h.bus.setDiscardTop).toHaveBeenCalledTimes(1);
	});

	it("syncState leaves a live discard history untouched", () => {
		storeGame.state = baseState();
		const h = harness();
		(h.bus as { discardHistory: unknown[] }).discardHistory = discardHistory([9]);
		h.controller.syncState();
		expect(h.bus.setDiscardTop).not.toHaveBeenCalled();
	});

	it("defers the initial discard seed while the match intro is active", () => {
		storeGame.state = baseState();
		storeMatchIntro.active = true;
		const h = harness();

		h.controller.syncState();
		expect(h.bus.setDiscardTop).not.toHaveBeenCalled();

		storeMatchIntro.end();
		h.controller.syncState();
		expect(h.bus.setDiscardTop).toHaveBeenCalledTimes(1);
	});

	it("syncState is a no-op when no state is hydrated", () => {
		const h = harness();
		h.controller.syncState();
		expect(h.bus.setActiveType).not.toHaveBeenCalled();
	});

	it("restores the held draw pose from a snapshot alone (reconnect)", () => {
		storeAuth.username = "me";
		storeGame.state = heldState([{ id: 5, type: "red", value: "5" }]);
		const h = harness();

		h.controller.syncState();

		expect(h.bus.setPendingLocalPlayDrawnId).toHaveBeenCalledWith(5);
		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith("5", expect.any(Object));
		expect(h.cardRegistry.setPoseProvider).toHaveBeenCalledWith("5", expect.any(Function));
	});

	it("parks the held draw one above the remaining pile", () => {
		storeAuth.username = "me";
		storeGame.state = heldState([{ id: 5, type: "red", value: "5" }], 9);
		const h = harness();

		h.controller.syncState();

		const [ex, ey, ez] = drawPileTopPose(placement, 10, storeRenderSettings.drawPileThickness, 0);
		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
			"5",
			expect.objectContaining({ x: ex, y: ey + DRAW_HOVER_LIFT, z: ez })
		);
	});

	it("retries parking after a transient snapshot that lacks the card", () => {
		storeAuth.username = "me";
		storeGame.state = heldState([]);
		const h = harness();

		h.controller.syncState();
		expect(h.cardRegistry.seedPose).not.toHaveBeenCalled();

		storeGame.state = heldState([{ id: 5, type: "red", value: "5" }]);
		h.controller.syncState();
		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith("5", expect.any(Object));
	});

	it("ignores a draw of zero cards for the sound", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		for (const player of ["me", "bob"]) {
			h.fire({
				seq: 4,
				kind: "draw",
				player,
				count: 0,
				sourcePile: "draw_pile",
				cardIds: [],
				handSizeAfter: 3,
				fromDebt: false
			});
		}
		await new Promise((resolve) => setTimeout(resolve, 0));

		expect(h.cardRegistry.enqueue).not.toHaveBeenCalled();
	});

	describe("retired core board cues", () => {
		/** Runs every landing callback the queued draw beats carry, standing in
		 *  for the real registry timeline that fires them one card at a time. */
		function landDrawCards(h: ReturnType<typeof harness>, callIndex: number): void {
			const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[
				callIndex
			] as [AnimationBeat[]];
			for (const step of beats[0]!) {
				(step.payload as { onComplete?: () => void } | undefined)?.onComplete?.();
			}
		}

		it("leaves the opponent play cue to the presentation bindings", () => {
			storeAuth.username = "me";
			storeGame.state = { ...baseState(), current_turn: "bob" } as never;
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

			h.fire({ seq: 2, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 1 });

			expect(playSfx.mock.calls.some(([id]) => id === "sfx.action.play-card")).toBe(false);
			playSfx.mockRestore();
		});

		it("leaves the per-card draw cue to the presentation bindings", () => {
			storeAuth.username = "me";
			storeGame.state = localDrawState();
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

			h.fire({
				seq: 20,
				kind: "draw",
				player: "me",
				count: 2,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: [7, 9]
			});
			landDrawCards(h, 0);

			storeGame.state = opponentDrawState(2, "bob");
			h.fire({
				seq: 21,
				kind: "draw",
				player: "bob",
				count: 2,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: []
			});
			landDrawCards(h, 1);

			// The owner-only identity case: no card ids at all.
			storeGame.state = localDrawState();
			h.fire({
				seq: 22,
				kind: "draw",
				player: "me",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: []
			});

			expect(playSfx.mock.calls.some(([id]) => id === "sfx.action.draw-card")).toBe(false);
			playSfx.mockRestore();
		});

		it("leaves the reverse cue to the presentation bindings", async () => {
			storeAuth.username = "me";
			storeGame.state = baseState();
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

			h.fire({ seq: 40, kind: "direction", direction: -1 });
			h.fire({
				seq: 41,
				kind: "turn",
				from: "me",
				to: "bob",
				direction: -1,
				deadlineMs: 1,
				skipped: []
			});
			await new Promise((resolve) => setTimeout(resolve, 0));

			expect(playSfx.mock.calls.some(([id]) => id === "sfx.table.reverse")).toBe(false);
			playSfx.mockRestore();
		});

		it("leaves the mat-colour cue to the presentation bindings", () => {
			storeAuth.username = "me";
			storeGame.state = {
				...baseState(),
				top_card: { id: 3, type: "white", value: "wild" },
				active_type: "white"
			} as never;
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});
			const startRipple = vi.spyOn(storeMatRipple, "startMatRipple").mockImplementation(() => {});

			h.fire({ seq: 1, kind: "play", player: "me", cardId: 3, auto: false });
			h.fire({ seq: 2, kind: "active_color", color: "green", previousColor: "white" });

			storeGame.state = {
				...baseState(),
				top_card: { id: 3, type: "white", value: "wild" },
				active_type: "green"
			} as never;
			h.controller.syncState();

			expect(startRipple).toHaveBeenCalledTimes(1);
			expect(playSfx.mock.calls.some(([id]) => id === "sfx.table.mat-color")).toBe(false);
			startRipple.mockRestore();
			playSfx.mockRestore();
		});
	});

	it("resolves an anchor in the board's local frame, whatever the yaw source says", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		h.fire({ seq: 1, kind: "play", player: "me", cardId: 2, auto: false });
		const [, resolveAnchor] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
			.calls[0] as [AnimationBeat[], (name: string) => [number, number, number]];

		storeTableSpin.boardRotationY = 0.5;
		const withYaw = resolveAnchor("discard-pile");
		storeTableSpin.boardRotationY = 0;
		const upright = resolveAnchor("discard-pile");
		expect(withYaw).toEqual(upright);
	});

	it("enqueues a single move beat for the local player's own play", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		h.fire({ seq: 1, kind: "play", player: "me", cardId: 2, auto: false });

		expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(1);
		const [beats, resolveAnchor] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
			.calls[0] as [AnimationBeat[], (name: string) => [number, number, number]];
		expect(beats).toHaveLength(2);
		expect(beats[0]!.map((s) => s.op)).toEqual(["move"]);
		expect(beats[0]![0]!.payload?.to).toBe("discard-pile");
		expect(beats[1]!.map((s) => s.op)).toEqual(["shake"]);
		expect(typeof resolveAnchor("discard-pile")).toBe("object");
	});

	it("enqueues move+flip for an opponent's play", () => {
		storeAuth.username = "me";
		storeGame.state = { ...baseState(), current_turn: "bob" } as never;
		const h = harness();

		h.fire({ seq: 2, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 1 });

		const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
			AnimationBeat[]
		];
		expect(beats[0]!.map((s) => s.op)).toEqual(["move", "flip"]);
		const flip = beats[0]!.find((s) => s.op === "flip")!;
		expect(flip.payload?.turned).toBe(false);
		expect(flip.payload?.axis).toBe("y");
		expect(h.bus.addInFlightPlay).toHaveBeenCalledWith("bob");
	});

	it("seeds the opponent source slot from fromZoneOrdinal via getOpponentCardPose", () => {
		storeAuth.username = "me";
		storeGame.state = { ...baseState(), current_turn: "bob" } as never;
		const getOpponentCardPose = vi.fn(() => ({
			position: [1, 2, 3] as [number, number, number],
			spinDeg: 42
		}));
		const h = harness({ getOpponentCardPose });

		h.fire({ seq: 3, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 2 });

		// bob's post-play card_count is 3, so the pre-play hand had 4 cards —
		// from_zone_ordinal indexes into that PRE-play hand.
		expect(getOpponentCardPose).toHaveBeenCalledWith("bob", 4, 2);
		const [, pose] = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls[0] as [
			string,
			{ x: number; y: number; z: number; spinDeg: number }
		];
		expect([pose.x, pose.y, pose.z]).toEqual([1, 2, 3]);
		expect(pose.spinDeg).toBe(42);
	});

	it("sizes the opponent arc from the pre-play count for the last-slot case", () => {
		storeAuth.username = "me";
		storeGame.state = { ...baseState(), current_turn: "bob" } as never;
		const getOpponentCardPose = vi.fn(() => ({
			position: [0, 0, 0] as [number, number, number],
			spinDeg: 0
		}));
		const h = harness({ getOpponentCardPose });

		// Ordinal 3 only exists in the pre-play hand of 4, not the post-play 3.
		h.fire({ seq: 11, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 3 });

		expect(getOpponentCardPose).toHaveBeenCalledWith("bob", 4, 3);
	});

	it("falls back to the seat anchor when no fromZoneOrdinal is present", () => {
		storeAuth.username = "me";
		storeGame.state = { ...baseState(), current_turn: "bob" } as never;
		const getOpponentSeatAnchor = vi.fn(() => [7, 8, 9] as [number, number, number]);
		const h = harness({ getOpponentSeatAnchor });

		h.fire({ seq: 4, kind: "play", player: "bob", cardId: 2, auto: false });

		const [, pose] = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls[0] as [
			string,
			{ x: number; y: number; z: number }
		];
		expect([pose.x, pose.y, pose.z]).toEqual([7, 8, 9]);
	});

	it("ignores a play whose card id does not match the snapshot's top card", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		h.fire({ seq: 5, kind: "play", player: "me", cardId: 99, auto: false });

		expect(h.cardRegistry.enqueue).not.toHaveBeenCalled();
		expect(h.cardRegistry.seedPose).not.toHaveBeenCalled();
	});

	it("seeds the local hand slot for the local player's own play", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();
		(
			h.bus as {
				localHandSnapshot: { orderIds: number[]; scrollEm: number; maxHalfSpanEm: number };
			}
		).localHandSnapshot = { orderIds: [2, 5], scrollEm: 0, maxHalfSpanEm: 10 };

		h.fire({ seq: 6, kind: "play", player: "me", cardId: 2, auto: false });

		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
			"2",
			expect.objectContaining({ scale: 1 })
		);
	});

	it("enqueues staggered flip+move beats and seeds each id for a local draw", () => {
		storeAuth.username = "me";
		storeGame.state = localDrawState();
		const h = harness();

		h.fire({
			seq: 20,
			kind: "draw",
			player: "me",
			count: 2,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: [7, 9]
		});

		expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(1);
		const [beats, resolveAnchor] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
			.calls[0] as [AnimationBeat[], (name: string) => [number, number, number]];
		expect(beats).toHaveLength(1);
		const steps = beats[0]!;
		expect(steps.map((s) => s.op)).toEqual(["flip", "move", "flip", "move"]);
		expect(steps[0]!.target).toBe("7");
		expect(steps[0]!.payload?.turned).toBe(false);
		expect(steps[1]!.target).toBe("7");
		expect(steps[1]!.payload?.to).toBe("local-draw-slot:7");
		expect(steps[3]!.target).toBe("9");
		expect(steps[3]!.payload?.to).toBe("local-draw-slot:9");

		// Each new id is seeded face-down at the draw pile and registered.
		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
			"7",
			expect.objectContaining({ turned: true, flipDeg: 0 })
		);
		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
			"9",
			expect.objectContaining({ turned: true, flipDeg: 0 })
		);
		expect(h.cardRegistry.registerCardMeta).toHaveBeenCalledWith("7", {
			type: "green",
			value: "3"
		});
		expect(h.cardRegistry.registerCardMeta).toHaveBeenCalledWith("9", {
			type: "yellow",
			value: "5"
		});

		// Both cards are hidden from LocalHand3D by pendingLocalDrawIds.
		expect(h.bus.addPendingLocalDraw).toHaveBeenCalledWith(7);
		expect(h.bus.addPendingLocalDraw).toHaveBeenCalledWith(9);

		// A per-card slot anchor exists for every slot key, and the shared
		// resolver returns a world-space tuple for each.
		expect(resolveAnchor("local-draw-slot:7")).toHaveLength(3);
		expect(resolveAnchor("local-draw-slot:9")).toHaveLength(3);

		// It is the local player's turn, so the flight is not dimmed.
		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith("7", { dimmed: false });
		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith("9", { dimmed: false });
	});

	describe("a card played right after its own draw (force play)", () => {
		/** "me" drew card 7 and played it at once: it is the top card, not in the hand. */
		function forcedPlayState() {
			return {
				...baseState(),
				current_turn: "bob",
				draw_pile_size: 8,
				top_card: { id: 7, type: "green", value: "3" },
				players: [
					{
						username: "me",
						card_count: 1,
						is_bot: false,
						hand: [{ id: 5, type: "blue", value: "1" }]
					},
					{ username: "bob", card_count: 3, is_bot: false, hand: [] }
				]
			} as never;
		}

		it("draws the card first and starts its play flight only when the draw has landed", () => {
			storeAuth.username = "me";
			storeGame.state = forcedPlayState();
			const h = harness();

			h.fire({
				seq: 30,
				kind: "draw",
				player: "me",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 2,
				fromDebt: false,
				cardIds: [7]
			});
			const seedsAfterDraw = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls
				.length;
			expect(seedsAfterDraw).toBe(1);
			expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
				"7",
				expect.objectContaining({ turned: true })
			);

			h.fire({ seq: 31, kind: "play", player: "me", cardId: 7, auto: false });

			// The play is queued behind the draw and must not touch the pose yet.
			expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(2);
			expect((h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls).toHaveLength(
				seedsAfterDraw
			);
			const beforePlay = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[1]![2] as
				(() => void) | undefined;
			expect(typeof beforePlay).toBe("function");

			// The draw landed in a hand slot: the play flies on from there.
			(h.cardRegistry.getPose as ReturnType<typeof vi.fn>).mockReturnValue({ x: 1 });
			beforePlay!();
			expect((h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls).toHaveLength(
				seedsAfterDraw
			);
			expect(h.cardRegistry.registerCardMeta).toHaveBeenLastCalledWith(
				"7",
				expect.objectContaining({ type: "green", value: "3" })
			);
		});

		it("seeds the play from the hand slot when the draw left no pose behind", () => {
			storeAuth.username = "me";
			storeGame.state = forcedPlayState();
			const h = harness();

			h.fire({
				seq: 32,
				kind: "draw",
				player: "me",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 2,
				fromDebt: false,
				cardIds: [7]
			});
			h.fire({ seq: 33, kind: "play", player: "me", cardId: 7, auto: false });
			const seeds = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls.length;
			const beforePlay = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
				.calls[1]![2] as () => void;

			beforePlay();

			expect((h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls).toHaveLength(
				seeds + 1
			);
			expect(h.cardRegistry.seedPose).toHaveBeenLastCalledWith(
				"7",
				expect.objectContaining({ scale: 1 })
			);
		});

		it("seeds a play at once when no draw of the player is in flight", () => {
			storeAuth.username = "me";
			storeGame.state = baseState();
			const h = harness();

			h.fire({ seq: 34, kind: "play", player: "me", cardId: 2, auto: false });

			expect(h.cardRegistry.seedPose).toHaveBeenCalledTimes(1);
			const third = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0]![2];
			expect(third).toBeUndefined();
		});

		it("holds an opponent's play behind their draw flight too", () => {
			storeAuth.username = "me";
			storeGame.state = {
				...baseState(),
				current_turn: "me",
				draw_pile_size: 9,
				top_card: { id: 2, type: "red", value: "7" },
				players: [
					{ username: "me", card_count: 4, is_bot: false, hand: [] },
					{ username: "bob", card_count: 3, is_bot: false, hand: [] }
				]
			} as never;
			const h = harness();

			h.fire({
				seq: 35,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 4,
				fromDebt: false,
				cardIds: []
			});
			const seedsAfterDraw = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls
				.length;
			h.fire({ seq: 36, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 3 });

			expect((h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls).toHaveLength(
				seedsAfterDraw
			);
			const beforePlay = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
				.calls[1]![2] as () => void;
			expect(typeof beforePlay).toBe("function");
			beforePlay();
			expect((h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock.calls).toHaveLength(
				seedsAfterDraw + 1
			);
		});
	});

	describe("a force-played jolly's colour", () => {
		function forcedWildState(ownWildColor?: string) {
			return {
				...baseState(),
				current_turn: "bob",
				draw_pile_size: 8,
				top_card: {
					id: 7,
					type: "white",
					value: "jolly",
					...(ownWildColor ? { wildColor: ownWildColor } : {})
				},
				players: [
					{
						username: "me",
						card_count: 1,
						is_bot: false,
						hand: [{ id: 5, type: "blue", value: "1" }]
					},
					{ username: "bob", card_count: 3, is_bot: false, hand: [] }
				]
			} as never;
		}

		function wildDiscardHistory() {
			return [
				{
					card: { id: 7, type: "white", value: "jolly" },
					seq: 1,
					rotationDeg: 0,
					jitter: [0, 0] as [number, number]
				}
			] as never[];
		}

		function forcePlayWild(h: ReturnType<typeof harness>) {
			h.fire({
				seq: 40,
				kind: "draw",
				player: "me",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 2,
				fromDebt: false,
				cardIds: [7]
			});
			h.fire({ seq: 41, kind: "play", player: "me", cardId: 7, auto: false });
			const deferred = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
				.calls[1]![2] as () => void;
			deferred();
		}

		function lastMeta(h: ReturnType<typeof harness>): { wildColor?: string } {
			return (h.cardRegistry.registerCardMeta as ReturnType<typeof vi.fn>).mock.calls.at(-1)![1];
		}

		it("stays neutral until active_color, then paints the card and the pile", () => {
			storeAuth.username = "me";
			storeGame.state = forcedWildState();
			const h = harness();
			(h.bus as { discardHistory: unknown[] }).discardHistory = wildDiscardHistory();

			forcePlayWild(h);

			expect(lastMeta(h).wildColor).toBeUndefined();
			expect((h.bus.discardHistory[0] as { wildColor?: string }).wildColor).toBeUndefined();

			h.fire({ seq: 42, kind: "active_color", color: "green", previousColor: "red" });

			expect(lastMeta(h).wildColor).toBe("green");
			expect((h.bus.discardHistory[0] as { wildColor?: string }).wildColor).toBe("green");
		});

		it("keeps the colour a painted jolly already carries", () => {
			storeAuth.username = "me";
			storeGame.state = forcedWildState("green");
			const h = harness();

			forcePlayWild(h);

			expect(lastMeta(h).wildColor).toBe("green");
		});
	});

	it("places an opponent's draw by the hand size the event reports", () => {
		storeAuth.username = "me";
		// The snapshot is the end of a longer batch: bob holds 8 now, but this draw
		// left his hand at 5.
		storeGame.state = {
			...baseState(),
			current_turn: "bob",
			draw_pile_size: 4,
			players: [
				{ username: "me", card_count: 4, is_bot: false, hand: [] },
				{ username: "bob", card_count: 8, is_bot: false, hand: [] }
			]
		} as never;
		const getOpponentCardPose = vi.fn(() => ({
			position: [0, 0, 0] as [number, number, number],
			spinDeg: 0
		}));
		const h = harness({ getOpponentCardPose });

		h.fire({
			seq: 37,
			kind: "draw",
			player: "bob",
			count: 1,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});

		expect(getOpponentCardPose).toHaveBeenCalledWith("bob", 5, 4);
	});

	it("clears every pending local draw in the enqueue finally", async () => {
		storeAuth.username = "me";
		storeGame.state = localDrawState();
		const h = harness();

		h.fire({
			seq: 21,
			kind: "draw",
			player: "me",
			count: 2,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: [7, 9]
		});

		// No step renderer runs against the fake registry, so no onCardComplete
		// fires and the finally block is the one that releases both cards.
		await vi.waitFor(() => {
			expect(h.bus.removePendingLocalDraw).toHaveBeenCalledWith(7);
			expect(h.bus.removePendingLocalDraw).toHaveBeenCalledWith(9);
		});
	});

	it("refreshes in-flight local draw dimming on syncState when the turn moves away", () => {
		storeAuth.username = "me";
		storeGame.state = localDrawState();
		const h = harness();

		h.fire({
			seq: 22,
			kind: "draw",
			player: "me",
			count: 2,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: [7, 9]
		});
		(h.cardRegistry.setDecoration as ReturnType<typeof vi.fn>).mockClear();

		storeGame.state = { ...localDrawState(), current_turn: "bob" } as never;
		h.controller.syncState();

		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith("7", { dimmed: true });
		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith("9", { dimmed: true });
	});

	describe("an opponent's held playable draw", () => {
		const frontPose = { position: [1, 0.05, 2] as [number, number, number], spinDeg: 180 };
		const heldByBob = () =>
			({
				...opponentDrawState(1, "bob"),
				pendingPlayDrawn: { player: "bob" }
			}) as never;

		it("parks the card in front of the seat instead of in the arc", () => {
			storeAuth.username = "me";
			storeGame.state = heldByBob();
			const h = harness({ getOpponentFrontPose: () => frontPose });

			h.fire({
				seq: 5,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: []
			});

			const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
				AnimationBeat[]
			];
			expect(beats[0]![0]!.payload?.to).toBe("opponent-front:bob");
			expect(beats[0]![0]!.payload?.toSpinDeg).toBe(180);
			expect(h.bus.addInFlightDraw).not.toHaveBeenCalled();
		});

		it("flies the played card from the front spot to the discard pile", async () => {
			storeAuth.username = "me";
			storeGame.state = heldByBob();
			const h = harness({ getOpponentFrontPose: () => frontPose });
			h.fire({
				seq: 5,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: []
			});
			const heldId = (
				(h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [AnimationBeat[]]
			)[0][0]![0]!.target as string;

			storeGame.state = { ...baseState(), current_turn: "bob" } as never;
			h.fire({ seq: 6, kind: "play", player: "bob", cardId: 2, auto: false });

			await Promise.resolve();
			expect(h.cardRegistry.removeEntry).toHaveBeenCalledWith(heldId);
			expect(h.cardRegistry.seedPose).toHaveBeenLastCalledWith(
				"2",
				expect.objectContaining({ x: 1, y: 0.05, z: 2, spinDeg: 180, turned: true })
			);
		});

		it("returns a kept card from the front spot to the end of the arc", () => {
			storeAuth.username = "me";
			storeGame.state = heldByBob();
			const getOpponentCardPose = vi.fn(() => ({
				position: [3, 0, 4] as [number, number, number],
				spinDeg: 90
			}));
			const h = harness({ getOpponentFrontPose: () => frontPose, getOpponentCardPose });
			h.controller.syncState();
			h.fire({
				seq: 5,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: []
			});

			storeGame.state = opponentDrawState(1, "bob");
			h.controller.syncState();

			const calls = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls;
			const [beats] = calls[1] as [AnimationBeat[]];
			expect(String(beats[0]![0]!.payload?.to)).toMatch(/^opponent-slot:bob:3:/);
			expect(getOpponentCardPose).toHaveBeenCalledWith("bob", 4, 3);
			expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("bob", 1);
		});
	});

	describe("a bot's hold resolved within one step", () => {
		it("parks on the draw's held flag even though the snapshot shows no hold", () => {
			storeAuth.username = "me";
			storeGame.state = opponentDrawState(1, "bob");
			const h = harness({
				getOpponentFrontPose: () => ({ position: [1, 0.05, 2], spinDeg: 180 })
			});

			h.fire({
				seq: 5,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: [],
				held: true
			});

			const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
				AnimationBeat[]
			];
			expect(beats[0]![0]!.payload?.to).toBe("opponent-front:bob");
		});

		it("hides the card from the arc while it waits in front and frees it on a play", () => {
			storeAuth.username = "me";
			storeGame.state = opponentDrawState(1, "bob");
			const h = harness({
				getOpponentFrontPose: () => ({ position: [1, 0.05, 2], spinDeg: 180 })
			});
			h.fire({
				seq: 5,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: [],
				held: true
			});
			expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("bob", 1);

			// The parked card must outlive its own flight, or it vanishes on arrival.
			const [parkBeats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
				AnimationBeat[]
			];
			const parkMove = parkBeats[0]![0]!;
			(parkMove.payload?.onComplete as () => void)();
			expect(h.cardRegistry.releaseLanded).toHaveBeenCalledWith(String(parkMove.target));

			h.fire({ seq: 6, kind: "play", player: "bob", cardId: 2, auto: false });

			expect(h.bus.removeInFlightDraw).toHaveBeenCalledWith("bob", 1);
		});

		it("flies the card back into the arc once the step ends without a play", () => {
			storeAuth.username = "me";
			storeGame.state = opponentDrawState(1, "bob");
			const h = harness({
				getOpponentFrontPose: () => ({ position: [1, 0.05, 2], spinDeg: 180 }),
				getOpponentCardPose: () => ({ position: [3, 0, 4], spinDeg: 90 })
			});
			h.fire({
				seq: 5,
				kind: "draw",
				player: "bob",
				count: 1,
				sourcePile: "draw",
				handSizeAfter: 5,
				fromDebt: false,
				cardIds: [],
				held: true
			});

			h.controller.syncState();

			expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(2);
		});
	});

	describe("hand movement beats", () => {
		const threeSeatState = (hand: number[] = []) =>
			({
				...baseState(),
				players: [
					{
						username: "me",
						card_count: hand.length,
						is_bot: false,
						hand: hand.map((id) => ({ id, type: "red", value: String(id) }))
					},
					{ username: "bob", card_count: 2, is_bot: false, hand: [] },
					{ username: "cara", card_count: 1, is_bot: false, hand: [] }
				]
			}) as never;
		const flightTargets = (h: ReturnType<typeof harness>) => {
			const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
				AnimationBeat[]
			];
			expect(beats).toHaveLength(1);
			return beats[0]!.filter((step) => step.op === "move").map((step) => String(step.target));
		};

		it("swaps with an opponent from the player's POV: real cards in, backs out", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([40, 41]);
			const h = harness();

			h.fire({ seq: 9, kind: "hands_swap", a: "me", b: "bob", aSize: 3, bSize: 2 });

			expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(1);
			const targets = flightTargets(h);
			expect(targets).toEqual(expect.arrayContaining(["40", "41"]));
			expect(targets.filter((t) => t.startsWith("transfer:me:bob:"))).toHaveLength(3);
			expect(h.bus.addPendingLocalDraw).toHaveBeenCalledWith(40);
			expect(h.bus.addPendingLocalDraw).toHaveBeenCalledWith(41);
			expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("bob", 3);
		});

		it("animates an opponent swapping with the player from the opponent's POV", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([50]);
			const h = harness();

			h.fire({ seq: 9, kind: "hands_swap", a: "bob", b: "me", aSize: 1, bSize: 2 });

			const targets = flightTargets(h);
			expect(targets).toContain("50");
			expect(targets.filter((t) => t.startsWith("transfer:me:bob:"))).toHaveLength(2);
			expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("bob", 2);
		});

		it("swaps two opponents with each other using backs only", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([1]);
			const h = harness();

			h.fire({ seq: 9, kind: "hands_swap", a: "bob", b: "cara", aSize: 2, bSize: 1 });

			const targets = flightTargets(h);
			expect(targets).toHaveLength(3);
			expect(targets.every((t) => t.startsWith("transfer:"))).toBe(true);
			expect(h.bus.addPendingLocalDraw).not.toHaveBeenCalled();
			expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("cara", 2);
			expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("bob", 1);
		});

		it("rotates every hand to the next seat for a forward pass", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([7]);
			const h = harness();

			h.fire({
				seq: 9,
				kind: "hands_pass",
				direction: "forward",
				players: ["me", "bob", "cara"],
				handSizes: [2, 2, 1]
			});

			const targets = flightTargets(h);
			expect(targets).toHaveLength(5);
			// cara's single card lands in me's hand (a real card), bob's two go to cara.
			expect(targets).toContain("7");
			expect(targets.filter((t) => t.startsWith("transfer:bob:cara:"))).toHaveLength(2);
			expect(targets.filter((t) => t.startsWith("transfer:me:bob:"))).toHaveLength(2);
		});

		it("rotates the other way for a backward pass", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([7, 8]);
			const h = harness();

			h.fire({
				seq: 9,
				kind: "hands_pass",
				direction: "backward",
				players: ["me", "bob", "cara"],
				handSizes: [2, 2, 1]
			});

			const targets = flightTargets(h);
			expect(targets).toEqual(expect.arrayContaining(["7", "8"]));
			expect(targets.filter((t) => t.startsWith("transfer:cara:bob:"))).toHaveLength(1);
			expect(targets.filter((t) => t.startsWith("transfer:bob:cara:"))).toHaveLength(0);
		});

		it("moves every hand together in one beat so the whole table turns at once", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([7]);
			const h = harness();

			h.fire({
				seq: 9,
				kind: "hands_pass",
				direction: "forward",
				players: ["me", "bob", "cara"],
				handSizes: [2, 2, 1]
			});

			const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
				AnimationBeat[]
			];
			expect(beats).toHaveLength(1);
			const starts = beats[0]!.filter((step) => step.op === "move").map((step) => step.atS ?? 0);
			expect(starts).toHaveLength(5);
			expect(Math.max(...starts)).toBeLessThan(0.35);
		});

		it("flies the player's leaving cards face up and turns them over in flight", () => {
			storeAuth.username = "me";
			const oldHand = [
				{ id: 31, type: "red", value: "1" },
				{ id: 32, type: "blue", value: "2" }
			];
			storeGame.state = {
				...baseState(),
				players: [
					{ username: "me", card_count: 2, is_bot: false, hand: oldHand },
					{ username: "bob", card_count: 2, is_bot: false, hand: [] }
				]
			} as never;
			const h = harness();
			h.bus.localHandSnapshot = { orderIds: [31, 32], scrollEm: 0, maxHalfSpanEm: 10 };
			h.controller.syncState();

			storeGame.state = {
				...baseState(),
				players: [
					{
						username: "me",
						card_count: 1,
						is_bot: false,
						hand: [{ id: 90, type: "green", value: "4" }]
					},
					{ username: "bob", card_count: 2, is_bot: false, hand: [] }
				]
			} as never;
			h.fire({ seq: 9, kind: "hands_swap", a: "me", b: "bob", aSize: 2, bSize: 1 });

			expect(h.cardRegistry.seedPose).not.toHaveBeenCalled();
			const [, , beforePlay] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
				.calls[0] as [unknown, unknown, () => void];
			beforePlay();
			expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
				"31",
				expect.objectContaining({ turned: false })
			);
			const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
				AnimationBeat[]
			];
			const turnedOver = beats[0]!
				.filter((step) => step.op === "flip" && step.payload?.turned === true)
				.map((step) => step.target);
			expect(turnedOver).toEqual(expect.arrayContaining(["31", "32"]));
		});

		it("plays one swap sound, louder when the player is in the swap", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([7]);
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

			h.fire({ seq: 9, kind: "hands_swap", a: "bob", b: "cara", aSize: 2, bSize: 1 });
			h.fire({ seq: 10, kind: "hands_swap", a: "me", b: "bob", aSize: 1, bSize: 2 });

			const swaps = playSfx.mock.calls.filter(([id]) => id === "sfx.hands.swap");
			expect(swaps).toHaveLength(2);
			expect(swaps[0]![1]!.gain).toBeLessThan(swaps[1]![1]!.gain!);
			expect(playSfx.mock.calls.some(([id]) => id === "sfx.action.draw-card")).toBe(false);
			playSfx.mockRestore();
		});

		it("plays one rotation sound for a pass", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([7]);
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});

			h.fire({
				seq: 9,
				kind: "hands_pass",
				direction: "forward",
				players: ["me", "bob", "cara"],
				handSizes: [1, 2, 1]
			});

			const passes = playSfx.mock.calls.filter(([id]) => id === "sfx.hands.pass");
			expect(passes).toHaveLength(1);
			expect(passes[0]![1]!.gain).toBe(1);
			playSfx.mockRestore();
		});

		it("does nothing when nothing moves", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState();
			const h = harness();

			h.fire({ seq: 9, kind: "hands_swap", a: "bob", b: "cara", aSize: 0, bSize: 0 });

			expect(h.cardRegistry.enqueue).not.toHaveBeenCalled();
		});

		it("stays silent for animation sounds while the tab is hidden or fast-forwarding", () => {
			storeAuth.username = "me";
			storeGame.state = threeSeatState([7]);
			const h = harness();
			const playSfx = vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});
			const hidden = vi.spyOn(document, "hidden", "get").mockReturnValue(true);
			const swap = (seq: number): MatchEventBeat => ({
				seq,
				kind: "hands_swap",
				a: "bob",
				b: "cara",
				aSize: 2,
				bSize: 1
			});

			h.fire(swap(30));
			expect(playSfx).not.toHaveBeenCalled();

			hidden.mockReturnValue(false);
			(h.cardRegistry as unknown as { isFastForwarding: boolean }).isFastForwarding = true;
			h.fire(swap(31));
			expect(playSfx).not.toHaveBeenCalled();

			(h.cardRegistry as unknown as { isFastForwarding: boolean }).isFastForwarding = false;
			h.fire(swap(32));
			expect(playSfx).toHaveBeenCalledWith("sfx.hands.swap", expect.anything());
			hidden.mockRestore();
			playSfx.mockRestore();
		});
	});

	it("enqueues synthetic staggered moves for an opponent draw", () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(2, "bob");
		const h = harness();

		h.fire({
			seq: 23,
			kind: "draw",
			player: "bob",
			count: 2,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});

		expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(1);
		const [beats, resolveAnchor] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock
			.calls[0] as [AnimationBeat[], (name: string) => [number, number, number]];
		expect(beats).toHaveLength(1);
		const steps = beats[0]!;
		expect(steps.map((s) => s.op)).toEqual(["move", "move"]);

		const firstTarget = steps[0]!.target as string;
		const secondTarget = steps[1]!.target as string;
		expect(firstTarget).toMatch(/^draw:bob:\d+$/);
		expect(secondTarget).toMatch(/^draw:bob:\d+$/);
		expect(firstTarget).not.toBe(secondTarget);
		// No getOpponentCardPose provided, so both fall back to the seat anchor.
		expect(steps[0]!.payload?.to).toBe("seat:bob");
		expect(steps[1]!.payload?.to).toBe("seat:bob");
		// drawStaggerFor(2) === 0.1 — one step per card, offset.
		expect(steps[0]!.atS).toBe(0);
		expect(steps[1]!.atS).toBe(0.1);

		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
			firstTarget,
			expect.objectContaining({ turned: true, flipDeg: 0 })
		);
		expect(h.bus.addInFlightDraw).toHaveBeenCalledWith("bob", 2);
		expect(h.bus.addPendingLocalDraw).not.toHaveBeenCalled();
		expect(resolveAnchor("seat:bob")).toHaveLength(3);
	});

	it("uses per-slot anchors and spin from getOpponentCardPose", () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(2, "bob");
		const getOpponentCardPose = vi.fn((_username: string, _count: number, slot: number) => ({
			position: [slot, slot, slot] as [number, number, number],
			spinDeg: slot * 10
		}));
		const h = harness({ getOpponentCardPose });

		h.fire({
			seq: 24,
			kind: "draw",
			player: "bob",
			count: 2,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});

		// bob's post-draw count is 5, drawn 2 -> pre-draw arc held 3.
		expect(getOpponentCardPose).toHaveBeenCalledWith("bob", 4, 3);
		expect(getOpponentCardPose).toHaveBeenCalledWith("bob", 5, 4);

		const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
			AnimationBeat[]
		];
		const steps = beats[0]!;
		expect(steps[0]!.payload?.to).toMatch(/^opponent-slot:bob:/);
		expect(steps[0]!.payload?.toSpinDeg).toBe(30);
		expect(steps[1]!.payload?.toSpinDeg).toBe(40);

		const resolver = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0]![1] as (
			name: string
		) => [number, number, number];
		expect(resolver(steps[0]!.payload?.to as string)).toEqual([3, 3, 3]);
	});

	it("dims opponent-draw cards when the opponent is not the current turn", () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(1, "me");
		const h = harness();

		h.fire({
			seq: 25,
			kind: "draw",
			player: "bob",
			count: 1,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});

		const cardId = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock
			.calls[0]![0] as string;
		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith(cardId, { dimmed: true });
	});

	it("does not dim opponent-draw cards on the opponent's own turn", () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(1, "bob");
		const h = harness();

		h.fire({
			seq: 26,
			kind: "draw",
			player: "bob",
			count: 1,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});

		const cardId = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock
			.calls[0]![0] as string;
		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith(cardId, { dimmed: false });
	});

	it("releases the in-flight opponent draw and synthetic entry in the finally", async () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(2, "bob");
		const h = harness();

		h.fire({
			seq: 27,
			kind: "draw",
			player: "bob",
			count: 2,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});
		const firstTarget = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock
			.calls[0]![0] as string;

		await vi.waitFor(() => {
			expect(h.bus.removeInFlightDraw).toHaveBeenCalledWith("bob", 2);
			expect(h.cardRegistry.removeEntry).toHaveBeenCalledWith(firstTarget);
		});
	});

	it("refreshes in-flight opponent draw dimming on syncState when the turn moves away", () => {
		storeAuth.username = "me";
		storeGame.state = opponentDrawState(1, "bob");
		const h = harness();

		h.fire({
			seq: 28,
			kind: "draw",
			player: "bob",
			count: 1,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});
		const cardId = (h.cardRegistry.seedPose as ReturnType<typeof vi.fn>).mock
			.calls[0]![0] as string;
		(h.cardRegistry.setDecoration as ReturnType<typeof vi.fn>).mockClear();

		storeGame.state = { ...opponentDrawState(1, "bob"), current_turn: "me" } as never;
		h.controller.syncState();

		expect(h.cardRegistry.setDecoration).toHaveBeenCalledWith(cardId, { dimmed: true });
	});

	it("enqueues move+flip for the discard history and retains the top discard on reshuffle", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();
		(h.bus as { discardHistory: unknown[] }).discardHistory = discardHistory([1, 2, 3]);

		// Seed the pre-reshuffle pile size the packet diff is computed against.
		h.controller.syncState();
		h.fire({ seq: 30, kind: "reshuffle", drawSize: 12, discardSize: 3 });

		expect(h.cardRegistry.enqueue).toHaveBeenCalledTimes(1);
		const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
			AnimationBeat[]
		];
		expect(beats).toHaveLength(1);
		expect(beats[0]!.map((s) => s.op)).toEqual(["move", "flip", "move", "flip"]);
		// Only the two cards below the retained top fly back.
		expect(beats[0]!.filter((s) => s.op === "move").map((s) => s.target)).toEqual(["1", "2"]);

		expect(h.cardRegistry.registerCardMeta).toHaveBeenCalledWith("1", expect.objectContaining({}));
		expect(h.cardRegistry.seedPose).toHaveBeenCalledWith(
			"1",
			expect.objectContaining({ turned: false, scale: 1 })
		);

		await vi.waitFor(() => {
			expect(h.bus.retainTopDiscard).toHaveBeenCalledWith(new Set(["1", "2"]));
		});
		await vi.waitFor(() => {
			expect((h.bus as { reshuffleDrawPileSize: number | null }).reshuffleDrawPileSize).toBeNull();
		});
		expect(h.cardRegistry.removeEntry).toHaveBeenCalledWith("1");
		expect(h.cardRegistry.removeEntry).toHaveBeenCalledWith("2");
	});

	it("sweeps the reshuffled cards from the raw history when a held id sits among the oldest", async () => {
		const { CardBus } = await import("$components/game/card-bus.svelte");
		storeAuth.username = "me";
		const base = baseState() as unknown as { players: { hand: unknown[] }[] };
		storeGame.state = {
			...base,
			players: [{ ...base.players[0], hand: [{ id: 1, type: "red", value: "1" }] }, base.players[1]]
		} as never;
		const h = harness();
		const bus = h.bus as unknown as { discardHistory: ReturnType<typeof discardHistory> };
		bus.discardHistory = discardHistory([1, 2, 3, 4]);
		(h.bus as { retainTopDiscard: unknown }).retainTopDiscard = (swept: ReadonlySet<string>) =>
			CardBus.prototype.retainTopDiscard.call(h.bus, swept);

		h.controller.syncState();
		h.fire({ seq: 35, kind: "reshuffle", drawSize: 12, discardSize: 4 });

		const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
			AnimationBeat[]
		];
		const swept = beats[0]!.filter((s) => s.op === "move").map((s) => s.target);
		expect(swept).toEqual(["2", "3"]);

		await vi.waitFor(() => {
			expect(h.cardRegistry.removeEntry).toHaveBeenCalledWith("3");
		});
		const remaining = bus.discardHistory.map((entry) => String(entry.card.id));
		for (const id of swept) expect(remaining).not.toContain(id);
	});

	it("is a no-op when the draw pile does not grow", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		h.controller.syncState();
		h.fire({ seq: 31, kind: "reshuffle", drawSize: 10, discardSize: 3 });
		h.fire({ seq: 32, kind: "reshuffle", drawSize: 9, discardSize: 3 });

		expect(h.cardRegistry.enqueue).not.toHaveBeenCalled();
		expect(h.bus.retainTopDiscard).not.toHaveBeenCalled();
	});

	it("is a no-op when the previous pile size has not been seeded", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		h.fire({ seq: 33, kind: "reshuffle", drawSize: 12, discardSize: 3 });

		expect(h.cardRegistry.enqueue).not.toHaveBeenCalled();
		expect(h.bus.retainTopDiscard).not.toHaveBeenCalled();
	});

	it("synthesizes the backfill when discard history is shorter than the amount reshuffled", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();
		// Only the top discard exists client-side (e.g. after a refresh).
		(h.bus as { discardHistory: unknown[] }).discardHistory = discardHistory([3]);

		h.controller.syncState();
		h.fire({ seq: 34, kind: "reshuffle", drawSize: 12, discardSize: 1 });

		const [beats] = (h.cardRegistry.enqueue as ReturnType<typeof vi.fn>).mock.calls[0] as [
			AnimationBeat[]
		];
		const moveSteps = beats[0]!.filter((s) => s.op === "move");
		expect(moveSteps.map((s) => s.target)).toEqual(["-1000", "-1001"]);
		expect(h.cardRegistry.registerCardMeta).toHaveBeenCalledWith("-1000", {
			id: -1000,
			type: "wild",
			value: "0"
		});

		// Landing callbacks drive the live draw-pile size + landing ping off the
		// pre-reshuffle base.
		(moveSteps[0]!.payload?.onComplete as () => void)();
		expect((h.bus as { reshuffleDrawPileSize: number | null }).reshuffleDrawPileSize).toBe(11);
		expect(
			(h.bus as { onReshuffleCardLanding: { index: number; total: number } | null })
				.onReshuffleCardLanding
		).toMatchObject({ index: 0, total: 2 });

		await vi.waitFor(() => {
			expect(h.bus.retainTopDiscard).toHaveBeenCalledWith(new Set());
			expect((h.bus as { onReshuffleCardLanding: unknown }).onReshuffleCardLanding).toBeNull();
		});
	});

	it("no-ops an empty-id draw and reshuffle/turn/toast beats", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();

		h.fire({
			seq: 7,
			kind: "draw",
			player: "me",
			count: 1,
			sourcePile: "draw",
			handSizeAfter: 5,
			fromDebt: false,
			cardIds: []
		});
		h.fire({ seq: 8, kind: "reshuffle", drawSize: 10, discardSize: 2 });
		h.fire({
			seq: 9,
			kind: "turn",
			from: "me",
			to: "bob",
			direction: 1,
			deadlineMs: 1000,
			skipped: []
		});
		h.fire({
			seq: 10,
			kind: "toast",
			target: "bob",
			statusKind: "frozen",
			magnitude: 1,
			durationUnit: "turns",
			instanceId: 1
		});

		expect(h.cardRegistry.enqueue).not.toHaveBeenCalled();
	});

	it("stamps an X over each skipped seat and gates the turn", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeAnimation.enabled = true;
		const h = harness();

		h.fire({
			seq: 11,
			kind: "turn",
			from: "me",
			to: "carol",
			direction: 1,
			deadlineMs: 1000,
			skipped: ["bob"]
		});

		expect(storeTurnSkip.marks).toEqual(["bob"]);
		expect(storeTurnSkip.presentingTurn).toBe("me");
		storeTurnSkip.finish();
		expect(storeTurnSkip.marks).toEqual([]);
		expect(storeTurnSkip.presentingTurn).toBeNull();
	});

	it("raises the turn cue only when the beat hands the turn to the local player", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		const h = harness();
		const token = storeTurnCue.token;

		h.fire({
			seq: 20,
			kind: "turn",
			from: "me",
			to: "bob",
			direction: 1,
			deadlineMs: 1,
			skipped: []
		});
		await new Promise((resolve) => setTimeout(resolve, 0));
		expect(storeTurnCue.token).toBe(token);

		h.fire({
			seq: 21,
			kind: "turn",
			from: "bob",
			to: "me",
			direction: 1,
			deadlineMs: 1,
			skipped: []
		});
		await vi.waitFor(() => {
			expect(storeTurnCue.token).toBe(token + 1);
		});
	});

	it("queues one ring flip per reverse, reading direction from each beat", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		const h = harness();
		const turnBeat = (seq: number, direction: number): MatchEventBeat => ({
			seq,
			kind: "turn",
			from: "me",
			to: "bob",
			direction,
			deadlineMs: 1,
			skipped: []
		});

		h.fire(turnBeat(30, 1));
		await new Promise((resolve) => setTimeout(resolve, 0));
		expect(storeDirectionRing.token).toBe(0);
		h.fire(turnBeat(31, -1));
		h.fire(turnBeat(32, 1));
		h.fire(turnBeat(33, 1));

		await vi.waitFor(() => {
			expect(storeDirectionRing.token).toBe(2);
		});
		expect(storeDirectionRing.takeFlips()).toEqual([-1, 1]);
		expect(storeDirectionRing.sign).toBe(1);
	});

	it("queues one ring flip for a direction event and none for its turn advance", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		const h = harness();

		h.fire({ seq: 40, kind: "direction", direction: -1 });
		h.fire({
			seq: 41,
			kind: "turn",
			from: "me",
			to: "bob",
			direction: -1,
			deadlineMs: 1,
			skipped: []
		});

		await vi.waitFor(() => {
			expect(storeDirectionRing.token).toBe(1);
		});
		await new Promise((resolve) => setTimeout(resolve, 0));
		expect(storeDirectionRing.token).toBe(1);
		expect(storeDirectionRing.takeFlips()).toEqual([-1]);
	});

	it("flips the ring once for a lone turn beat when the direction event was dropped", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		const h = harness();
		const turnBeat = (seq: number, direction: number): MatchEventBeat => ({
			seq,
			kind: "turn",
			from: "me",
			to: "bob",
			direction,
			deadlineMs: 1,
			skipped: []
		});

		h.fire(turnBeat(60, 1));
		h.fire(turnBeat(61, -1));

		await vi.waitFor(() => {
			expect(storeDirectionRing.token).toBe(1);
		});
		expect(storeDirectionRing.takeFlips()).toEqual([-1]);
	});

	it("flips the ring twice for two direction events inside one turn", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		const h = harness();

		h.fire({ seq: 50, kind: "direction", direction: -1 });
		h.fire({ seq: 51, kind: "direction", direction: 1 });

		await vi.waitFor(() => {
			expect(storeDirectionRing.token).toBe(2);
		});
		expect(storeDirectionRing.takeFlips()).toEqual([-1, 1]);
	});

	it("waits for the implicated play's landing before firing the turn cue", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		let resolveLanding!: () => void;
		const landing = new Promise<void>((resolve) => (resolveLanding = resolve));
		const h = harness({
			cardRegistry: {
				...fakeRegistry(),
				enqueue: vi.fn(() => landing)
			} as never
		});
		const cueToken = storeTurnCue.token;
		const ringToken = storeDirectionRing.token;

		h.fire({ seq: 1, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 0 });
		h.fire({
			seq: 2,
			kind: "turn",
			from: "bob",
			to: "me",
			direction: -1,
			deadlineMs: 1,
			skipped: []
		});

		await new Promise((resolve) => setTimeout(resolve, 0));
		expect(storeTurnCue.token).toBe(cueToken);
		expect(storeDirectionRing.token).toBe(ringToken);

		resolveLanding();
		await vi.waitFor(() => {
			expect(storeTurnCue.token).toBe(cueToken + 1);
			expect(storeDirectionRing.token).toBe(ringToken + 1);
		});
	});

	it("drops a turn cue deferred behind a landing when the board settles", async () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		let resolveLanding!: () => void;
		const landing = new Promise<void>((resolve) => (resolveLanding = resolve));
		const h = harness({
			cardRegistry: {
				...fakeRegistry(),
				enqueue: vi.fn(() => landing)
			} as never
		});
		const cueToken = storeTurnCue.token;
		const ringToken = storeDirectionRing.token;

		h.fire({ seq: 1, kind: "play", player: "bob", cardId: 2, auto: false, fromZoneOrdinal: 0 });
		h.fire({
			seq: 2,
			kind: "turn",
			from: "bob",
			to: "me",
			direction: -1,
			deadlineMs: 1,
			skipped: []
		});

		h.controller.settleBoardAnimations(1);
		resolveLanding();
		await new Promise((resolve) => setTimeout(resolve, 0));
		expect(storeTurnCue.token).toBe(cueToken);
		expect(storeDirectionRing.token).toBe(ringToken);
	});

	it("settleBoardAnimations flushes the queue and resyncs the ring to state", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeDirectionRing.reset();
		const h = harness();
		const settleToken = storeDirectionRing.settleToken;
		const cueSettleToken = storeTurnCue.settleToken;

		h.controller.settleBoardAnimations(-1);

		expect(h.cardRegistry.flushImmediately).toHaveBeenCalledTimes(1);
		expect(storeDirectionRing.sign).toBe(-1);
		expect(storeDirectionRing.settleToken).toBe(settleToken + 1);
		expect(storeTurnCue.settleToken).toBe(cueSettleToken + 1);
	});

	it("settleBoardAnimations clears an in-flight camera impulse", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
		storeRenderSettings.cameraImpulses = true;
		storeFxBudget.maxCameraImpulses = 4;
		storeCameraImpulse.clear();
		const h = harness();

		storeCameraImpulse.fire({ kind: "punch", axis: "view", strength: 0.5, duration: 10 });
		expect(storeCameraImpulse.activeCount).toBe(1);

		h.controller.settleBoardAnimations(1);

		expect(storeCameraImpulse.activeCount).toBe(0);
		expect(storeCameraImpulse.offset).toEqual(ZERO_CAMERA_OFFSET);
		expect(storeCameraImpulse.zoom).toBe(1);
	});

	it("does not present a skip when the turn carries none", () => {
		storeAuth.username = "me";
		storeGame.state = baseState();
		storeAnimation.enabled = true;
		const h = harness();

		h.fire({
			seq: 12,
			kind: "turn",
			from: "me",
			to: "bob",
			direction: 1,
			deadlineMs: 1000,
			skipped: []
		});

		expect(storeTurnSkip.marks).toEqual([]);
		expect(storeTurnSkip.presentingTurn).toBeNull();
	});
});
