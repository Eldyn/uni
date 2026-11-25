// A reconnect rebuilds the whole discard history: new entry objects, the same
// card ids and the same seeds. The pile must not rebuild a face or a
// decoration for a card that did not move.

import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import { tick } from "svelte";
import MockThrelte from "./MockThrelte.svelte";
import { resetCounts, flushTotal } from "./turnFlushProbe";

vi.mock("@threlte/core", () => ({
	T: new Proxy({}, { get: () => MockThrelte }),
	useTask: vi.fn()
}));

vi.mock("@threlte/extras", () => ({
	HTML: MockThrelte
}));

vi.mock("$components/game/three/textures", () => ({
	loadTexture: vi.fn(() => new Promise(() => {}))
}));

import { render, cleanup } from "@testing-library/svelte";
import DiscardPile3D from "$components/game/three/DiscardPile3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { discardEntryFor, type DiscardEntry } from "$components/game/layout/discardPile";
import { storeGame, type Card, type GameState } from "$stores/game.svelte";

function card(id: number): Card {
	return { id, type: "blue", value: "4" } as Card;
}

const pileEntries = Array.from({ length: 8 }, (_, i) => discardEntryFor(card(101 + i), i));

const placement = computeSceneGeometry(
	{ width: 1920, height: 1080, orientation: "landscape" },
	2
).placement;

function state(): GameState {
	return {
		active_type: "blue",
		current_turn: "me",
		play_direction: 1,
		top_card: card(101),
		players: [{ username: "me", card_count: 0, hand: [], is_bot: false }],
		pending_draws: 0,
		pendingPlayDrawn: null,
		draw_pile_size: 10,
		discard_pile_size: 1
	} as GameState;
}

function copyOf(entries: DiscardEntry[]): DiscardEntry[] {
	return entries.map((entry) => ({ ...entry, card: { ...entry.card } }));
}

describe("DiscardPile3D across a reconnect", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
		storeGame.endPreview();
	});

	it("rebuilds nothing when the history repeats itself", async () => {
		expect(storeGame.beginPreview(state())).toBe(true);
		const registry = new CardRegistry();
		const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);
		const { rerender } = render(DiscardPile3D, {
			props: { history: pileEntries, placement },
			context
		});
		await tick();
		await tick();
		resetCounts();

		await rerender({ history: copyOf(pileEntries) });
		await tick();
		await tick();

		expect(flushTotal("metaBuilds")).toBe(0);
		expect(flushTotal("decorationWrites")).toBe(0);
		expect(flushTotal("poseSolves")).toBe(0);
		expect(flushTotal("layoutRuns")).toBe(0);
	});
});
