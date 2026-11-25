// A card id can sit in the raw discard history and in a hand at once: card ids
// recycle on a reshuffle, the history outlives a state reset, and the shop
// preview's loop returns the card it just played to the hand. The hand's
// unmount cleanup must ask the pile what it really shows, not what the raw
// history remembers, or a held id counts as "reached the pile" and the hand
// leaves its registry entry behind.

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
import LocalHand3D from "$components/game/three/LocalHand3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import { discardEntryFor } from "$components/game/layout/discardPile";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import type { GamePlayer } from "$stores/game.svelte";
import type { Card } from "$stores/game.svelte";

const landscape = computeSceneGeometry({ width: 1920, height: 1080, orientation: "landscape" }, 0);

const heldCard = { id: 1, type: "red", value: "5" } as Card;
const otherCard = { id: 2, type: "blue", value: "skip" } as Card;

function playerWith(hand: Card[]): GamePlayer {
	return { username: "me", card_count: hand.length, is_bot: false, hand } as unknown as GamePlayer;
}

function propsFor(hand: Card[]) {
	return {
		rig: landscape.rig,
		viewport: landscape.viewport,
		placement: landscape.placement,
		selectedId: null as number | null,
		onSelectionChange: vi.fn(),
		onPlay: vi.fn(),
		player: playerWith(hand)
	};
}

function contextFor(bus: CardBus, registry: CardRegistry) {
	return new Map<any, any>([
		[CARD_BUS_KEY, bus],
		[CARD_REGISTRY_KEY, registry]
	]);
}

describe("LocalHand3D registry hygiene", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
	});

	it("removes a held id's entry on unmount when the raw history still holds it", async () => {
		const bus = new CardBus();
		const registry = new CardRegistry();
		bus.discardHistory = [discardEntryFor(heldCard, 0)];

		render(LocalHand3D, { props: propsFor([heldCard]), context: contextFor(bus, registry) });
		await tick();
		await tick();

		expect(registry.getPose("1")).toBeDefined();
		expect(registry.isInTransit("1")).toBe(false);

		cleanup();

		expect(registry.getPose("1")).toBeUndefined();
		expect(registry.activeFlights.some((f) => f.id === "1")).toBe(false);
	});

	it("keeps the entry of a card that really reached the pile", async () => {
		const bus = new CardBus();
		const registry = new CardRegistry();
		const { rerender } = render(LocalHand3D, {
			props: propsFor([heldCard, otherCard]),
			context: contextFor(bus, registry)
		});
		await tick();
		await tick();

		expect(registry.getPose("2")).toBeDefined();

		bus.discardHistory = [discardEntryFor(otherCard, 0)];
		rerender(propsFor([heldCard]));
		await tick();
		await tick();

		expect(registry.getPose("2")).toBeDefined();
	});
});
