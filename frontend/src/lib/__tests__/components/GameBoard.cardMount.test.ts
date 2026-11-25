import { describe, it, expect, vi, afterEach, beforeEach } from "vitest";
import type { Component } from "svelte";
import CountingThrelte from "./CountingThrelte.svelte";
import MockBillboard from "./MockBillboard.svelte";
import MockEntityModel from "./MockEntityModel.svelte";
import CountingCardMesh from "./CountingCardMesh.svelte";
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

vi.mock("$components/game/three/CardMesh3D.svelte", () => ({ default: CountingCardMesh }));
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

// INFO: AllCards3D is the real one here; CardMesh3D is a counter, so one
//       `mount` is one mesh built and one `<prop>` is one prop effect re-run.
describe("GameBoard card meshes", () => {
	beforeEach(() => {
		storeAuth.username = LOCAL;
	});
	afterEach(() => {
		cleanup();
		storeGame.state = null;
		storeAuth.username = "";
		resetCounts();
	});

	async function applyAndCount(base: GameState, mutate: (g: GameState) => void) {
		const next = freshSnapshot(base, base.current_turn);
		mutate(next);
		resetCounts();
		storeGame.state = next;
		await settle();
		const meshCounts = Object.fromEntries(
			Object.entries(snapshotCounts()).filter(([key]) => key.startsWith("CardMesh3D."))
		);
		return { next, meshCounts };
	}

	async function mountBoard(base: GameState) {
		storeGame.state = base;
		render(GameBoard, { context: new Map<unknown, unknown>(), props: {} });
		await settle();
	}

	it("builds no mesh and rewrites no card prop when a snapshot repeats the same cards", async () => {
		const base = buildPreviewMatch(LOCAL);
		await mountBoard(base);
		const { meshCounts } = await applyAndCount(base, () => {});
		expect(meshCounts).toEqual({});
	});

	it("builds one mesh for one added card and leaves the others' pose and card alone", async () => {
		const base = buildPreviewMatch(LOCAL);
		await mountBoard(base);
		const bot = base.players.find((p) => p.username !== LOCAL)!.username;
		const { meshCounts } = await applyAndCount(base, (g) => {
			g.players.find((p) => p.username === bot)!.card_count += 1;
		});
		expect(meshCounts["CardMesh3D.mount"]).toBe(1);
		expect(meshCounts["CardMesh3D.card"]).toBeUndefined();
		expect(meshCounts["CardMesh3D.position"]).toBeUndefined();
	});

	it("builds no mesh when a hand card is played", async () => {
		const base = buildPreviewMatch(LOCAL);
		await mountBoard(base);
		const { meshCounts } = await applyAndCount(base, (g) => {
			const me = g.players.find((p) => p.username === LOCAL)!;
			const [played, ...rest] = me.hand!;
			me.hand = rest;
			me.card_count -= 1;
			g.top_card = played;
			g.discard_pile_size += 1;
		});
		expect(meshCounts["CardMesh3D.mount"]).toBeUndefined();
		expect(meshCounts["CardMesh3D.card"]).toBeUndefined();
	});

	it("still pushes a changed card to its mesh", async () => {
		const base = buildPreviewMatch(LOCAL);
		await mountBoard(base);
		const { meshCounts } = await applyAndCount(base, (g) => {
			const me = g.players.find((p) => p.username === LOCAL)!;
			me.hand![0] = { ...me.hand![0], value: me.hand![0].value === "1" ? "2" : "1" } as never;
		});
		expect(meshCounts["CardMesh3D.card"]).toBe(1);
		expect(meshCounts["CardMesh3D.mount"]).toBeUndefined();
	});
});
