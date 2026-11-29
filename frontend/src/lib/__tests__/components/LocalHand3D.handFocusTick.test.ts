// Scrolling the hand should sound like stepping the settings slider: one tick
// per card the player moves across. These pin the three cases that must stay
// quiet — mount, a server reorder — and the sweep counts.

import { describe, it, expect, vi, afterEach, beforeEach } from "vitest";
import { tick } from "svelte";
import MockThrelte from "./MockThrelte.svelte";
import MockThrelteInteractiveMesh from "./MockThrelteInteractiveMesh.svelte";

vi.mock("@threlte/core", () => ({
	T: new Proxy(
		{},
		{ get: (_, key) => (key === "Mesh" ? MockThrelteInteractiveMesh : MockThrelte) }
	),
	useTask: vi.fn()
}));

vi.mock("@threlte/extras", () => ({
	HTML: MockThrelte
}));

vi.mock("$components/game/three/textures", () => ({
	loadTexture: vi.fn(() => new Promise(() => {}))
}));

import { render, cleanup, fireEvent } from "@testing-library/svelte";
import LocalHand3D from "$components/game/three/LocalHand3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import { computeHandLine } from "$components/game/layout/handLine";
import { CARD_WIDTH, EM_TO_WORLD } from "$components/game/three/units";
import { pointerMode } from "$components/game/layout/pointerMode.svelte";
import { SfxPlayer } from "$lib/audio/sfxPlayer";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { storeAudio } from "$stores/audio.svelte";
import type { ViewportInfo } from "$components/game/layout/seatLayout";
import type { GamePlayer, Card } from "$stores/game.svelte";

const narrowPortrait: ViewportInfo = { width: 390, height: 844, orientation: "portrait" };
const HAND_SIZE = 14;

function hand(order: number[] = []): GamePlayer {
	const ids = order.length > 0 ? order : Array.from({ length: HAND_SIZE }, (_, i) => i + 1);
	return {
		username: "me",
		card_count: ids.length,
		is_bot: false,
		hand: ids.map((id) => ({ id, type: "red", value: String(id % 10) }) as Card)
	} as unknown as GamePlayer;
}

function geometry() {
	return computeSceneGeometry(narrowPortrait, 0);
}

function mountHand(player: GamePlayer = hand()) {
	const { rig, placement } = geometry();
	const bus = new CardBus();
	const registry = new CardRegistry();
	const context = new Map<any, any>([
		[CARD_BUS_KEY, bus],
		[CARD_REGISTRY_KEY, registry]
	]);
	const result = render(LocalHand3D, {
		props: {
			rig,
			viewport: narrowPortrait,
			placement,
			selectedId: null as number | null,
			onSelectionChange: vi.fn(),
			onPlay: vi.fn(),
			player
		},
		context
	});
	return { ...result, bus, registry, rig, placement };
}

/** Screen pixels that pan the row by one card's slot spacing. */
function pixelsPerCard(): number {
	const { rig, placement } = geometry();
	const handEmToWorld = EM_TO_WORLD * placement.handScale;
	const maxHalfSpanEm = (rig.halfWidth - (CARD_WIDTH * placement.handScale) / 2) / handEmToWorld;
	const spacingEm = computeHandLine(HAND_SIZE, maxHalfSpanEm, 0).spacingEm;
	return (spacingEm * handEmToWorld) / ((2 * rig.halfWidth) / narrowPortrait.width);
}

function playSfxSpy() {
	return vi.spyOn(storeAudio, "playSfx").mockImplementation(() => {});
}

describe("LocalHand3D hand focus tick", () => {
	beforeEach(() => {
		pointerMode.canHover = true;
	});

	afterEach(() => {
		cleanup();
		fireEvent.pointerUp(window);
		pointerMode.canHover = false;
		vi.restoreAllMocks();
	});

	it("plays nothing when the row mounts", async () => {
		const playSfx = playSfxSpy();
		mountHand();
		await tick();
		await tick();

		expect(playSfx).not.toHaveBeenCalled();
	});

	it("plays one tick per card a wheel burst sweeps across", async () => {
		const playSfx = playSfxSpy();
		mountHand();
		await tick();
		await tick();

		window.dispatchEvent(new WheelEvent("wheel", { deltaY: 180 }));

		expect(playSfx).toHaveBeenCalledTimes(3);
		expect(playSfx).toHaveBeenCalledWith("sfx.ui.tick");
	});

	it("plays nothing when a state update reorders the hand", async () => {
		const playSfx = playSfxSpy();
		const reordered = [14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1];
		const { rerender } = mountHand();
		await tick();

		await rerender({ player: hand(reordered) });
		await tick();
		await tick();

		expect(playSfx).not.toHaveBeenCalled();
	});

	it("plays one tick per card a drag sweep crosses", async () => {
		pointerMode.canHover = false;
		const playSfx = playSfxSpy();
		mountHand();
		await tick();
		await tick();

		const zone = document.querySelector("[data-hand-zone]")!;
		await fireEvent.pointerDown(zone, { clientX: 200, clientY: 700, button: 0 });

		const perCard = pixelsPerCard();
		for (let step = 1; step <= 3; step++) {
			await fireEvent.pointerMove(window, {
				clientX: 200 - step * perCard * 1.02,
				clientY: 700
			});
		}
		// A fourth move that stays inside the same card is not a boundary.
		await fireEvent.pointerMove(window, {
			clientX: 200 - 3.3 * perCard,
			clientY: 700
		});

		expect(playSfx).toHaveBeenCalledTimes(3);
		expect(playSfx).toHaveBeenCalledWith("sfx.ui.tick");
	});

	it("plays nothing when the player is muted", async () => {
		const started = vi.spyOn(SfxPlayer.prototype, "playSfx").mockImplementation(() => true);
		storeAudio.setSfxVolume(0);
		try {
			mountHand();
			await tick();
			await tick();

			window.dispatchEvent(new WheelEvent("wheel", { deltaY: 180 }));

			expect(started).not.toHaveBeenCalled();
		} finally {
			storeAudio.setSfxVolume(0.8);
		}
	});
});
