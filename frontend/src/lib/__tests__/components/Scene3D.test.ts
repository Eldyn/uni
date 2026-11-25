import { describe, it, expect, vi, afterEach } from "vitest";
import MockThrelte from "./MockThrelte.svelte";
import MockAllCards3D from "./MockAllCards3D.svelte";
import MockBillboard from "./MockBillboard.svelte";
import MockEntityModel from "./MockEntityModel.svelte";

let preloadResolve: () => void;
let preloadReject: (err: unknown) => void;
let preloadPromise: Promise<void>;

function resetPreload() {
	preloadPromise = new Promise<void>((resolve, reject) => {
		preloadResolve = resolve;
		preloadReject = reject;
	});
}

// `sendClientReady` is awaited behind the renderer warm-up, which awaits a
// `compileAsync` promise. This mock keeps that promise pending so tests can
// assert "ready not yet sent", then `settleWarmup()` releases it.
let warmResolve: () => void;
function resetWarmup() {
	warmResolve = () => {};
}
resetWarmup();
async function settleWarmup() {
	warmResolve();
	await tick();
	await tick();
	await tick();
	await tick();
}

vi.mock("./rendererWarmup", () => ({
	warmRenderer: () =>
		new Promise<void>((resolve) => {
			warmResolve = resolve;
		})
}));
resetPreload();

const rendererMock = vi.hoisted(() => ({ forceContextLoss: vi.fn() }));
const sceneMock = vi.hoisted(() => ({ matrixAutoUpdate: true }));

vi.mock("@threlte/core", () => ({
	T: new Proxy(
		{},
		{
			get: () => MockThrelte
		}
	),
	useTask: vi.fn(),
	useThrelte: () => ({
		scene: sceneMock,
		camera: { current: {} },
		invalidate: vi.fn(),
		renderer: rendererMock
	})
}));

vi.mock("@threlte/extras", () => ({
	HTML: MockThrelte,
	Billboard: MockBillboard,
	interactivity: vi.fn(),
	useInteractivity: () => ({ raycaster: { camera: null } })
}));

vi.mock("$components/game/three/cardFaceAtlas", async (importOriginal) => ({
	...(await importOriginal<typeof import("$components/game/three/cardFaceAtlas")>()),
	preloadCardArt: vi.fn(() => preloadPromise)
}));

vi.mock("$components/game/three/AllCards3D.svelte", () => ({
	default: MockAllCards3D
}));

vi.mock("$components/game/three/EntityModel.svelte", () => ({
	default: MockEntityModel
}));

import { render, cleanup } from "@testing-library/svelte";
import Scene3D from "$components/game/three/Scene3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { preloadCardArt } from "$components/game/three/cardFaceAtlas";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import { storeGame } from "$lib/stores/game.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { buildPreviewMatch } from "$lib/gamePreview/previewMatch";
import {
	COSMETIC_VIEW_KEY,
	overrideCosmeticView,
	storeCosmeticView,
	type CosmeticView,
	type TableLook
} from "$lib/cosmetics/cosmeticView.svelte";
import { tick } from "svelte";
import { SvelteMap } from "svelte/reactivity";

describe("Scene3D card art preloading", () => {
	afterEach(() => {
		cleanup();
		resetPreload();
		resetWarmup();
		vi.restoreAllMocks();
	});

	it("calls preloadCardArt and only mounts AllCards3D after resolution", async () => {
		const bus = new CardBus();
		const registry = new CardRegistry();
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		const geometry = computeSceneGeometry(viewport, 0);

		const { queryByTestId } = render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry,
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, bus],
				[CARD_REGISTRY_KEY, registry]
			])
		});

		expect(preloadCardArt).toHaveBeenCalled();
		// Before preload resolution, AllCards3D should not be mounted
		expect(queryByTestId("all-cards-3d")).toBeNull();

		// Resolve preload promise
		preloadResolve();
		await tick();
		await tick();

		// After resolution, AllCards3D is mounted
		expect(queryByTestId("all-cards-3d")).not.toBeNull();
	});

	it("emits match_client_ready once, and only after preload resolves", async () => {
		const readySpy = vi.spyOn(storeGame, "sendClientReady").mockImplementation(() => {});
		const bus = new CardBus();
		const registry = new CardRegistry();
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		const geometry = computeSceneGeometry(viewport, 0);

		render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry,
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, bus],
				[CARD_REGISTRY_KEY, registry]
			])
		});

		await tick();
		// The ready signal must wait for card art, not fire on mount.
		expect(readySpy).not.toHaveBeenCalled();

		// Art done is not enough: the renderer warm-up must finish too, since
		// its whole point is to be paid before the ready barrier opens.
		preloadResolve();
		await tick();
		await tick();
		expect(readySpy).not.toHaveBeenCalled();

		await settleWarmup();
		expect(readySpy).toHaveBeenCalledTimes(1);
	});

	it("stops three recomposing the scene root every frame, and gives it back on unmount", async () => {
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };

		const { unmount } = render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});
		await tick();
		expect(sceneMock.matrixAutoUpdate).toBe(false);

		unmount();
		expect(sceneMock.matrixAutoUpdate).toBe(true);
	});

	it("does not emit match_client_ready when unmounted before preload resolves", async () => {
		const readySpy = vi.spyOn(storeGame, "sendClientReady").mockImplementation(() => {});
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };

		const { unmount } = render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});

		unmount();
		preloadResolve();
		await tick();
		await tick();

		// The cancelled guard must win: a torn-down scene never signals ready.
		expect(readySpy).not.toHaveBeenCalled();
	});

	it("signals ready even when card art preload rejects", async () => {
		const readySpy = vi.spyOn(storeGame, "sendClientReady").mockImplementation(() => {});
		const errorSpy = vi.spyOn(console, "error").mockImplementation(() => {});
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };

		render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});

		await tick();
		expect(readySpy).not.toHaveBeenCalled();

		preloadReject(new Error("preload boom"));
		await tick();
		await tick();

		// A failed preload must not strand the barrier: ready is still sent,
		// once the warm-up (also, here, still pending) finishes.
		expect(errorSpy).toHaveBeenCalled();
		await settleWarmup();
		expect(readySpy).toHaveBeenCalledTimes(1);
	});

	it("does not emit match_client_ready when a rejected preload settles after unmount", async () => {
		const readySpy = vi.spyOn(storeGame, "sendClientReady").mockImplementation(() => {});
		vi.spyOn(console, "error").mockImplementation(() => {});
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };

		const { unmount } = render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});

		unmount();
		preloadReject(new Error("preload boom"));
		await tick();
		await tick();

		// The cancelled guard must win over the rejection path too.
		expect(readySpy).not.toHaveBeenCalled();
	});
});

describe("Scene3D cosmetic view", () => {
	afterEach(() => {
		cleanup();
		resetPreload();
		resetWarmup();
		vi.mocked(preloadCardArt).mockClear();
		storeCosmetics.reset();
	});

	function renderUnder(view: CosmeticView) {
		vi.spyOn(storeGame, "sendClientReady").mockImplementation(() => {});
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		return render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()],
				[COSMETIC_VIEW_KEY, view]
			])
		});
	}

	it("preloads the provided view's face and back, not the equipped ones", () => {
		storeCosmetics.slots = {
			card_face: "uni:card_face_midnight",
			card_back: null,
			playmat: null,
			background: null
		};
		renderUnder(
			overrideCosmeticView(storeCosmeticView, () => ({
				card_face: null,
				card_back: "uni:card_back_stars"
			}))
		);

		expect(preloadCardArt).toHaveBeenCalledWith(null, "uni:card_back_stars");
	});

	it("re-preloads when the provided view's face changes", async () => {
		const override = new SvelteMap<keyof TableLook, string | null>([
			["card_face", "uni:card_face_a"]
		]);
		renderUnder(overrideCosmeticView(storeCosmeticView, () => Object.fromEntries(override)));
		preloadResolve();
		await tick();
		await tick();
		vi.mocked(preloadCardArt).mockClear();

		override.set("card_face", "uni:card_face_b");
		await tick();

		expect(preloadCardArt).toHaveBeenCalledWith("uni:card_face_b", null);
	});

	it("does not re-preload card art when only the playmat changes", async () => {
		const override = new SvelteMap<keyof TableLook, string | null>([["playmat", null]]);
		renderUnder(overrideCosmeticView(storeCosmeticView, () => Object.fromEntries(override)));
		preloadResolve();
		await tick();
		await tick();
		vi.mocked(preloadCardArt).mockClear();

		override.set("playmat", "uni:playmat_dusk");
		await tick();

		expect(preloadCardArt).not.toHaveBeenCalled();
	});
});

describe("Scene3D entity layer", () => {
	afterEach(() => {
		cleanup();
		resetPreload();
		resetWarmup();
		vi.restoreAllMocks();
	});

	it("mounts a visual node per live entity and removes it on despawn", async () => {
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		const runtime = new EntityRuntime();
		runtime.define("test:dice", { components: { "visual.emoji": { glyph: "🎲" } } });

		const { queryAllByTestId } = render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn(),
				entityRuntime: runtime
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});

		// With the runtime passed, the layer is mounted but draws nothing yet.
		expect(queryAllByTestId("entity-visual")).toHaveLength(0);

		const instanceId = runtime.spawn("test:dice");
		await tick();
		expect(queryAllByTestId("entity-visual")).toHaveLength(1);

		runtime.despawn(instanceId);
		await tick();
		expect(queryAllByTestId("entity-visual")).toHaveLength(0);
	});

	it("mounts a model instance for a model visual", async () => {
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		const runtime = new EntityRuntime();
		runtime.define("test:dice", {
			components: {
				"visual.model": {
					model: "dice",
					url: "/assets/test/dice/model/high/f39a81e9848efd9c",
					hash: "f39a81e9848efd9c9aa655bd66e6b7f54baccd2afd29f5d7740a95edaa204d27",
					size: 0.4
				}
			}
		});

		const { queryAllByTestId } = render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 0),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn(),
				entityRuntime: runtime
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});

		runtime.spawn("test:dice");
		await tick();
		expect(queryAllByTestId("entity-model")).toHaveLength(1);
		expect(queryAllByTestId("entity-visual")).toHaveLength(0);
	});
});

describe("Scene3D read-only hand", () => {
	const LOCAL = "hand-owner";

	afterEach(() => {
		cleanup();
		storeGame.state = null;
		storeAuth.username = "";
		vi.restoreAllMocks();
	});

	function renderScene(readOnly: boolean | undefined, releaseContext?: boolean) {
		storeAuth.username = LOCAL;
		storeGame.state = buildPreviewMatch(LOCAL);
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		return render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry: computeSceneGeometry(viewport, 2),
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn(),
				...(readOnly === undefined ? {} : { readOnly }),
				...(releaseContext === undefined ? {} : { releaseContext })
			},
			context: new Map<any, any>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});
	}

	it("keeps the local hand interactive by default", () => {
		const { container } = renderScene(undefined);
		expect(container.querySelector(".sort-button")).not.toBeNull();
	});

	it("makes the local hand read-only (no sort button, no wheel pan) when asked", () => {
		const addSpy = vi.spyOn(window, "addEventListener");
		const { container } = renderScene(true);
		expect(container.querySelector(".sort-button")).toBeNull();
		expect(addSpy.mock.calls.some((call) => call[0] === "wheel")).toBe(false);
	});

	it("frees the WebGL context on unmount when asked", () => {
		rendererMock.forceContextLoss.mockClear();
		const { unmount } = renderScene(true, true);
		expect(rendererMock.forceContextLoss).not.toHaveBeenCalled();
		unmount();
		expect(rendererMock.forceContextLoss).toHaveBeenCalledTimes(1);
	});

	it("keeps the WebGL context to the canvas teardown by default", () => {
		rendererMock.forceContextLoss.mockClear();
		const { unmount } = renderScene(undefined);
		unmount();
		expect(rendererMock.forceContextLoss).not.toHaveBeenCalled();
	});
});
