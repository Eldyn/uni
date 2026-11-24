// The hand's layout effect both writes a card's pose and measures it to decide
// whether the card has to move. Reading the pose through the reactive proxy
// subscribed the effect to its own output, so every frame a displacement tween
// wrote, the effect re-ran, killed that tween and started a new one from the
// current position. The row never settled along its own easing, and any other
// owner writing the same card id was answered by a fresh tween on every frame.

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
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import type { ViewportInfo } from "$components/game/layout/seatLayout";
import type { GamePlayer } from "$stores/game.svelte";

const tallPortrait: ViewportInfo = { width: 390, height: 844, orientation: "portrait" };
const shortPortrait: ViewportInfo = { width: 390, height: 744, orientation: "portrait" };
const midPortrait: ViewportInfo = { width: 390, height: 800, orientation: "portrait" };

const oneCard: GamePlayer = {
	username: "me",
	card_count: 1,
	is_bot: false,
	hand: [{ id: 1, type: "red", value: "5" }]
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
		player: oneCard
	};
}

describe("LocalHand3D with a moving pose", () => {
	beforeEach(() => {
		gsap.ticker.lagSmoothing(false);
	});

	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
	});

	it("keeps its displacement tween while the tween itself moves the card", async () => {
		const bus = new CardBus();
		const registry = new CardRegistry();
		const context = new Map<any, any>([
			[CARD_BUS_KEY, bus],
			[CARD_REGISTRY_KEY, registry]
		]);

		const { rerender } = render(LocalHand3D, {
			props: propsFor(tallPortrait),
			context
		});
		await tick();
		await tick();

		const pose = registry.getPose("1")!;
		expect(pose).toBeDefined();

		rerender(propsFor(shortPortrait));
		await tick();
		await tick();

		const moving = gsap.getTweensOf(pose)[0];
		expect(moving).toBeDefined();

		// A tween writes straight to the pose props every frame; the layout must
		// not read that as a layout change and restart the ride.
		pose.z = pose.z - 0.05;
		await tick();

		expect(gsap.getTweensOf(pose)[0]).toBe(moving);
	});

	it("aims the tween at the new slot and re-corrects on a later change", async () => {
		const bus = new CardBus();
		const registry = new CardRegistry();
		const context = new Map<any, any>([
			[CARD_BUS_KEY, bus],
			[CARD_REGISTRY_KEY, registry]
		]);

		const { rerender } = render(LocalHand3D, {
			props: propsFor(tallPortrait),
			context
		});
		await tick();
		await tick();

		rerender(propsFor(shortPortrait));
		await tick();
		await tick();

		const pose = registry.getPose("1")!;
		const moving = gsap.getTweensOf(pose)[0];
		expect(moving).toBeDefined();
		expect(moving.vars.z).toBeCloseTo(computeSceneGeometry(shortPortrait, 0).placement.localSeatZ);

		// A second reactive change still re-corrects from wherever the ride is.
		// A third height, not the tall one back: the ride has barely moved yet,
		// so returning to its start would leave nothing to correct.
		rerender(propsFor(midPortrait));
		await tick();
		await tick();

		const next = gsap.getTweensOf(pose)[0];
		expect(next).not.toBe(moving);
		expect(next.vars.z).toBeCloseTo(computeSceneGeometry(midPortrait, 0).placement.localSeatZ);
	});
});
