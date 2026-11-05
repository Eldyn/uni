import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import { createMatchEventBeatController } from "$components/game/animation/matchEventController.svelte";
import type { MatchEventBeat } from "$components/game/animation/baseBeats.svelte";
import type { CardBus } from "$components/game/card-bus.svelte";
import type { CardRegistry } from "$components/game/animation/cardRegistry.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import type { BoardPlacement } from "$components/game/layout/boardPlacement";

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
	drawPileScale: 1
};

function fakeBus() {
	return {
		discardHistory: [] as never[],
		localHandSnapshot: { orderIds: [] as number[], scrollEm: 0, maxHalfSpanEm: 10 },
		previousLocalHandSnapshot: null,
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
		pendingLocalDragPlay: null,
		setPendingLocalDragPlay: vi.fn(),
		retainTopDiscard: vi.fn(),
		reshuffleDrawPileSize: null,
		onReshuffleCardLanding: null,
		getDrawPileHoverDipZ: () => 0
	} as unknown as CardBus;
}

function fakeRegistry(isFastForwarding = false) {
	return {
		isFastForwarding,
		clearDecoration: vi.fn(),
		setDecoration: vi.fn(),
		seedPose: vi.fn(),
		registerCardMeta: vi.fn(),
		removeEntry: vi.fn(),
		releaseLanded: vi.fn(),
		getPose: vi.fn(),
		enqueue: vi.fn().mockReturnValue(Promise.resolve())
	} as unknown as CardRegistry;
}

function harness(
	onLocalDraw?: (beat: Extract<MatchEventBeat, { kind: "draw" }>) => void,
	isFastForwarding = false
) {
	let beatHandler: ((beat: MatchEventBeat) => void) | null = null;
	const controller = createMatchEventBeatController({
		bus: fakeBus(),
		cardRegistry: fakeRegistry(isFastForwarding),
		getPlacement: () => placement,
		getOpponentSeatAnchor: () => [0, 0, 0],
		subscribeBeats: (cb) => {
			beatHandler = cb;
			return () => {};
		},
		onLocalDraw
	});
	return { controller, fire: (beat: MatchEventBeat) => beatHandler!(beat) };
}

function drawBeat(player: string, seq: number, cardIds: number[] = []): MatchEventBeat {
	return {
		seq,
		kind: "draw",
		player,
		count: 1,
		sourcePile: "draw",
		cardIds,
		handSizeAfter: 5
	} as MatchEventBeat;
}

describe("matchEventController onLocalDraw", () => {
	beforeEach(() => {
		storeAuth.username = "me";
		storeAnimation.enabled = false;
		storeGame.state = {
			active_type: "red",
			current_turn: "me",
			play_direction: 1,
			top_card: { id: 2, type: "red", value: "7" },
			players: [
				{ username: "me", card_count: 5, is_bot: false, hand: [] },
				{ username: "bob", card_count: 3, is_bot: false, hand: [] }
			],
			pending_draws: 0,
			draw_pile_size: 10
		} as never;
	});

	afterEach(() => {
		vi.restoreAllMocks();
		storeGame.state = null;
		storeAnimation.enabled = true;
	});

	it("is called once for each local draw beat", () => {
		const onLocalDraw = vi.fn();
		const h = harness(onLocalDraw);

		const first = drawBeat("me", 1);
		const second = drawBeat("me", 2);
		h.fire(first);
		h.fire(second);

		expect(onLocalDraw).toHaveBeenCalledTimes(2);
		expect(onLocalDraw).toHaveBeenNthCalledWith(1, first);
		expect(onLocalDraw).toHaveBeenNthCalledWith(2, second);
		h.controller.dispose();
	});

	it("is not called for an opponent's draw", () => {
		const onLocalDraw = vi.fn();
		const h = harness(onLocalDraw);

		h.fire(drawBeat("bob", 1));

		expect(onLocalDraw).not.toHaveBeenCalled();
		h.controller.dispose();
	});

	it("is not called for the viewed player while spectating", () => {
		storeAuth.username = "watcher";
		const onLocalDraw = vi.fn();
		const h = harness(onLocalDraw);

		h.fire(drawBeat("me", 1));

		expect(onLocalDraw).not.toHaveBeenCalled();
		h.controller.dispose();
	});

	it("is not called for other beat kinds", () => {
		const onLocalDraw = vi.fn();
		const h = harness(onLocalDraw);

		h.fire({ seq: 1, kind: "skip", target: "bob", actor: "me" } as MatchEventBeat);

		expect(onLocalDraw).not.toHaveBeenCalled();
		h.controller.dispose();
	});

	it("is not called while the tab is hidden", () => {
		vi.spyOn(document, "hidden", "get").mockReturnValue(true);
		const onLocalDraw = vi.fn();
		const h = harness(onLocalDraw);

		h.fire(drawBeat("me", 1));

		expect(onLocalDraw).not.toHaveBeenCalled();
		h.controller.dispose();
	});

	it("is not called for a fast-forwarded draw", () => {
		const onLocalDraw = vi.fn();
		const h = harness(onLocalDraw, true);

		h.fire(drawBeat("me", 1));

		expect(onLocalDraw).not.toHaveBeenCalled();
		h.controller.dispose();
	});
});
