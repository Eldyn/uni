import { describe, it, expect, vi, afterEach, beforeEach } from "vitest";
import type { Component } from "svelte";
import CountingThrelte from "./CountingThrelte.svelte";
import MockBillboard from "./MockBillboard.svelte";
import MockEntityModel from "./MockEntityModel.svelte";
import MockAllCards3D from "./MockAllCards3D.svelte";
import { setMountingName, resetCounts, snapshotCounts } from "./turnFlushProbe";

vi.mock("@threlte/core", () => {
	const cache = new Map<string | symbol, Component>();
	return {
		Canvas: CountingThrelte,
		T: new Proxy(
			{},
			{
				get: (_target, name) => {
					let wrapped = cache.get(name);
					if (!wrapped) {
						wrapped = ((anchor: unknown, props: unknown) => {
							setMountingName(String(name));
							return (CountingThrelte as unknown as (a: unknown, p: unknown) => unknown)(
								anchor,
								props
							);
						}) as unknown as Component;
						cache.set(name, wrapped);
					}
					return wrapped;
				}
			}
		),
		useTask: vi.fn(),
		useThrelte: () => ({
			scene: {},
			camera: { current: {} },
			invalidate: vi.fn(),
			renderer: { forceContextLoss: vi.fn() }
		})
	};
});

vi.mock("@threlte/extras", () => ({
	HTML: CountingThrelte,
	Billboard: MockBillboard,
	interactivity: vi.fn(),
	useInteractivity: () => ({ raycaster: { camera: null } })
}));

vi.mock("$components/game/three/rendererWarmup", () => ({
	warmRenderer: () => new Promise<void>(() => {})
}));

vi.mock("$components/game/three/cardFaceAtlas", async (importOriginal) => ({
	...(await importOriginal<typeof import("$components/game/three/cardFaceAtlas")>()),
	preloadCardArt: vi.fn(() => Promise.resolve())
}));

vi.mock("$components/game/three/AllCards3D.svelte", () => ({ default: MockAllCards3D }));
vi.mock("$components/game/three/EntityModel.svelte", () => ({ default: MockEntityModel }));

const loadCalls = vi.hoisted(() => ({ count: 0 }));
vi.mock("$components/game/three/avatarTexture", async (importOriginal) => ({
	...(await importOriginal<typeof import("$components/game/three/avatarTexture")>()),
	loadAvatarTexture: vi.fn(() => {
		loadCalls.count += 1;
		return new Promise(() => {});
	})
}));

vi.mock("$components/game/DrawStackIndicator.svelte", async () => {
	const { default: marker } = await import("./MockMarker.svelte");
	return { default: marker };
});
vi.mock("$components/game/AccessibleHandControls.svelte", async () => {
	const { default: marker } = await import("./MockMarker.svelte");
	return { default: marker };
});

vi.mock("$components/game/animation/matchEventController.svelte", () => ({
	createMatchEventBeatController: () => ({
		dispose: vi.fn(),
		syncState: vi.fn(),
		resetPendingWildRipple: vi.fn(),
		resetPlayLog: vi.fn(),
		settleBoardAnimations: vi.fn(),
		resetTurnMotion: vi.fn()
	})
}));
vi.mock("$components/game/animation/matchIntroController.svelte", () => ({
	createMatchIntroController: () => ({
		start: () => Promise.resolve(),
		skip: vi.fn(),
		dispose: vi.fn()
	})
}));

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import GameBoard from "$components/game/GameBoard.svelte";
import { storeGame, type GameState } from "$lib/stores/game.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { buildPreviewMatch } from "$lib/gamePreview/previewMatch";

const LOCAL = "previewer";

// INFO: a real snapshot builds every player, hand array and card object
//       afresh (game.svelte.ts `match_state` handler), so a JSON round trip
//       gives the same identity churn with the same values.
function freshSnapshot(base: GameState, currentTurn: string): GameState {
	const copy = JSON.parse(JSON.stringify(base)) as GameState;
	copy.current_turn = currentTurn;
	return copy;
}

async function settle(): Promise<void> {
	for (let i = 0; i < 6; i++) {
		await tick();
		flushSync();
	}
}

describe("GameBoard turn change", () => {
	beforeEach(() => {
		storeAuth.username = LOCAL;
	});

	afterEach(() => {
		cleanup();
		storeGame.state = null;
		storeAuth.username = "";
		resetCounts();
	});

	async function mountBoard(base: GameState) {
		storeGame.state = base;
		render(GameBoard, { context: new Map<unknown, unknown>(), props: {} });
		await settle();
		resetCounts();
	}

	// INFO: the board hit zones of the local hand still rebuild per snapshot
	//       (two writes per card); the scene geometry must not.
	it("leaves the camera, table planes and group transforms alone when a snapshot changes only the turn", async () => {
		const base = buildPreviewMatch(LOCAL);
		await mountBoard(base);
		const bots = base.players.filter((p) => p.username !== LOCAL).map((p) => p.username);

		for (const next of [bots[0], bots[1], LOCAL]) {
			resetCounts();
			storeGame.state = freshSnapshot(base, next);
			await settle();
			const writes = snapshotCounts();
			const sceneWrites = Object.keys(writes).filter(
				(key) =>
					key.startsWith("PerspectiveCamera.") ||
					key.startsWith("Group.") ||
					key.startsWith("BoxGeometry.")
			);
			expect(sceneWrites).toEqual([]);
			const total = Object.values(writes).reduce((sum, value) => sum + value, 0);
			expect(total).toBeLessThanOrEqual(2 * base.players[0].card_count);
		}
	});
});
