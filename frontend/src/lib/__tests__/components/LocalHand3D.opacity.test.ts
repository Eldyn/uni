// The hand row used to fade its cards out toward the screen edges, so most of
// a wide hand sat at partial opacity — invisible on bright art, obvious on
// dark custom art. Cards are now cut off by the screen edge instead, and this
// pins that a card's opacity never depends on where its slot sits or on how
// far the row has been panned.

import { describe, it, expect, vi, afterEach, beforeEach } from "vitest";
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
import { computeHandLine } from "$components/game/layout/handLine";
import { CARD_WIDTH, EM_TO_WORLD } from "$components/game/three/units";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import type { ViewportInfo } from "$components/game/layout/seatLayout";
import type { GamePlayer } from "$stores/game.svelte";

const narrowPortrait: ViewportInfo = { width: 390, height: 844, orientation: "portrait" };

const WIDE_HAND_SIZE = 14;

const wideHand: GamePlayer = {
	username: "me",
	card_count: WIDE_HAND_SIZE,
	is_bot: false,
	hand: Array.from({ length: WIDE_HAND_SIZE }, (_, i) => ({
		id: i + 1,
		type: "red",
		value: String(i % 10)
	}))
} as unknown as GamePlayer;

function propsFor(viewport: ViewportInfo) {
	const geometry = computeSceneGeometry(viewport, 0);
	return {
		rig: geometry.rig,
		viewport,
		placement: geometry.placement,
		selectedId: null as number | null,
		onSelectionChange: vi.fn(),
		onPlay: vi.fn(),
		player: wideHand
	};
}

function handLayout(viewport: ViewportInfo) {
	const geometry = computeSceneGeometry(viewport, 0);
	const handEmToWorld = EM_TO_WORLD * geometry.placement.handScale;
	const maxHalfSpanEm =
		(geometry.rig.halfWidth - (CARD_WIDTH * geometry.placement.handScale) / 2) / handEmToWorld;
	return {
		screenHalfSpanEm: geometry.rig.halfWidth / handEmToWorld,
		cardHalfWidthEm: CARD_WIDTH / EM_TO_WORLD / 2,
		line: computeHandLine(WIDE_HAND_SIZE, maxHalfSpanEm, 0)
	};
}

function opacities(registry: CardRegistry): number[] {
	return registry.activeFlights.map((handle) => handle.decoration?.opacity ?? 1);
}

describe("LocalHand3D card opacity", () => {
	beforeEach(() => {
		gsap.ticker.lagSmoothing(false);
	});

	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
	});

	it("renders the outermost card of an over-wide hand at full opacity", async () => {
		const { cardHalfWidthEm, line, screenHalfSpanEm } = handLayout(narrowPortrait);
		// Premise: this hand really does overflow and its end card really does
		// sit in the band the old fade used to dim.
		expect(line.maxScrollEm).toBeGreaterThan(0);
		const outerEdgeEm = Math.abs(line.slots[0].x) + cardHalfWidthEm;
		expect(outerEdgeEm).toBeGreaterThan(screenHalfSpanEm / 3);

		const bus = new CardBus();
		const registry = new CardRegistry();
		const context = new Map<any, any>([
			[CARD_BUS_KEY, bus],
			[CARD_REGISTRY_KEY, registry]
		]);

		render(LocalHand3D, { props: propsFor(narrowPortrait), context });
		await tick();
		await tick();

		const values = opacities(registry);
		expect(values).toHaveLength(WIDE_HAND_SIZE);
		for (const value of values) expect(value).toBe(1);
	});

	it("keeps full opacity after the row is panned", async () => {
		const { line } = handLayout(narrowPortrait);

		const bus = new CardBus();
		const registry = new CardRegistry();
		const context = new Map<any, any>([
			[CARD_BUS_KEY, bus],
			[CARD_REGISTRY_KEY, registry]
		]);

		render(LocalHand3D, { props: propsFor(narrowPortrait), context });
		await tick();
		await tick();

		expect(bus.localHandSnapshot.scrollEm).toBe(0);
		bus.setHandScrollRequest(line.maxScrollEm);
		await tick();
		await tick();

		// Premise: the request really panned this row's layout.
		expect(bus.localHandSnapshot.scrollEm).toBeCloseTo(line.maxScrollEm);

		const values = opacities(registry);
		expect(values).toHaveLength(WIDE_HAND_SIZE);
		for (const value of values) expect(value).toBe(1);
	});
});
