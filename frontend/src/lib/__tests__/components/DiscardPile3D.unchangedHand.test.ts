// A live match delivers a snapshot on every beat: a new player object, a new
// hand array and new card objects, with the same card ids. The pile must not
// re-register its whole stack for one of those, and must still re-sync the
// moment an id joins or leaves the hand.

import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import { tick } from "svelte";
import MockThrelte from "./MockThrelte.svelte";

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
import { discardEntryFor } from "$components/game/layout/discardPile";
import { heldCardIds } from "$components/game/layout/spectatorPov";
import { storeGame, type Card, type GameState, type GamePlayer } from "$stores/game.svelte";

function card(id: number): Card {
	return { id, type: "blue", value: "4" } as Card;
}

/** Sits in the pile history and in the POV hand at the same time. */
const heldInPile = card(12);
const handOnly = card(13);
const pileEntries = [
	...Array.from({ length: 8 }, (_, i) => discardEntryFor(card(101 + i), i)),
	discardEntryFor(heldInPile, 8)
];
const drawnByPile = pileEntries.length - 1;

const placement = computeSceneGeometry(
	{ width: 1920, height: 1080, orientation: "landscape" },
	2
).placement;

function state(hand: Card[]): GameState {
	return {
		active_type: "blue",
		current_turn: "me",
		play_direction: 1,
		top_card: card(101),
		players: [{ username: "me", card_count: hand.length, hand, is_bot: false }],
		pending_draws: 0,
		pendingPlayDrawn: null,
		draw_pile_size: 10,
		discard_pile_size: 1
	} as GameState;
}

function mount() {
	const registry = new CardRegistry();
	const decoration = vi.spyOn(registry, "setDecoration");
	const providers = vi.spyOn(registry, "setPoseProvider");
	const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);
	render(DiscardPile3D, { props: { history: pileEntries, placement }, context });
	return { registry, decoration, providers };
}

describe("DiscardPile3D across state updates", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
		storeGame.endPreview();
	});

	it("does no pile work for a repeated snapshot with an unchanged hand", async () => {
		expect(storeGame.beginPreview(state([heldInPile]))).toBe(true);
		const { decoration, providers } = mount();
		await tick();
		await tick();

		// The first run registers the drawn cards and leaves the held id alone.
		expect(decoration).toHaveBeenCalledTimes(drawnByPile);
		expect(providers).toHaveBeenCalledTimes(drawnByPile);
		for (const [id] of [...decoration.mock.calls, ...providers.mock.calls]) {
			expect(id).not.toBe(String(heldInPile.id));
		}
		decoration.mockClear();
		providers.mockClear();

		// Same ids, new objects — exactly what the next snapshot delivers.
		expect(storeGame.setPreviewState(state([{ ...heldInPile }]))).toBe(true);
		await tick();
		await tick();

		expect(decoration).not.toHaveBeenCalled();
		expect(providers).not.toHaveBeenCalled();
	});

	// INFO: the decoration itself is now only published when it moves, so the
	//       re-sync is observed through the pose providers, which are
	//       re-registered for every card the pile owns on each run.
	it("republishes the card that returns to the pile, and nothing else", async () => {
		expect(storeGame.beginPreview(state([heldInPile]))).toBe(true);
		const { decoration, providers } = mount();
		await tick();
		await tick();
		decoration.mockClear();
		providers.mockClear();

		// An id the pile does not own joins the hand: the pile itself is
		// unchanged, so it re-registers nothing.
		expect(storeGame.setPreviewState(state([heldInPile, handOnly]))).toBe(true);
		await tick();
		await tick();
		expect(providers).not.toHaveBeenCalled();
		expect(decoration).not.toHaveBeenCalled();

		// The hand empties, so the id it held returns to the pile: the whole
		// stack re-registers and the returning card's decoration is published.
		expect(storeGame.setPreviewState(state([]))).toBe(true);
		await tick();
		await tick();
		expect(providers).toHaveBeenCalledTimes(pileEntries.length);
		const published = decoration.mock.calls.map(([id]) => id);
		expect(published).toContain(String(heldInPile.id));
		expect(published).toHaveLength(1);
	});

	it("reuses the held-id set while the ids stay the same", () => {
		const playerWith = (hand: Card[]): GamePlayer => ({
			username: "me",
			card_count: hand.length,
			hand,
			is_bot: false
		});

		const first = heldCardIds(playerWith([card(1), card(2)]));
		expect(heldCardIds(playerWith([{ ...card(1) }, { ...card(2) }]))).toBe(first);
		expect(heldCardIds(playerWith([card(1)]))).not.toBe(first);
		expect(heldCardIds(playerWith([card(2), card(1)]))).not.toBe(first);
	});
});
