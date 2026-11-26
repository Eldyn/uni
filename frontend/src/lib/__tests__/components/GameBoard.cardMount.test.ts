import { describe, it, expect, vi, afterEach, beforeEach } from "vitest";
import type { Component } from "svelte";
import CountingThrelte from "./CountingThrelte.svelte";
import MockBillboard from "./MockBillboard.svelte";
import MockEntityModel from "./MockEntityModel.svelte";
import CountingCardMesh from "./CountingCardMesh.svelte";
import { setMountingName, resetCounts, snapshotCounts, flushTotal } from "./turnFlushProbe";
import { flushProbeSnapshot } from "$components/game/animation/flushProbe";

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

// INFO: GameBoard builds its registry and bus internally; the mocks keep the
//       instances so a test can assert the exact live card ids.
const createdRegistries = vi.hoisted(() => ({ all: [] as unknown[] }));
const createdBuses = vi.hoisted(() => ({ all: [] as unknown[] }));
vi.mock("$components/game/card-bus.svelte", async (importOriginal) => {
	const real = await importOriginal<typeof import("$components/game/card-bus.svelte")>();
	return {
		...real,
		createCardBus: () => {
			const bus = real.createCardBus();
			createdBuses.all.push(bus);
			return bus;
		}
	};
});
vi.mock("$components/game/animation/cardRegistry.svelte", async (importOriginal) => {
	const real =
		await importOriginal<typeof import("$components/game/animation/cardRegistry.svelte")>();
	return {
		...real,
		createCardRegistry: (runtime?: never) => {
			const registry = real.createCardRegistry(runtime);
			createdRegistries.all.push(registry);
			return registry;
		}
	};
});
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
import { storeSpectator } from "$stores/spectator.svelte";
import { buildPreviewMatch } from "$lib/gamePreview/previewMatch";
import type { CardRegistry } from "$components/game/animation/cardRegistry.svelte";
import type { CardBus } from "$components/game/card-bus.svelte";
import { visiblePile } from "$components/game/layout/discardPile";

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
		storeSpectator.viewedUsername = null;
		resetCounts();
		vi.unstubAllEnvs();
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
		// The card list itself re-renders for the new id.
		expect(flushTotal("allCardsRuns")).toBeGreaterThan(0);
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

	it("publishes the turn and the input flag to the queue probe", async () => {
		const base = buildPreviewMatch(LOCAL);
		await mountBoard(base);

		resetCounts();
		storeGame.state = freshSnapshot(base, base.current_turn);
		await settle();

		const snapshot = flushProbeSnapshot();
		expect(snapshot.turn).toBe(base.current_turn);
		expect(snapshot.inputEnabled).toBe(true);
		expect(snapshot.turnChanges).toBeGreaterThanOrEqual(1);
	});

	it("retires the outgoing hand when a spectator switches POV", async () => {
		const base = buildPreviewMatch(LOCAL);
		const me = base.players.find((p) => p.username === LOCAL)!;
		let offset = 100000;
		for (const player of base.players) {
			if (player.username === LOCAL) continue;
			player.hand = me.hand!.map((c) => ({ ...c, id: c.id + offset }));
			offset += 100000;
			player.card_count = player.hand.length;
		}
		const [first, second] = base.players.filter((p) => p.username !== LOCAL).map((p) => p.username);
		storeAuth.username = "watcher";
		storeSpectator.viewedUsername = first;
		await mountBoard(base);

		const registry = createdRegistries.all.at(-1) as CardRegistry;
		const bus = createdBuses.all.at(-1) as CardBus;
		const outgoingHand = new Set(
			base.players.find((p) => p.username === first)!.hand!.map((c) => String(c.id))
		);
		const incoming = base.players.find((p) => p.username === second)!;
		const incomingHand = new Set(incoming.hand!.map((c) => String(c.id)));

		// Everything the board must show for the incoming POV, built from the
		// snapshot alone: its hand as the bottom row, one synthetic ring key per
		// card of every other player, and the cards the pile owns.
		const expected = new Set<string>(incomingHand);
		for (const player of base.players) {
			if (player.username === second) continue;
			for (let i = 0; i < player.card_count; i++) expected.add(`ring:${player.username}:${i}`);
		}
		for (const entry of visiblePile(bus.discardHistory, incomingHand)) {
			expected.add(String(entry.card.id));
		}

		resetCounts();
		storeSpectator.viewedUsername = second;
		await settle();

		const live = new Set(registry.activeFlights.map((h) => h.id));
		// No outgoing hand id survives, every incoming hand id is live, and no
		// ring slot of the old POV survives.
		expect(live).toEqual(expected);
		for (const id of outgoingHand) expect(live.has(id)).toBe(false);
		const counts = Object.fromEntries(
			Object.entries(snapshotCounts()).filter(([key]) => key.startsWith("CardMesh3D."))
		);
		expect(counts["CardMesh3D.mount"]).toBe(counts["CardMesh3D.destroy"]);
		expect(counts["CardMesh3D.card"]).toBeUndefined();
		expect(counts["CardMesh3D.position"]).toBeUndefined();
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

describe("GameBoard probe gate", () => {
	afterEach(() => {
		cleanup();
		storeGame.state = null;
		storeAuth.username = "";
		storeSpectator.viewedUsername = null;
		vi.unstubAllEnvs();
	});

	async function mountWithGate(dev: boolean, mode: string): Promise<void> {
		vi.stubEnv("DEV", dev);
		vi.stubEnv("MODE", mode);
		storeGame.state = buildPreviewMatch(LOCAL);
		render(GameBoard, { context: new Map<unknown, unknown>(), props: {} });
		await settle();
	}

	it("installs the hook in the profile mode even though DEV is false", async () => {
		await mountWithGate(false, "profile");
		const hook = (window as unknown as { __uniProbe?: Record<string, unknown> }).__uniProbe;
		expect(typeof hook?.enable).toBe("function");
		expect(typeof hook?.disable).toBe("function");
		expect(typeof hook?.snapshot).toBe("function");
	});

	it("installs no hook in the shipped production build", async () => {
		await mountWithGate(false, "production");
		expect((window as unknown as { __uniProbe?: unknown }).__uniProbe).toBeUndefined();
	});
});
