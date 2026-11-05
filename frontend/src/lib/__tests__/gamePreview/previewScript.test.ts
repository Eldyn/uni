import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import type { GameState } from "$lib/stores/game.svelte";
import type { MatchEventBeat } from "$lib/stores/matchEventMap";
import type { PreviewHandle } from "$lib/gamePreview/previewSession";
import { buildPreviewMatch } from "$lib/gamePreview/previewMatch";
import {
	buildPreviewSteps,
	createPreviewDriver,
	PREVIEW_DRAW_DELAY_MS,
	PREVIEW_PLAY_DELAY_MS,
	PREVIEW_WIN_DELAY_MS,
	PREVIEW_LOOP_HOLD_MS
} from "$lib/gamePreview/previewScript";

const LOCAL = "alice";

function localHand(state: GameState) {
	return state.players.find((player) => player.username === LOCAL)!.hand!;
}

function fakeHandle() {
	const log: string[] = [];
	const states: GameState[] = [];
	const handle = {
		active: true,
		setState(next: GameState) {
			log.push("state");
			states.push(next);
		},
		release() {
			handle.active = false;
		}
	};
	return { handle: handle as PreviewHandle & { active: boolean }, log, states };
}

describe("buildPreviewSteps", () => {
	const base = buildPreviewMatch(LOCAL, 1);
	const steps = buildPreviewSteps(base, LOCAL);
	const [draw, play, win] = steps;

	it("runs draw, play, win with the documented delays", () => {
		expect(steps.map((step) => step.kind)).toEqual(["draw", "play", "win"]);
		expect(steps.map((step) => step.delayMs)).toEqual([
			PREVIEW_DRAW_DELAY_MS,
			PREVIEW_PLAY_DELAY_MS,
			PREVIEW_WIN_DELAY_MS
		]);
		expect([PREVIEW_DRAW_DELAY_MS, PREVIEW_PLAY_DELAY_MS, PREVIEW_WIN_DELAY_MS]).toEqual([
			1400, 1600, 1800
		]);
	});

	it("builds every beat from a payload the live mapper accepts", () => {
		for (const step of steps) {
			for (const beat of step.beats) expect(beat).not.toBeNull();
		}
		expect(draw.beats.map((beat) => beat.kind)).toEqual(["draw"]);
		expect(play.beats.map((beat) => beat.kind)).toEqual(["play"]);
		expect(win.beats).toEqual([]);
	});

	it("draws one new card into the local hand", () => {
		const beat = draw.beats[0] as Extract<MatchEventBeat, { kind: "draw" }>;
		const hand = localHand(draw.state);

		expect(beat.player).toBe(LOCAL);
		expect(beat.count).toBe(1);
		expect(beat.cardIds).toHaveLength(1);
		expect(beat.handSizeAfter).toBe(hand.length);
		expect(hand).toHaveLength(localHand(base).length + 1);
		expect(hand.map((card) => card.id)).toContain(beat.cardIds[0]);
		expect(localHand(base).map((card) => card.id)).not.toContain(beat.cardIds[0]);
		expect(draw.state.draw_pile_size).toBe(base.draw_pile_size - 1);
	});

	it("plays a card from the post-draw hand onto the discard", () => {
		const beat = play.beats[0] as Extract<MatchEventBeat, { kind: "play" }>;
		const postDraw = localHand(draw.state);
		const played = postDraw.find((card) => card.id === beat.cardId)!;

		expect(beat.player).toBe(LOCAL);
		expect(played).toBeDefined();
		expect(played.can_play).toBe(true);
		expect(beat.fromZoneOrdinal).toBe(postDraw.indexOf(played));
		expect(play.state.top_card?.id).toBe(beat.cardId);
		expect(play.state.active_type).toBe(played.type);
		expect(localHand(play.state).map((card) => card.id)).not.toContain(beat.cardId);
		expect(play.state.last_play).toEqual({ player: LOCAL, hand_index: beat.fromZoneOrdinal });
	});

	it("empties the local hand on the win without ending the match", () => {
		const local = win.state.players.find((player) => player.username === LOCAL)!;

		expect(local.hand).toEqual([]);
		expect(local.card_count).toBe(0);
		expect(win.state.is_over).toBeUndefined();
		expect(win.state.winner).toBeUndefined();
	});

	it("does not mutate the base state", () => {
		expect(base).toEqual(buildPreviewMatch(LOCAL, 1));
	});
});

describe("createPreviewDriver", () => {
	const base = buildPreviewMatch(LOCAL, 1);
	const steps = buildPreviewSteps(base, LOCAL);

	beforeEach(() => {
		vi.useFakeTimers();
	});
	afterEach(() => {
		vi.useRealTimers();
	});

	function setup() {
		const fake = fakeHandle();
		const kinds: string[] = [];
		const driver = createPreviewDriver({
			handle: fake.handle,
			base,
			steps,
			emitBeat: (beat) => fake.log.push(`beat:${beat.kind}`),
			onStep: (kind) => kinds.push(kind)
		});
		return { ...fake, kinds, driver };
	}

	it("waits each delay, then sets the state before the beats", () => {
		const { driver, log, kinds, states } = setup();
		driver.start();

		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS - 1);
		expect(log).toEqual([]);
		vi.advanceTimersByTime(1);
		expect(log).toEqual(["state", "beat:draw"]);
		expect(states[0]).toBe(steps[0].state);

		vi.advanceTimersByTime(PREVIEW_PLAY_DELAY_MS);
		expect(log).toEqual(["state", "beat:draw", "state", "beat:play"]);

		vi.advanceTimersByTime(PREVIEW_WIN_DELAY_MS);
		expect(kinds).toEqual(["draw", "play", "win"]);
		driver.stop();
	});

	it("reports the win once per loop", () => {
		const { driver, kinds } = setup();
		driver.start();
		const loop =
			PREVIEW_DRAW_DELAY_MS + PREVIEW_PLAY_DELAY_MS + PREVIEW_WIN_DELAY_MS + PREVIEW_LOOP_HOLD_MS;

		vi.advanceTimersByTime(loop * 2);
		expect(kinds.filter((kind) => kind === "win")).toHaveLength(2);
		driver.stop();
	});

	it("loops back to the base state after the win hold", () => {
		const { driver, states, kinds } = setup();
		driver.start();
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS + PREVIEW_PLAY_DELAY_MS + PREVIEW_WIN_DELAY_MS);
		expect(states).toHaveLength(3);

		vi.advanceTimersByTime(PREVIEW_LOOP_HOLD_MS);
		expect(states).toHaveLength(4);
		expect(states[3]).toBe(base);

		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS);
		expect(states[4]).toBe(steps[0].state);
		expect(kinds).toEqual(["draw", "play", "win", "draw"]);
		driver.stop();
	});

	it("holds while paused and resumes with the remaining delay", () => {
		const { driver, log } = setup();
		driver.start();
		vi.advanceTimersByTime(1000);
		driver.pause();

		vi.advanceTimersByTime(10_000);
		expect(log).toEqual([]);
		expect(vi.getTimerCount()).toBe(0);

		driver.resume();
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS - 1000 - 1);
		expect(log).toEqual([]);
		vi.advanceTimersByTime(1);
		expect(log).toEqual(["state", "beat:draw"]);
		driver.stop();
	});

	it("leaves no pending timer after stop", () => {
		const { driver, log } = setup();
		driver.start();
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS + 10);
		driver.stop();

		expect(vi.getTimerCount()).toBe(0);
		vi.advanceTimersByTime(60_000);
		expect(log).toEqual(["state", "beat:draw"]);
		driver.resume();
		expect(vi.getTimerCount()).toBe(0);
	});

	it("starts only once", () => {
		const { driver } = setup();
		driver.start();
		driver.start();

		expect(vi.getTimerCount()).toBe(1);
		driver.stop();
	});

	it("stops when the handle went inactive", () => {
		const fake = fakeHandle();
		const onInactive = vi.fn();
		const driver = createPreviewDriver({
			handle: fake.handle,
			base,
			steps,
			emitBeat: (beat) => fake.log.push(`beat:${beat.kind}`),
			onInactive
		});
		driver.start();
		fake.handle.active = false;

		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS);
		expect(fake.log).toEqual([]);
		expect(onInactive).toHaveBeenCalledTimes(1);
		expect(vi.getTimerCount()).toBe(0);

		driver.resume();
		driver.start();
		expect(vi.getTimerCount()).toBe(0);
	});

	it("uses injected timers", () => {
		const fake = fakeHandle();
		const pending = new Map<number, () => void>();
		let nextId = 1;
		const driver = createPreviewDriver({
			handle: fake.handle,
			base,
			steps,
			emitBeat: () => {},
			setTimer: (callback) => {
				pending.set(nextId, callback);
				return nextId++;
			},
			clearTimer: (id) => pending.delete(id as number)
		});
		driver.start();
		expect(pending.size).toBe(1);

		driver.stop();
		expect(pending.size).toBe(0);
	});
});
