// A card id can sit in the client discard history and in a hand at once: card
// ids recycle on a reshuffle, the history outlives a state reset, and the shop
// preview's loop returns the card it just played to the hand. The pile and the
// hand share one registry entry per id, so both claiming it dragged the card
// between the stack and the hand on every layout pass. A held id belongs to
// the hand.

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
import {
	appendDiscard,
	discardEntryFor,
	discardStackZ,
	previewDiscardLanding,
	visiblePile
} from "$components/game/layout/discardPile";
import { heldCardIds, resolvePovPlayer } from "$components/game/layout/spectatorPov";
import { storeSpectator } from "$stores/spectator.svelte";
import { storeGame, type Card, type GameState } from "$stores/game.svelte";

const pileCard = { id: 11, type: "blue", value: "4" } as Card;
const handCard = { id: 12, type: "blue", value: "9" } as Card;
const playedCard = { id: 13, type: "blue", value: "6" } as Card;
const handPose: [number, number, number] = [9, 9, 9];

function previewWith(hand: Card[]): GameState {
	return {
		active_type: "blue",
		current_turn: "me",
		play_direction: 1,
		top_card: pileCard,
		players: [{ username: "me", card_count: hand.length, hand, is_bot: false }],
		pending_draws: 0,
		pendingPlayDrawn: null,
		draw_pile_size: 10,
		discard_pile_size: 1
	} as GameState;
}

function previewWithHands(hands: Record<string, Card[]>): GameState {
	return {
		...previewWith([]),
		players: Object.entries(hands).map(([username, hand]) => ({
			username,
			card_count: hand.length,
			hand,
			is_bot: false
		}))
	} as GameState;
}

/** The held ids exactly as DiscardPile3D and the flight anchors resolve them. */
function povHeldIds(state: GameState): Set<string> {
	return heldCardIds(
		resolvePovPlayer(
			storeGame.localPlayer,
			storeGame.isSpectator,
			state.players,
			storeSpectator.viewedUsername,
			state.current_turn
		)
	);
}

function registryOwnedByHand() {
	const registry = new CardRegistry();
	registry.ensureEntry("12", {
		x: handPose[0],
		y: handPose[1],
		z: handPose[2],
		spinDeg: 0,
		flipDeg: 0,
		scale: 1,
		turned: false,
		opacity: 1
	});
	registry.setPoseProvider("12", () => handPose);
	return registry;
}

const placement = computeSceneGeometry(
	{ width: 1920, height: 1080, orientation: "landscape" },
	2
).placement;

describe("DiscardPile3D with a history card back in a hand", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
		storeGame.endPreview();
	});

	it("leaves the card's pose to the hand", async () => {
		expect(storeGame.beginPreview(previewWith([handCard]))).toBe(true);
		const registry = registryOwnedByHand();
		const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);

		render(DiscardPile3D, {
			props: { history: [discardEntryFor(pileCard, 0), discardEntryFor(handCard, 1)], placement },
			context
		});
		await tick();
		await tick();
		registry.applyIdlePoseIfNotInTransit("12");

		const pose = registry.getPose("12")!;
		expect([pose.x, pose.y, pose.z]).toEqual(handPose);
		expect(registry.getPose("11")).toBeDefined();
	});

	it("lands a play at the depth the filtered pile renders", async () => {
		const state = previewWith([handCard]);
		expect(storeGame.beginPreview(state)).toBe(true);
		const history = [discardEntryFor(pileCard, 0), discardEntryFor(handCard, 1)];
		const { z } = previewDiscardLanding(visiblePile(history, povHeldIds(state)), playedCard);

		const registry = new CardRegistry();
		const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);
		render(DiscardPile3D, {
			props: { history: appendDiscard(history, playedCard), placement },
			context
		});
		await tick();
		await tick();

		expect(registry.getPose("13")!.y).toBeCloseTo(z);
	});

	it("claims the entry again when the card leaves the hand", async () => {
		expect(storeGame.beginPreview(previewWith([handCard]))).toBe(true);
		const registry = registryOwnedByHand();
		const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);

		render(DiscardPile3D, {
			props: { history: [discardEntryFor(pileCard, 0), discardEntryFor(handCard, 1)], placement },
			context
		});
		await tick();
		await tick();
		expect([registry.getPose("12")!.x, registry.getPose("12")!.z]).toEqual([
			handPose[0],
			handPose[2]
		]);

		expect(storeGame.setPreviewState(previewWith([]))).toBe(true);
		await tick();
		await tick();

		expect(registry.activeFlights.filter((f) => f.id === "12")).toHaveLength(1);
		const pose = registry.getPose("12")!;
		expect(pose.y).toBeCloseTo(discardStackZ(1, 2));
		expect([pose.x, pose.z]).not.toEqual([handPose[0], handPose[2]]);
	});

	it("keeps a card that only another player's hand holds", async () => {
		expect(storeGame.beginPreview(previewWithHands({ me: [], other: [handCard] }))).toBe(true);
		const registry = new CardRegistry();
		const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);

		render(DiscardPile3D, {
			props: { history: [discardEntryFor(pileCard, 0), discardEntryFor(handCard, 1)], placement },
			context
		});
		await tick();
		await tick();

		const pose = registry.getPose("12")!;
		expect(pose).toBeDefined();
		expect(pose.y).toBeCloseTo(discardStackZ(1, 2));
	});

	it("still claims a history card no hand holds (over-filtering guard)", async () => {
		expect(storeGame.beginPreview(previewWith([]))).toBe(true);
		const registry = registryOwnedByHand();
		const context = new Map<any, any>([[CARD_REGISTRY_KEY, registry]]);

		render(DiscardPile3D, {
			props: { history: [discardEntryFor(pileCard, 0), discardEntryFor(handCard, 1)], placement },
			context
		});
		await tick();
		await tick();
		registry.applyIdlePoseIfNotInTransit("12");

		const pose = registry.getPose("12")!;
		expect([pose.x, pose.y, pose.z]).not.toEqual(handPose);
	});
});
