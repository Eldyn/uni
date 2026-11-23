// The shop game preview stage: a lazy, pausable mount of the real game board
// with a mock match, one live canvas at a time, and a poster otherwise.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

const { handlers, emitted, capability, auth } = vi.hoisted(() => ({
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

vi.mock("$components/game/GameBoard.svelte", async () => {
	const { default: board } = await import("./MockPreviewBoard.svelte");
	return { default: board };
});

vi.mock("$lib/gamePreview/previewSession", async (importOriginal) => {
	const original = await importOriginal<typeof import("$lib/gamePreview/previewSession")>();
	return { ...original, acquirePreview: vi.fn(original.acquirePreview) };
});

vi.mock("$lib/cosmetics/fxHooks", async (importOriginal) => {
	const original = await importOriginal<typeof import("$lib/cosmetics/fxHooks")>();
	return { ...original, fireCosmeticFx: vi.fn(() => false) };
});

import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import { flushSync } from "svelte";
import GamePreviewStage from "$components/shop/GamePreviewStage.svelte";
import { acquirePreview } from "$lib/gamePreview/previewSession";
import { currentLeaseCount } from "$lib/gamePreview/previewLease";
import {
	PREVIEW_DRAW_DELAY_MS,
	PREVIEW_PLAY_DELAY_MS,
	PREVIEW_WIN_DELAY_MS
} from "$lib/gamePreview/previewScript";
import { fireCosmeticFx } from "$lib/cosmetics/fxHooks";
import { storeGame } from "$lib/stores/game.svelte";
import { storeI18n } from "$stores/i18n.svelte";
import { boardProbe } from "./boardProbe";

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

function setTabVisibility(next: DocumentVisibilityState) {
	visibility = next;
	document.dispatchEvent(new Event("visibilitychange"));
	flushSync();
}

const POSTER = "/assets/shop/heroes/uni_playmat_dusk.png";

function renderStage(override: Record<string, string | null> = { playmat: "uni:playmat_dusk" }) {
	const result = render(GamePreviewStage, {
		props: { override, posterUrl: POSTER, label: "Dusk, in game" }
	});
	const observer = FakeIntersectionObserver.instances.at(-1)!;
	const stage = () => result.container.querySelector<HTMLElement>(".game-preview-stage")!;
	return { ...result, observer, stage };
}

function localHandSize(): number {
	return storeGame.state?.players.find((p) => p.username === auth.username)?.hand?.length ?? -1;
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

describe("GamePreviewStage", () => {
	beforeEach(() => {
		vi.useFakeTimers();
		storeGame.reset();
		emitted.length = 0;
		boardProbe.reset();
		capability.hardwareAccelerated = true;
		capability.reducedMotion = false;
		auth.username = "previewer";
		visibility = "visible";
		FakeIntersectionObserver.instances.length = 0;
		vi.stubGlobal("IntersectionObserver", FakeIntersectionObserver);
		vi.spyOn(document, "visibilityState", "get").mockImplementation(() => visibility);
		vi.mocked(acquirePreview).mockClear();
		vi.mocked(fireCosmeticFx).mockClear();
	});

	afterEach(() => {
		cleanup();
		vi.useRealTimers();
		vi.unstubAllGlobals();
		vi.restoreAllMocks();
		storeGame.reset();
	});

	describe("poster fallback", () => {
		it("shows the poster without WebGL", () => {
			capability.hardwareAccelerated = false;
			const { observer, stage } = renderStage();
			observer.show(1);

			expect(stage().dataset.state).toBe("poster");
			expect(stage().querySelector("img")?.getAttribute("src")).toBe(POSTER);
			expect(boardProbe.mounts).toBe(0);
			expect(acquirePreview).not.toHaveBeenCalled();
		});

		it("shows the poster under reduced motion", () => {
			capability.reducedMotion = true;
			const { observer, stage } = renderStage();
			observer.show(1);

			expect(stage().dataset.state).toBe("poster");
			expect(boardProbe.mounts).toBe(0);
			expect(vi.getTimerCount()).toBe(0);
		});

		it("shows the poster during a real match", () => {
			realSnapshot();
			const { observer, stage } = renderStage();
			observer.show(1);

			expect(stage().dataset.state).toBe("poster");
			expect(acquirePreview).not.toHaveBeenCalled();
		});

		it("shows the poster without a username", () => {
			auth.username = "";
			const { observer, stage } = renderStage();
			observer.show(1);

			expect(stage().dataset.state).toBe("poster");
			expect(acquirePreview).not.toHaveBeenCalled();
		});

		it("falls back to the neutral table image when there is no poster url", () => {
			capability.hardwareAccelerated = false;
			const { container } = render(GamePreviewStage, {
				props: { override: {}, posterUrl: null, label: "Table" }
			});

			expect(container.querySelector("img")?.getAttribute("src")).toBe("/assets/playmat.png");
		});
	});

	it("labels the stage as an image and hides the board from assistive tech", () => {
		const { observer, stage } = renderStage();
		observer.show(1);

		const visual = stage().querySelector(".preview-visual");
		expect(visual?.getAttribute("role")).toBe("img");
		expect(visual?.getAttribute("aria-label")).toBe("Dusk, in game");
		const board = stage().querySelector('[data-testid="preview-board"]');
		expect(board?.closest('[aria-hidden="true"]')).not.toBeNull();
		expect(stage().querySelector(".preview-expand")?.getAttribute("aria-expanded")).toBe("false");
	});

	it("draws a table with a hand, not a lone card, when the board cannot run", () => {
		capability.hardwareAccelerated = false;
		const { observer, stage } = renderStage({ card_face: "uni:face_neon" });
		observer.show(1);

		expect(stage().dataset.state).toBe("poster");
		expect(stage().querySelectorAll(".still-hand .skin-face")).toHaveLength(5);
		expect(stage().querySelectorAll(".still-bot img")).toHaveLength(6);
		expect(stage().querySelector(".still-table")?.getAttribute("src")).toBe("/assets/playmat.png");
		expect(stage().querySelector(".preview-poster")).toBeNull();
	});

	it("expands the one live stage in place, without a second canvas or lease", async () => {
		const { observer, stage } = renderStage();
		observer.show(1);
		const control = screen.getByRole("button", { name: /^Fullscreen/ });

		await fireEvent.click(control);

		expect(stage().classList.contains("is-fullscreen")).toBe(true);
		expect(control.getAttribute("aria-expanded")).toBe("true");
		expect(screen.getByRole("button", { name: /^Close fullscreen/ })).toBe(control);
		expect(acquirePreview).toHaveBeenCalledTimes(1);
		expect(boardProbe.mounts).toBe(1);
		expect(currentLeaseCount()).toBe(1);

		await fireEvent.keyDown(window, { key: "Escape" });

		expect(stage().classList.contains("is-fullscreen")).toBe(false);
		expect(document.activeElement).toBe(control);
		expect(acquirePreview).toHaveBeenCalledTimes(1);
		expect(boardProbe.mounts).toBe(1);
		expect(currentLeaseCount()).toBe(1);
	});

	it("waits until a quarter of the stage is visible before it mounts", () => {
		const { observer, stage } = renderStage();
		expect(stage().dataset.state).toBe("loading");
		expect(observer.options?.threshold).toEqual(expect.arrayContaining([0.25]));

		observer.show(0.1);
		expect(boardProbe.mounts).toBe(0);
		expect(acquirePreview).not.toHaveBeenCalled();

		observer.show(0.5);
		expect(stage().dataset.state).toBe("live");
		expect(boardProbe.mounts).toBe(1);
		expect(acquirePreview).toHaveBeenCalledTimes(1);
		expect(vi.mocked(acquirePreview).mock.calls[0][0].players).toHaveLength(3);
		expect(storeGame.isPreview).toBe(true);
	});

	it("runs the scripted loop and sends nothing to the server", () => {
		const { observer } = renderStage();
		observer.show(1);
		expect(localHandSize()).toBe(5);

		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS);
		expect(localHandSize()).toBe(6);
		vi.advanceTimersByTime(PREVIEW_PLAY_DELAY_MS);
		expect(localHandSize()).toBe(5);
		expect(emitted).toEqual([]);
	});

	it("feeds the board's beat subscription from the script", () => {
		const { observer } = renderStage();
		observer.show(1);
		const received: unknown[] = [];
		const stop = boardProbe.preview!.subscribeBeats((beat) => received.push(beat));

		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS);
		expect(received).toHaveLength(1);
		expect((received[0] as { kind: string }).kind).toBe("draw");
		stop();
	});

	it("keeps one live stage: a second stage revokes the first", () => {
		const first = renderStage();
		first.observer.show(1);
		expect(first.stage().dataset.state).toBe("live");

		const second = renderStage();
		second.observer.show(1);

		expect(second.stage().dataset.state).toBe("live");
		expect(first.stage().dataset.state).toBe("poster");
		expect(currentLeaseCount()).toBe(1);
		expect(document.querySelectorAll('[data-testid="preview-board"]')).toHaveLength(1);
		expect(storeGame.isPreview).toBe(true);
	});

	it("gives the slot back to the revoked stage when the newer one leaves", () => {
		const first = renderStage();
		first.observer.show(1);
		const second = renderStage();
		second.observer.show(1);

		second.unmount();
		flushSync();

		expect(first.stage().dataset.state).toBe("live");
		expect(currentLeaseCount()).toBe(1);
	});

	it("pauses off-screen: no rendering, no script steps; resumes on return", () => {
		const { observer, stage } = renderStage();
		observer.show(1);
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS - 400);

		observer.show(0);
		expect(stage().dataset.state).toBe("paused");
		expect(stage().querySelector('[data-testid="preview-board"]')).toBeNull();
		vi.advanceTimersByTime(10_000);
		expect(localHandSize()).toBe(5);

		observer.show(1);
		expect(stage().dataset.state).toBe("live");
		vi.advanceTimersByTime(399);
		expect(localHandSize()).toBe(5);
		vi.advanceTimersByTime(1);
		expect(localHandSize()).toBe(6);
	});

	it("pauses while the tab is hidden", () => {
		const { observer, stage } = renderStage();
		observer.show(1);

		setTabVisibility("hidden");
		expect(stage().dataset.state).toBe("paused");
		vi.advanceTimersByTime(10_000);
		expect(localHandSize()).toBe(5);

		setTabVisibility("visible");
		expect(stage().dataset.state).toBe("live");
		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS);
		expect(localHandSize()).toBe(6);
	});

	it("drops to the poster when a real match takes the store, and keeps it", () => {
		const { observer, stage } = renderStage();
		observer.show(1);

		realSnapshot();
		flushSync();
		const real = storeGame.state;

		expect(stage().dataset.state).toBe("poster");
		expect(storeGame.inMatch).toBe(true);
		vi.advanceTimersByTime(10_000);
		expect(storeGame.state).toBe(real);
	});

	it("cleans up on unmount", () => {
		const { observer, unmount } = renderStage();
		observer.show(1);
		vi.advanceTimersByTime(100);

		unmount();

		expect(currentLeaseCount()).toBe(0);
		expect(storeGame.isPreview).toBe(false);
		expect(storeGame.state).toBeNull();
		expect(vi.getTimerCount()).toBe(0);
		expect(observer.disconnected).toBe(true);
	});

	it("shows the override item on the board and follows changes without a remount", async () => {
		const { observer, rerender } = renderStage({ playmat: "uni:playmat_dusk" });
		observer.show(1);
		expect(boardProbe.view?.look.playmat).toBe("uni:playmat_dusk");

		await rerender({ override: { playmat: null, card_back: "uni:back_x" } });
		flushSync();

		expect(boardProbe.view?.look.playmat).toBeNull();
		expect(boardProbe.view?.look.card_back).toBe("uni:back_x");
		expect(boardProbe.mounts).toBe(1);
	});

	it("fires the win fx once and shows the WIN! label for 0.9 s", () => {
		const { observer, stage } = renderStage();
		observer.show(1);

		vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS + PREVIEW_PLAY_DELAY_MS);
		expect(stage().querySelector(".win-label")).toBeNull();

		vi.advanceTimersByTime(PREVIEW_WIN_DELAY_MS);
		flushSync();
		const winCalls = vi.mocked(fireCosmeticFx).mock.calls.filter((call) => call[0] === "win");
		expect(winCalls).toHaveLength(1);
		expect(winCalls[0][1]).toBe(boardProbe.view);
		expect(stage().querySelector(".win-label")?.textContent?.trim()).toBe("WIN!");
		expect(stage().querySelector(".win-label")?.classList.contains("pixel-bordered")).toBe(true);

		vi.advanceTimersByTime(899);
		flushSync();
		expect(stage().querySelector(".win-label")).not.toBeNull();
		vi.advanceTimersByTime(1);
		flushSync();
		expect(stage().querySelector(".win-label")).toBeNull();
	});

	it("labels the win in the active locale", async () => {
		vi.useRealTimers();
		await storeI18n.setLocale("de");
		vi.useFakeTimers();
		try {
			const { observer, stage } = renderStage();
			observer.show(1);
			vi.advanceTimersByTime(PREVIEW_DRAW_DELAY_MS + PREVIEW_PLAY_DELAY_MS + PREVIEW_WIN_DELAY_MS);
			flushSync();
			expect(stage().querySelector(".win-label")?.textContent?.trim()).toBe("SIEG!");
		} finally {
			vi.useRealTimers();
			await storeI18n.setLocale("en");
		}
	});
});
