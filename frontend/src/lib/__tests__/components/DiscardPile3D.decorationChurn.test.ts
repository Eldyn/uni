// A discard re-lays out the whole pile. Every pile card shares one silhouette,
// one drop and one layer factor, so the decoration a pass publishes must be the
// SAME object for all of them — a fresh object for each card would churn every
// card's render handle for a value that did not change.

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

// The silhouette resolves at once: the shadow decoration is the one under test,
// so it must be present from the first pass. One shared texture object, because
// the identity is what the pile's spec memo keys on.
const SHADOW_TEXTURE = { uuid: "shadow-texture" };
vi.mock("$components/game/three/textures", () => ({
	loadTexture: vi.fn(() => Promise.resolve(SHADOW_TEXTURE)),
	loadSilhouette: vi.fn(() => Promise.resolve(SHADOW_TEXTURE))
}));

// The card tree itself is not this test's subject: CardView3D's own probe effect
// counts one run for each render handle, which is the number to watch.
vi.mock("$components/game/three/CardMesh3D.svelte", () => ({ default: MockThrelte }));

import { render, cleanup } from "@testing-library/svelte";
import DiscardPile3D from "$components/game/three/DiscardPile3D.svelte";
import AllCards3D from "$components/game/three/AllCards3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { discardEntryFor, type DiscardEntry } from "$components/game/layout/discardPile";
import { storeGame, type Card, type GameState } from "$stores/game.svelte";

function card(id: number): Card {
	return { id, type: "blue", value: "4" } as Card;
}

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

function pileOf(count: number): DiscardEntry[] {
	return Array.from({ length: count }, (_, i) => discardEntryFor(card(1000 + i), i));
}

async function settle(): Promise<void> {
	for (let i = 0; i < 4; i++) await tick();
}

async function mountPile(count: number) {
	expect(storeGame.beginPreview(state())).toBe(true);
	const registry = new CardRegistry();
	const context = new Map<unknown, unknown>([[CARD_REGISTRY_KEY, registry]]);
	// Every decoration the pile publishes, from mount on.
	const published: unknown[] = [];
	const publish = registry.setDecoration.bind(registry);
	vi.spyOn(registry, "setDecoration").mockImplementation((cardId, decoration) => {
		published.push(decoration?.shadow);
		publish(cardId, decoration);
	});
	const history = pileOf(count);
	const { rerender } = render(DiscardPile3D, { props: { history, placement }, context });
	render(AllCards3D, { context });
	await settle();
	await settle();
	resetCounts();
	return { registry, rerender, history, published };
}

describe("DiscardPile3D decoration churn", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
		storeGame.endPreview();
	});

	it("publishes one shared shadow spec for every pile card", async () => {
		const count = 8;
		const { rerender, history, published } = await mountPile(count);

		const next = [...history, discardEntryFor(card(2000), count)];
		await rerender({ history: next });
		await settle();

		// One silhouette, one drop and one layer factor: every pile card gets
		// the same spec object, whichever pass it was decorated in.
		const shadows = published.filter((shadow) => shadow !== undefined);
		expect(shadows.length).toBeGreaterThan(0);
		expect(new Set(shadows).size).toBe(1);
	});

	it("publishes nothing at a pile whose step no longer changes", async () => {
		// Past ~150 cards the compression floor holds the step, so a discard
		// adds a card without moving or re-decorating any card already there.
		const count = 150;
		const { rerender, history } = await mountPile(count);

		const next = [...history, discardEntryFor(card(2000), count)];
		await rerender({ history: next });
		await settle();

		// Only the new card's handle is built, so one decoration write and one
		// run for it, and none for the pile already on the table.
		expect(flushTotal("decorationWrites")).toBe(1);
		expect(flushTotal("cardViewRuns")).toBeLessThanOrEqual(2);
		expect(flushTotal("poseSolves")).toBeLessThanOrEqual(2);
	});
});
