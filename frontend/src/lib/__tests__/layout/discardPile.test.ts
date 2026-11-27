import { describe, it, expect } from "vitest";

import {
	appendDiscard,
	cardLayerDepthFactor,
	discardCardOffset,
	discardEntryFor,
	discardStackZ,
	discardStepFor,
	DISCARD_CAP,
	DISCARD_STACK_STEP,
	MAX_DISCARD_HEIGHT,
	MIN_DISCARD_STEP,
	MAX_ROTATION_DEG,
	paintTopWild,
	previewDiscardLanding,
	visiblePile,
	type DiscardEntry
} from "$components/game/layout/discardPile";
import { MAX_CARD_LAYER_OFFSET } from "$components/game/three/cardLayerDepth";
import { EM_TO_WORLD } from "$components/game/three/units";
import type { Card } from "$stores/game.svelte";

function card(id: number): Card {
	return { id, type: "red", value: "5" };
}

function wild(id: number): Card {
	return { id, type: "white", value: "jolly" };
}

describe("discardEntryFor", () => {
	it("gives a stable rotation and jitter for the same card id + seq", () => {
		const a = discardEntryFor(card(42), 7);
		const b = discardEntryFor(card(42), 7);
		expect(a.rotationDeg).toBe(b.rotationDeg);
		expect(a.jitter).toEqual(b.jitter);
	});

	it("scatters the same card differently when it cycles back through the pile", () => {
		const first = discardEntryFor(card(42), 1);
		const again = discardEntryFor(card(42), 2);
		expect(first.rotationDeg).not.toBe(again.rotationDeg);
	});

	it("keeps rotation within the scatter bound", () => {
		for (let id = 0; id < 50; id++) {
			expect(Math.abs(discardEntryFor(card(id)).rotationDeg)).toBeLessThanOrEqual(MAX_ROTATION_DEG);
		}
	});
});

describe("appendDiscard", () => {
	it("appends a new top card, keeping the input untouched", () => {
		const history: DiscardEntry[] = [];
		const next = appendDiscard(history, card(1));
		expect(history).toEqual([]);
		expect(next).toHaveLength(1);
		expect(next[0].card.id).toBe(1);
	});

	it("ignores a re-reveal of the current top card", () => {
		let history = appendDiscard([], card(1));
		history = appendDiscard(history, card(1));
		expect(history).toHaveLength(1);
	});

	it("evicts the oldest first once the cap is exceeded", () => {
		let history: DiscardEntry[] = [];
		for (let id = 0; id < DISCARD_CAP + 5; id++) {
			history = appendDiscard(history, card(id));
		}
		expect(history).toHaveLength(DISCARD_CAP);
		// oldest five (ids 0..4) fell off the front; newest is on the end
		expect(history[0].card.id).toBe(5);
		expect(history[history.length - 1].card.id).toBe(DISCARD_CAP + 4);
	});

	it("gives every entry a monotonically increasing seq, even for recycled ids", () => {
		let history = appendDiscard([], card(1));
		history = appendDiscard(history, card(2));
		// id 1 recycled back out of the reshuffled draw pile
		history = appendDiscard(history, card(1));
		expect(history.map((e) => e.seq)).toEqual([1, 2, 3]);
	});

	it("keeps seq growing across cap evictions (never reuses a live seq)", () => {
		let history: DiscardEntry[] = [];
		for (let id = 0; id < 10; id++) history = appendDiscard(history, card(id), 3);
		const seqs = history.map((e) => e.seq);
		expect(new Set(seqs).size).toBe(seqs.length);
		expect(seqs).toEqual([...seqs].sort((a, b) => a - b));
	});

	it("respects a custom cap", () => {
		let history: DiscardEntry[] = [];
		for (let id = 0; id < 10; id++) history = appendDiscard(history, card(id), 3);
		expect(history).toHaveLength(3);
		expect(history.map((e) => e.card.id)).toEqual([7, 8, 9]);
	});
});

describe("paintTopWild", () => {
	it("records the chosen color on a wild sitting on top", () => {
		const history = paintTopWild(appendDiscard([], wild(1)), "green");
		expect(history[0].wildColor).toBe("green");
	});

	it("leaves the color once the wild is buried, rather than following the table", () => {
		let history = paintTopWild(appendDiscard([], wild(1)), "green");
		history = appendDiscard(history, card(2));
		history = paintTopWild(history, "red");
		expect(history[0].wildColor).toBe("green");
		expect(history[1].wildColor).toBeUndefined();
	});

	it("treats white as no choice at all", () => {
		const history = paintTopWild(appendDiscard([], wild(1)), "white");
		expect(history[0].wildColor).toBeUndefined();
	});

	it("never paints a colored card", () => {
		const history = appendDiscard([], card(1));
		expect(paintTopWild(history, "green")).toBe(history);
	});

	it("returns the same array when there is nothing to change", () => {
		const history = paintTopWild(appendDiscard([], wild(1)), "green");
		expect(paintTopWild(history, "green")).toBe(history);
		expect(paintTopWild([], "green")).toEqual([]);
	});
});

describe("visiblePile", () => {
	it("drops the entries a hand is holding", () => {
		const history = [discardEntryFor(card(1), 0), discardEntryFor(card(2), 1)];
		expect(visiblePile(history, new Set(["1"])).map((e) => e.card.id)).toEqual([2]);
	});

	it("keeps the history when no id is held", () => {
		const history = [discardEntryFor(card(1), 0)];
		expect(visiblePile(history, new Set())).toBe(history);
	});

	it("lands a play at the depth the filtered stack renders", () => {
		// [A, B] with A back in a hand: the pile stacks only [B], so C lands at
		// index 1 of two. The raw history would promise index 2 of three.
		const held = new Set(["1"]);
		const history = [discardEntryFor(card(1), 0), discardEntryFor(card(2), 1)];
		const rendered = visiblePile(appendDiscard(history, card(3)), held);
		const { z } = previewDiscardLanding(visiblePile(history, held), card(3));

		expect(rendered.map((e) => e.card.id)).toEqual([2, 3]);
		expect(z).toBeCloseTo(discardStackZ(rendered.length - 1, rendered.length));
		expect(z).not.toBeCloseTo(previewDiscardLanding(history, card(3)).z);
	});

	it("takes the landing seq from the raw top when that top is held", () => {
		// Raw [A seq 5, B seq 9] with B held: the pile shows [A], but the next
		// append numbers off B, so the preview must too.
		const held = new Set(["2"]);
		const history = [discardEntryFor(card(1), 5), discardEntryFor(card(2), 9)];
		const rawLast = history[history.length - 1];
		const appended = appendDiscard(history, card(3));

		const { entry } = previewDiscardLanding(visiblePile(history, held), card(3), rawLast);

		expect(entry).toEqual(appended[appended.length - 1]);
	});

	it("previews no new entry when the played id is the held raw top", () => {
		const held = new Set(["2"]);
		const history = [discardEntryFor(card(1), 5), discardEntryFor(card(2), 9)];
		const rawLast = history[history.length - 1];

		const { entry } = previewDiscardLanding(visiblePile(history, held), card(2), rawLast);

		expect(appendDiscard(history, card(2))).toBe(history);
		expect(entry).toBe(rawLast);
	});
});

describe("discardStepFor", () => {
	it("uses the comfortable step until the height budget is reached", () => {
		expect(discardStepFor(1)).toBeCloseTo(DISCARD_STACK_STEP);
		// MAX_DISCARD_HEIGHT / 24 == DISCARD_STACK_STEP, so 24 is the last
		// uncompressed pile.
		expect(discardStepFor(24)).toBeCloseTo(DISCARD_STACK_STEP);
	});

	it("compresses above the budget, floored at the precision limit", () => {
		expect(discardStepFor(60)).toBeCloseTo(MAX_DISCARD_HEIGHT / 60);
		// 0.6 / 150 == MIN_DISCARD_STEP; larger piles hold the floor.
		expect(discardStepFor(150)).toBeCloseTo(MIN_DISCARD_STEP);
		expect(discardStepFor(1000)).toBe(MIN_DISCARD_STEP);
	});

	it("never drops below the precision floor, for any pile size", () => {
		for (const total of [1, 24, 25, 60, 150, 1000, 100000]) {
			expect(discardStepFor(total)).toBeGreaterThanOrEqual(MIN_DISCARD_STEP);
		}
	});
});

describe("pile card layer depth", () => {
	it("keeps a card's deepest layer below the next card's base, with margin", () => {
		// The white border is the highest layer. At a fixed 0.007 it passed
		// through the face of the card above once the compressed step fell below
		// it; the factor must keep it inside half a step at every pile size.
		for (let size = 1; size <= 160; size++) {
			const step = discardStepFor(size);
			expect(MAX_CARD_LAYER_OFFSET * cardLayerDepthFactor(step)).toBeLessThan(step / 2);
		}
	});

	it("uses full layer offsets outside the pile", () => {
		expect(cardLayerDepthFactor()).toBe(1);
		expect(MAX_CARD_LAYER_OFFSET * cardLayerDepthFactor()).toBeCloseTo(0.007);
	});

	it("tracks the compression and floors with the pile step", () => {
		expect(cardLayerDepthFactor(discardStepFor(1))).toBeCloseTo(1);
		expect(cardLayerDepthFactor(discardStepFor(24))).toBeCloseTo(1);
		expect(cardLayerDepthFactor(discardStepFor(25))).toBeCloseTo(0.96);
		expect(cardLayerDepthFactor(discardStepFor(60))).toBeCloseTo(0.4);
		expect(cardLayerDepthFactor(discardStepFor(150))).toBeCloseTo(0.2);
		expect(cardLayerDepthFactor(MIN_DISCARD_STEP)).toBeCloseTo(0.2);
	});
});

describe("discardCardOffset", () => {
	it("scales the jitter offset by the pile's card scale", () => {
		const entry = discardEntryFor(card(1), 0);
		const full = discardCardOffset(0, 0, entry, 1);
		const half = discardCardOffset(0, 0, entry, 0.5);
		expect(half.x).toBeCloseTo(full.x * 0.5, 10);
		expect(half.z).toBeCloseTo(full.z * 0.5, 10);
	});

	it("adds the offset on top of the pile's own center", () => {
		const entry = discardEntryFor(card(1), 0);
		const offset = discardCardOffset(2, -3, entry, 1);
		expect(offset.x).toBeCloseTo(2 + entry.jitter[0] * EM_TO_WORLD, 10);
		expect(offset.z).toBeCloseTo(-3 + entry.jitter[1] * EM_TO_WORLD, 10);
	});
});

describe("discardStackZ", () => {
	it("gives every card its own depth, at any pile size", () => {
		// Regression: cards used to be collapsed onto a shared bottom tier past a
		// 20-card cap. Multiple planes at one Y render as dense Z-fighting stripes
		// across the pile, so no two indices may ever share a depth.
		for (const total of [1, 10, 20, 30, 60, 150, DISCARD_CAP, 1000]) {
			const seen = new Set<number>();
			for (let i = 0; i < total; i++) {
				const y = discardStackZ(i, total);
				expect(seen.has(y)).toBe(false);
				seen.add(y);
			}
		}
	});

	it("is strictly increasing with index", () => {
		const total = 60;
		for (let i = 0; i < total - 1; i++) {
			expect(discardStackZ(i + 1, total)).toBeGreaterThan(discardStackZ(i, total));
		}
	});

	it("bounds the pile height by compressing, not by truncating", () => {
		// 30 cards would be 0.75 at the comfortable step; compression fits it in
		// the budget while still giving all 30 cards distinct depths.
		const total = 30;
		expect(discardStackZ(total - 1, total)).toBeLessThanOrEqual(MAX_DISCARD_HEIGHT + 1e-9);
		expect(discardStackZ(total - 1, total)).toBeGreaterThan(0);
	});

	it("does not grow past the budget until the step floors", () => {
		const total = 150;
		expect(discardStackZ(total - 1, total)).toBeLessThanOrEqual(MAX_DISCARD_HEIGHT + 1e-9);
		// Past the floor the pile must grow again rather than lose cards.
		expect(discardStackZ(999, 1000)).toBeGreaterThan(0);
	});
});
