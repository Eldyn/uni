import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import type { Component } from "svelte";
import MockThrelte from "./MockThrelte.svelte";

const recorded = vi.hoisted(() => ({
	controllerDeps: [] as Array<Record<string, unknown>>,
	introStarts: 0,
	sceneReadOnly: [] as unknown[]
}));

function markerFor(marker: Component<{ mockName: string }>, mockName: string) {
	return ((anchor: unknown, _props: unknown) =>
		(marker as unknown as (anchor: unknown, props: { mockName: string }) => unknown)(anchor, {
			mockName
		})) as unknown as Component;
}

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy({}, { get: () => MockThrelte }),
	useTask: vi.fn(),
	useThrelte: () => ({ scene: {}, camera: { current: {} }, invalidate: vi.fn() })
}));

vi.mock("$components/game/three/Scene3D.svelte", async () => {
	const { default: marker } = await import("./MockMarker.svelte");
	const render = markerFor(marker, "scene3d") as unknown as (
		anchor: unknown,
		props: { readOnly?: unknown }
	) => unknown;
	return {
		default: ((anchor: unknown, props: { readOnly?: unknown }) => {
			recorded.sceneReadOnly.push(props.readOnly);
			return render(anchor, props);
		}) as unknown as Component
	};
});
vi.mock("$components/game/DrawStackIndicator.svelte", async () => {
	const { default: marker } = await import("./MockMarker.svelte");
	return { default: markerFor(marker, "draw-stack") };
});
vi.mock("$components/game/AccessibleHandControls.svelte", async () => {
	const { default: marker } = await import("./MockMarker.svelte");
	return { default: markerFor(marker, "hand-controls") };
});
vi.mock("$components/game/HeldDrawCard.svelte", async () => {
	const { default: marker } = await import("./MockMarker.svelte");
	return { default: markerFor(marker, "held-draw") };
});

vi.mock("$components/game/animation/matchEventController.svelte", () => ({
	createMatchEventBeatController: (deps: Record<string, unknown>) => {
		recorded.controllerDeps.push(deps);
		const subscribe = deps.subscribeBeats as (cb: (beat: unknown) => void) => () => void;
		const received: unknown[] = [];
		deps.received = received;
		const unsubscribe = subscribe((beat) => received.push(beat));
		const unsubscribeDesync = (
			deps.subscribeDesync as ((cb: () => void) => () => void) | undefined
		)?.(() => {});
		const unsubscribeTail = (
			deps.subscribeTail as ((cb: (tail: unknown[]) => void) => () => void) | undefined
		)?.(() => {});
		return {
			dispose: () => {
				unsubscribe();
				unsubscribeDesync?.();
				unsubscribeTail?.();
			},
			syncState: vi.fn(),
			resetPendingWildRipple: vi.fn(),
			resetPlayLog: vi.fn(),
			settleBoardAnimations: vi.fn(),
			resetTurnMotion: vi.fn()
		};
	}
}));

vi.mock("$components/game/animation/matchIntroController.svelte", () => ({
	createMatchIntroController: () => ({
		start: () => {
			recorded.introStarts += 1;
			return Promise.resolve();
		},
		skip: vi.fn(),
		dispose: vi.fn()
	})
}));

vi.mock("$lib/cosmetics/fxHooks", async (importOriginal) => {
	const original = await importOriginal<typeof import("$lib/cosmetics/fxHooks")>();
	return { ...original, fireCosmeticFx: vi.fn(() => false) };
});

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import { PerspectiveCamera } from "three";
import GameBoard from "$components/game/GameBoard.svelte";
import { storeGame, type GameState } from "$lib/stores/game.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeAffliction } from "$stores/affliction.svelte";
import { storeBoardCamera } from "$stores/boardCamera.svelte";
import { storeGameLoader } from "$stores/gameLoader.svelte";
import { fireCosmeticFx } from "$lib/cosmetics/fxHooks";
import { BindingRegistry } from "$lib/presentation/eventBindings";
import { buildPreviewMatch } from "$lib/gamePreview/previewMatch";
import type { MatchEventBeat } from "$lib/stores/matchEventMap";

const LOCAL = "previewer";

function previewSource() {
	const listeners = new Set<(beat: MatchEventBeat) => void>();
	return {
		subscribeBeats: vi.fn((cb: (beat: MatchEventBeat) => void) => {
			listeners.add(cb);
			return () => listeners.delete(cb);
		}),
		push(beat: MatchEventBeat) {
			for (const listener of listeners) listener(beat);
		},
		get listenerCount() {
			return listeners.size;
		}
	};
}

const drawBeat = { kind: "draw", player: LOCAL, count: 1 } as unknown as MatchEventBeat;

function wonState(base: GameState): GameState {
	return {
		...base,
		is_over: true,
		winner: LOCAL,
		players: base.players.map((p) => (p.username === LOCAL ? { ...p, card_count: 0 } : p))
	};
}

// INFO: Svelte writes `inert` as the DOM property; jsdom does not reflect it.
function isInert(element: HTMLElement | null): boolean {
	return element?.inert === true || element?.hasAttribute("inert") === true;
}

function keydownListenerCount(spy: ReturnType<typeof vi.spyOn>): number {
	return spy.mock.calls.filter((call: unknown[]) => call[0] === "keydown").length;
}

describe("GameBoard preview mode", () => {
	let addListenerSpy: ReturnType<typeof vi.spyOn>;

	beforeEach(() => {
		storeGame.reset();
		recorded.controllerDeps.length = 0;
		recorded.sceneReadOnly.length = 0;
		recorded.introStarts = 0;
		vi.mocked(fireCosmeticFx).mockClear();
		storeAuth.username = LOCAL;
		addListenerSpy = vi.spyOn(window, "addEventListener");
	});

	afterEach(() => {
		cleanup();
		addListenerSpy.mockRestore();
		vi.restoreAllMocks();
		storeBoardCamera.camera = null;
		storeGame.reset();
	});

	it("feeds the controller from the preview source, not the store", () => {
		const storeBeatsSpy = vi.spyOn(storeGame, "onMatchEventBeat");
		const source = previewSource();
		storeGame.beginPreview(buildPreviewMatch(LOCAL));

		render(GameBoard, { props: { preview: source } });

		expect(storeBeatsSpy).not.toHaveBeenCalled();
		expect(source.subscribeBeats).toHaveBeenCalledTimes(1);
		source.push(drawBeat);
		expect(recorded.controllerDeps[0].received).toEqual([drawBeat]);
	});

	it("skips the desync, tail and affliction subscriptions and the shared bindings", () => {
		const desyncSpy = vi.spyOn(storeGame, "onDesync");
		const tailSpy = vi.spyOn(storeGame, "onTail");
		const afflictionSpy = vi.spyOn(storeAffliction, "bind");
		storeGame.beginPreview(buildPreviewMatch(LOCAL));

		render(GameBoard, { props: { preview: previewSource() } });

		const deps = recorded.controllerDeps[0];
		expect(deps.subscribeDesync).toBeUndefined();
		expect(deps.subscribeTail).toBeUndefined();
		expect(deps.bindings).toBeInstanceOf(BindingRegistry);
		expect((deps.bindings as BindingRegistry).size).toBe(0);
		expect(desyncSpy).not.toHaveBeenCalled();
		expect(tailSpy).not.toHaveBeenCalled();
		expect(afflictionSpy).not.toHaveBeenCalled();
	});

	it("adds no keydown listener and mounts no overlays", () => {
		const state = buildPreviewMatch(LOCAL);
		const heldCard = state.players[0].hand?.[0]?.id ?? 0;
		storeGame.beginPreview({
			...state,
			pendingPlayDrawn: { player: LOCAL, card: heldCard }
		} as unknown as GameState);
		storeBoardCamera.camera = new PerspectiveCamera();

		const { container } = render(GameBoard, { props: { preview: previewSource() } });

		expect(keydownListenerCount(addListenerSpy)).toBe(0);
		expect(container.querySelector('[data-mock="scene3d"]')).not.toBeNull();
		expect(container.querySelector('[data-mock="draw-stack"]')).toBeNull();
		expect(container.querySelector('[data-mock="hand-controls"]')).toBeNull();
		expect(container.querySelector('[data-mock="held-draw"]')).toBeNull();
	});

	it("makes the scene layer inert and click-through", () => {
		storeGame.beginPreview(buildPreviewMatch(LOCAL));

		const { container } = render(GameBoard, { props: { preview: previewSource() } });

		const layer = container.querySelector<HTMLElement>(".scene-layer");
		expect(layer).not.toBeNull();
		expect(isInert(layer)).toBe(true);
		expect(layer?.classList.contains("preview")).toBe(true);
	});

	it("renders the scene hand read-only, so the window wheel never pans it", () => {
		storeGame.beginPreview(buildPreviewMatch(LOCAL));

		render(GameBoard, { props: { preview: previewSource() } });

		expect(recorded.sceneReadOnly).toEqual([true]);
	});

	it("never starts the match intro", async () => {
		storeGame.beginPreview(buildPreviewMatch(LOCAL));
		storeGame.matchIntroPending = true;
		storeGameLoader.shown = false;

		render(GameBoard, { props: { preview: previewSource() } });
		await tick();

		expect(recorded.introStarts).toBe(0);
	});

	it("never fires the win fx from its own latch, even on a won state", async () => {
		const state = buildPreviewMatch(LOCAL);
		storeGame.beginPreview(state);

		render(GameBoard, { props: { preview: previewSource() } });
		storeGame.setPreviewState(wonState(state));
		flushSync();
		await tick();

		expect(fireCosmeticFx).not.toHaveBeenCalledWith("win", expect.anything());
	});

	it("unsubscribes from the preview source on unmount", () => {
		const source = previewSource();
		storeGame.beginPreview(buildPreviewMatch(LOCAL));

		const { unmount } = render(GameBoard, { props: { preview: source } });
		expect(source.listenerCount).toBe(1);
		unmount();

		expect(source.listenerCount).toBe(0);
	});
});

describe("GameBoard without preview (live)", () => {
	let addListenerSpy: ReturnType<typeof vi.spyOn>;

	beforeEach(() => {
		storeGame.reset();
		recorded.controllerDeps.length = 0;
		recorded.sceneReadOnly.length = 0;
		vi.mocked(fireCosmeticFx).mockClear();
		storeAuth.username = LOCAL;
		addListenerSpy = vi.spyOn(window, "addEventListener");
	});

	afterEach(() => {
		cleanup();
		addListenerSpy.mockRestore();
		vi.restoreAllMocks();
		storeBoardCamera.camera = null;
		storeGame.reset();
	});

	it("subscribes the controller to the store and keeps the shared bindings", () => {
		const storeBeatsSpy = vi.spyOn(storeGame, "onMatchEventBeat");
		const afflictionSpy = vi.spyOn(storeAffliction, "bind");
		storeGame.state = buildPreviewMatch(LOCAL);

		render(GameBoard);

		const deps = recorded.controllerDeps[0];
		expect(storeBeatsSpy).toHaveBeenCalledTimes(1);
		expect(deps.subscribeDesync).toBeTypeOf("function");
		expect(deps.subscribeTail).toBeTypeOf("function");
		expect(deps.bindings).toBeUndefined();
		expect(afflictionSpy).toHaveBeenCalledTimes(1);
	});

	it("keeps the Escape listener, the overlays and an interactive scene layer", () => {
		const state = buildPreviewMatch(LOCAL);
		const heldCard = state.players[0].hand?.[0]?.id ?? 0;
		storeGame.state = {
			...state,
			pendingPlayDrawn: { player: LOCAL, card: heldCard }
		} as unknown as GameState;
		storeBoardCamera.camera = new PerspectiveCamera();

		const { container } = render(GameBoard);

		expect(keydownListenerCount(addListenerSpy)).toBe(1);
		expect(recorded.sceneReadOnly).toEqual([false]);
		expect(container.querySelector('[data-mock="draw-stack"]')).not.toBeNull();
		expect(container.querySelector('[data-mock="hand-controls"]')).not.toBeNull();
		expect(container.querySelector('[data-mock="held-draw"]')).not.toBeNull();
		const layer = container.querySelector<HTMLElement>(".scene-layer");
		expect(isInert(layer)).toBe(false);
		expect(layer?.classList.contains("preview")).toBe(false);
	});

	it("fires the win fx once from its latch on a local win", async () => {
		const state = buildPreviewMatch(LOCAL);
		storeGame.state = state;

		render(GameBoard);
		storeGame.state = wonState(state);
		flushSync();
		await tick();

		const winCalls = vi.mocked(fireCosmeticFx).mock.calls.filter((call) => call[0] === "win");
		expect(winCalls).toHaveLength(1);
	});
});
