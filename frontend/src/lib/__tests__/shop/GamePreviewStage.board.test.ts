// The game preview stage with the real GameBoard (scene and controllers
// mocked): revoking, a real match and unmounting tear the board down cleanly.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { Component } from "svelte";
import MockThrelte from "../components/MockThrelte.svelte";

const { handlers, emitted, capability, auth, recorded } = vi.hoisted(() => ({
	recorded: {
		controllerDeps: [] as Array<Record<string, unknown>>,
		introStarts: 0,
		sceneReadOnly: [] as unknown[]
	},
	handlers: {} as Record<string, (data: unknown) => void>,
	emitted: [] as string[],
	capability: { hardwareAccelerated: true, reducedMotion: false },
	auth: { username: "previewer" }
}));

vi.mock("$lib/stores/ws.svelte", () => ({
	ServerAction: {
		Success: "success",
		Error: "error",
		LobbyList: "lobby_list",
		LobbyJoined: "lobby_joined",
		LobbyUpdated: "lobby_updated",
		LobbyLeft: "lobby_left",
		LobbyEvicted: "lobby_evicted",
		LoadoutChanged: "loadout_changed",
		MatchStateUpdated: "match_state_updated",
		MatchEvent: "match_event",
		MatchOver: "match_over"
	},
	ClientAction: {
		MatchPlayCard: "match_play_card",
		MatchDrawCard: "match_draw_card",
		MatchClientReady: "match_client_ready"
	},
	ws: {
		on(action: string, handler: (data: unknown) => void) {
			handlers[action] = handler;
			return () => {};
		},
		onOpen: () => () => {},
		onClose: () => () => {},
		emit(action: string) {
			emitted.push(action);
		},
		emitAndWait: async () => ({ ok: false })
	}
}));

vi.mock("$lib/stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/auth.svelte", () => ({ storeAuth: auth }));
vi.mock("$stores/webglCapability.svelte", () => ({ storeWebglCapability: capability }));
vi.mock("$lib/stores/webglCapability.svelte", () => ({ storeWebglCapability: capability }));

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
	const { default: marker } = await import("../components/MockMarker.svelte");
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
	const { default: marker } = await import("../components/MockMarker.svelte");
	return { default: markerFor(marker, "draw-stack") };
});
vi.mock("$components/game/AccessibleHandControls.svelte", async () => {
	const { default: marker } = await import("../components/MockMarker.svelte");
	return { default: markerFor(marker, "hand-controls") };
});
vi.mock("$components/game/HeldDrawCard.svelte", async () => {
	const { default: marker } = await import("../components/MockMarker.svelte");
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

vi.mock("$lib/gamePreview/previewSession", async (importOriginal) => {
	const original = await importOriginal<typeof import("$lib/gamePreview/previewSession")>();
	return { ...original, acquirePreview: vi.fn(original.acquirePreview) };
});

vi.mock("$lib/cosmetics/fxHooks", async (importOriginal) => {
	const original = await importOriginal<typeof import("$lib/cosmetics/fxHooks")>();
	return { ...original, fireCosmeticFx: vi.fn(() => false) };
});

import { cleanup, render } from "@testing-library/svelte";
import { flushSync } from "svelte";
import GamePreviewStage from "$components/shop/GamePreviewStage.svelte";
import { currentLeaseCount } from "$lib/gamePreview/previewLease";
import {
	PREVIEW_DRAW_DELAY_MS,
	PREVIEW_PLAY_DELAY_MS,
	PREVIEW_WIN_DELAY_MS
} from "$lib/gamePreview/previewScript";
import { storeGame } from "$lib/stores/game.svelte";

class FakeIntersectionObserver {
	static instances: FakeIntersectionObserver[] = [];
	readonly targets: Element[] = [];
	disconnected = false;
	constructor(
		readonly callback: IntersectionObserverCallback,
		readonly options?: IntersectionObserverInit
	) {
		FakeIntersectionObserver.instances.push(this);
	}
	observe(target: Element) {
		this.targets.push(target);
	}
	unobserve() {}
	disconnect() {
		this.disconnected = true;
	}
	takeRecords() {
		return [];
	}
	show(ratio: number) {
		const entries = this.targets.map(
			(target) =>
				({
					target,
					isIntersecting: ratio > 0,
					intersectionRatio: ratio
				}) as IntersectionObserverEntry
		);
		this.callback(entries, this as unknown as IntersectionObserver);
		flushSync();
	}
}

let visibility: DocumentVisibilityState = "visible";

const POSTER = "/assets/shop/heroes/uni_playmat_dusk.png";

function renderStage(override: Record<string, string | null> = { playmat: "uni:playmat_dusk" }) {
	const result = render(GamePreviewStage, {
		props: { override, posterUrl: POSTER, label: "Dusk, in game" }
	});
	const observer = FakeIntersectionObserver.instances.at(-1)!;
	const stage = () => result.container.querySelector<HTMLElement>(".game-preview-stage")!;
	return { ...result, observer, stage };
}

function realSnapshot() {
	handlers["match_state_updated"]({
		match_state: {
			current_player: "carol",
			active_type: "blue",
			players: [
				{ username: auth.username, card_count: 7, is_bot: false },
				{ username: "carol", card_count: 7, is_bot: false }
			],
			draw_pile: { count: 80 }
		},
		action_required: null
	});
}

describe("GamePreviewStage with the real board", () => {
	let errors: ReturnType<typeof vi.spyOn>;

	beforeEach(() => {
		vi.useFakeTimers();
		storeGame.reset();
		emitted.length = 0;
		capability.hardwareAccelerated = true;
		capability.reducedMotion = false;
		auth.username = "previewer";
		visibility = "visible";
		FakeIntersectionObserver.instances.length = 0;
		vi.stubGlobal("IntersectionObserver", FakeIntersectionObserver);
		vi.spyOn(document, "visibilityState", "get").mockImplementation(() => visibility);
		errors = vi.spyOn(console, "error");
	});

	afterEach(() => {
		cleanup();
		vi.useRealTimers();
		vi.unstubAllGlobals();
		vi.restoreAllMocks();
		storeGame.reset();
	});

	function liveBoards() {
		return document.querySelectorAll(".scene-layer.preview");
	}

	it("mounts one preview board, plays the loop and tears down on revoke and unmount", () => {
		const first = renderStage();
		first.observer.show(1);
		expect(liveBoards()).toHaveLength(1);
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS + PREVIEW_PLAY_DELAY_MS + PREVIEW_WIN_DELAY_MS);
		flushSync();

		const second = renderStage();
		second.observer.show(1);
		expect(liveBoards()).toHaveLength(1);

		second.unmount();
		flushSync();
		expect(liveBoards()).toHaveLength(1);
		first.unmount();
		flushSync();

		expect(liveBoards()).toHaveLength(0);
		expect(currentLeaseCount()).toBe(0);
		expect(storeGame.state).toBeNull();
		expect(emitted).toEqual([]);
		expect(errors).not.toHaveBeenCalled();
	});

	it("leaves a real match alone when it takes the store mid-preview", () => {
		const { observer } = renderStage();
		observer.show(1);
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS);

		realSnapshot();
		flushSync();
		const real = storeGame.state;

		expect(liveBoards()).toHaveLength(0);
		expect(storeGame.inMatch).toBe(true);
		cleanup();
		expect(storeGame.state).toBe(real);
		expect(errors).not.toHaveBeenCalled();
	});
});
