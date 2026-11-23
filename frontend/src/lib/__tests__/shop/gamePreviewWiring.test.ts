// The item view and the collection slot with the real game preview stage
// (the board mocked): mode switches, tile switches and closing never leave
// two live boards or a held lease, and a stage that lost the lease to the
// item view comes back when it closes.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

const { capability, auth } = vi.hoisted(() => ({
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
		on: () => () => {},
		onOpen: () => () => {},
		onClose: () => () => {},
		emit: vi.fn(),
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

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({ url: "blob:view", set: vi.fn(), destroy: vi.fn() })
}));

import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import { flushSync } from "svelte";
import GamePreviewStage from "$components/shop/GamePreviewStage.svelte";
import ItemView from "$components/shop/ItemView.svelte";
import LazyGamePreviewStage from "$components/shop/LazyGamePreviewStage.svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import type { CatalogueItem } from "$lib/avatar/types";
import { currentLeaseCount } from "$lib/gamePreview/previewLease";
import { storeGame } from "$lib/stores/game.svelte";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";
import { boardProbe } from "./boardProbe";

class FakeIntersectionObserver {
	static instances: FakeIntersectionObserver[] = [];
	readonly targets: Element[] = [];
	constructor(readonly callback: IntersectionObserverCallback) {
		FakeIntersectionObserver.instances.push(this);
	}
	observe(target: Element) {
		this.targets.push(target);
	}
	unobserve() {}
	disconnect() {}
	takeRecords() {
		return [];
	}
}

/** Puts every observed stage fully on screen. */
function showAllStages() {
	for (const observer of FakeIntersectionObserver.instances) {
		const entries = observer.targets.map(
			(target) =>
				({ target, isIntersecting: true, intersectionRatio: 1 }) as IntersectionObserverEntry
		);
		observer.callback(entries, observer as unknown as IntersectionObserver);
	}
	flushSync();
}

function playmatItem(): CatalogueItem {
	return {
		id: "uni:playmat_dusk",
		slot: "playmat",
		name: "Dusk",
		asset: { kind: "still", path: "playmat/dusk.png" },
		regions: 0,
		rarity: "rare",
		price: 500
	} as CatalogueItem;
}

function liveBoards(): number {
	return document.querySelectorAll('[data-testid="preview-board"]').length;
}

function stageStates(): string[] {
	return [...document.querySelectorAll<HTMLElement>(".game-preview-stage")].map(
		(stage) => stage.dataset.state ?? ""
	);
}

function renderView() {
	return render(ItemView, {
		props: {
			item: playmatItem(),
			owned: false,
			viewer: fullLoadout(),
			onbuy: vi.fn(),
			ontoggle: vi.fn(),
			onclose: vi.fn()
		}
	});
}

async function openGameStage(): Promise<void> {
	await waitFor(() =>
		expect(document.querySelector(".item-view .game-preview-stage")).not.toBeNull()
	);
	showAllStages();
}

describe("game preview wiring", () => {
	beforeEach(() => {
		storeGame.reset();
		boardProbe.reset();
		capability.hardwareAccelerated = true;
		capability.reducedMotion = false;
		auth.username = "previewer";
		FakeIntersectionObserver.instances.length = 0;
		vi.stubGlobal("IntersectionObserver", FakeIntersectionObserver);
		setCatalogueForTest(avatarFixture());
	});

	afterEach(() => {
		cleanup();
		vi.unstubAllGlobals();
		storeGame.reset();
	});

	it("runs one board in the item view and frees it on Art and on close", async () => {
		const { unmount } = renderView();
		await openGameStage();
		expect(liveBoards()).toBe(1);
		expect(currentLeaseCount()).toBe(1);

		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));
		expect(liveBoards()).toBe(0);
		expect(currentLeaseCount()).toBe(0);
		expect(storeGame.state).toBeNull();

		await fireEvent.click(screen.getByRole("radio", { name: "Game" }));
		await openGameStage();
		expect(liveBoards()).toBe(1);
		expect(currentLeaseCount()).toBe(1);

		unmount();
		expect(liveBoards()).toBe(0);
		expect(currentLeaseCount()).toBe(0);
		expect(storeGame.state).toBeNull();
		expect(storeGame.isPreview).toBe(false);
	});

	it("never has two boards while the modes switch fast", async () => {
		renderView();
		await openGameStage();

		for (let round = 0; round < 3; round += 1) {
			await fireEvent.click(screen.getByRole("radio", { name: "Art" }));
			await fireEvent.click(screen.getByRole("radio", { name: "Game" }));
			await openGameStage();
			expect(liveBoards()).toBe(1);
			expect(currentLeaseCount()).toBe(1);
		}
	});

	it("brings back the stage the item view pushed out when the view closes", async () => {
		render(GamePreviewStage, {
			props: { override: { card_back: "uni:card_back_stars" }, posterUrl: null, label: "Stars" }
		});
		showAllStages();
		expect(stageStates()).toEqual(["live"]);

		const view = renderView();
		await openGameStage();
		expect(stageStates()).toEqual(["poster", "live"]);
		expect(liveBoards()).toBe(1);
		expect(currentLeaseCount()).toBe(1);

		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));
		expect(stageStates()).toEqual(["live"]);
		await fireEvent.click(screen.getByRole("radio", { name: "Game" }));
		await openGameStage();
		expect(stageStates()).toEqual(["poster", "live"]);
		expect(liveBoards()).toBe(1);

		view.unmount();
		expect(stageStates()).toEqual(["live"]);
		expect(liveBoards()).toBe(1);
		expect(currentLeaseCount()).toBe(1);
		expect(boardProbe.view?.look.card_back).toBe("uni:card_back_stars");
	});

	it("draws the loading poster in the same frame the stage uses", async () => {
		render(LazyGamePreviewStage, {
			props: { override: { card_face: "uni:face_a" }, posterUrl: null, label: "A, in game" }
		});
		const loadingFrame = document.querySelector(".preview-frame");
		expect(loadingFrame).not.toBeNull();
		expect(loadingFrame?.classList.contains("game-preview-stage")).toBe(false);

		await waitFor(() => expect(document.querySelector(".game-preview-stage")).not.toBeNull());
		expect(document.querySelector(".game-preview-stage")?.classList).toContain("preview-frame");
		expect(document.querySelectorAll(".preview-frame")).toHaveLength(1);
	});

	it("keeps one board across collection tile switches and frees it on close", async () => {
		const { rerender, unmount } = render(LazyGamePreviewStage, {
			props: { override: { card_face: "uni:face_a" }, posterUrl: null, label: "A, in game" }
		});
		await waitFor(() => expect(document.querySelector(".game-preview-stage")).not.toBeNull());
		showAllStages();
		expect(liveBoards()).toBe(1);

		await rerender({ override: { card_back: "uni:back_b" }, label: "B, in game" });
		await rerender({ override: { playmat: "uni:playmat_dusk" }, label: "Dusk, in game" });

		expect(boardProbe.mounts).toBe(1);
		expect(liveBoards()).toBe(1);
		expect(currentLeaseCount()).toBe(1);
		expect(boardProbe.view?.look.playmat).toBe("uni:playmat_dusk");
		expect(boardProbe.view?.look.card_face).not.toBe("uni:face_a");

		unmount();
		expect(liveBoards()).toBe(0);
		expect(currentLeaseCount()).toBe(0);
		expect(storeGame.state).toBeNull();
	});

	it("keeps the picker on the art and mounts no board without WebGL", () => {
		capability.hardwareAccelerated = false;
		renderView();
		showAllStages();

		const group = screen.getByRole("radiogroup", { name: "Preview mode" });
		expect(group).toBeInTheDocument();
		expect(screen.getByRole("radio", { name: "Art" })).toHaveAttribute("aria-checked", "true");
		expect(liveBoards()).toBe(0);
		expect(currentLeaseCount()).toBe(0);
	});
});
