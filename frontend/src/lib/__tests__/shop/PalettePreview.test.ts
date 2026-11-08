// The palette preview: a swatch strip, the base body cycling through the
// palette's colours once per second, or the viewer's items in the first colour.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, render } from "@testing-library/svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import type { CatalogueItem, Loadout, Palette } from "$lib/avatar/types";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

const baked = vi.hoisted(() => ({
	url: null as string | null,
	set: vi.fn(),
	destroy: vi.fn()
}));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return baked.url;
		},
		set: baked.set,
		destroy: baked.destroy
	})
}));

import PalettePreview, { sampleItems } from "$components/shop/PalettePreview.svelte";
import previewSource from "../../components/shop/PalettePreview.svelte?raw";

const NEON: Palette = {
	id: "uni:neon",
	name: "Neon",
	price: 900,
	swatches: [
		{ id: "uni:neon:none", hex: "#000000", pattern: "none" },
		{ id: "uni:neon:hot", hex: "#ff2d95" },
		{ id: "uni:neon:volt", hex: "#00e5ff" },
		{ id: "uni:neon:lime", hex: "#a6ff00" }
	]
};

const EMPTY: Palette = {
	id: "uni:empty",
	name: "Empty",
	price: 100,
	swatches: [{ id: "uni:empty:none", hex: "#000000", pattern: "none" }]
};

const VIEWER: Loadout = fullLoadout();
const NOTHING_OWNED: ReadonlySet<string> = new Set();

function bakedLoadouts(): Loadout[] {
	return baked.set.mock.calls.map(([loadout]) => loadout as Loadout);
}

function lastBake(): Loadout {
	const loadouts = bakedLoadouts();
	return loadouts[loadouts.length - 1];
}

function setVisibility(state: DocumentVisibilityState): void {
	Object.defineProperty(document, "visibilityState", {
		configurable: true,
		get: () => state
	});
	document.dispatchEvent(new Event("visibilitychange"));
}

const motionListeners = new Set<() => void>();
let reducedMotion = false;

function preferReducedMotion(reduce: boolean): void {
	reducedMotion = reduce;
	motionListeners.clear();
	window.matchMedia = ((query: string) => ({
		get matches() {
			return reducedMotion && query.includes("prefers-reduced-motion: reduce");
		},
		media: query,
		onchange: null,
		addListener: () => {},
		removeListener: () => {},
		addEventListener: (_type: string, listener: () => void) => motionListeners.add(listener),
		removeEventListener: (_type: string, listener: () => void) => motionListeners.delete(listener),
		dispatchEvent: () => true
	})) as unknown as typeof window.matchMedia;
}

/** Flips the reduced-motion preference and tells every listener. */
function changeReducedMotion(reduce: boolean): void {
	reducedMotion = reduce;
	for (const listener of motionListeners) listener();
}

beforeEach(() => {
	vi.useFakeTimers();
	setCatalogueForTest(avatarFixture());
	baked.url = null;
	baked.set.mockClear();
	baked.destroy.mockClear();
	preferReducedMotion(false);
	setVisibility("visible");
});

afterEach(() => {
	cleanup();
	vi.useRealTimers();
});

describe("PalettePreview strip", () => {
	it("shows one cell per visible swatch and drops the none reset", () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "strip",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		const root = container.querySelector("[data-mode='strip']");
		expect(root).toBeTruthy();
		const hexes = [...container.querySelectorAll("[data-hex]")].map((cell) =>
			cell.getAttribute("data-hex")
		);
		expect(hexes).toEqual(["#ff2d95", "#00e5ff", "#a6ff00"]);
	});

	it("labels the root as a palette preview", () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "strip",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(container.querySelector("[data-mode]")?.getAttribute("aria-label")).toBe(
			"Palette preview"
		);
	});
});

describe("PalettePreview cycle", () => {
	function cycleRoot(container: HTMLElement): HTMLElement {
		return container.querySelector<HTMLElement>("[data-mode='cycle']")!;
	}

	it("bakes the bare base body with the first swatch as skin", () => {
		render(PalettePreview, { palette: NEON, mode: "cycle", viewer: VIEWER, owned: NOTHING_OWNED });

		const loadout = lastBake();
		expect(loadout.skin).toBe("uni:neon:hot");
		expect(loadout.slots).toEqual({});
	});

	it("advances one step each second, wraps and re-bakes the skin", async () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "cycle",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(cycleRoot(container).dataset.step).toBe("0");
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("1");
		expect(lastBake().skin).toBe("uni:neon:volt");
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("2");
		expect(lastBake().skin).toBe("uni:neon:lime");
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("0");
		expect(lastBake().skin).toBe("uni:neon:hot");
	});

	it("leaves no timer behind after unmount", () => {
		const { unmount } = render(PalettePreview, {
			palette: NEON,
			mode: "cycle",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(vi.getTimerCount()).toBe(1);
		unmount();
		expect(vi.getTimerCount()).toBe(0);
		expect(baked.destroy).toHaveBeenCalled();
	});

	it("pauses while the page is hidden and resumes when visible", async () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "cycle",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		setVisibility("hidden");
		expect(vi.getTimerCount()).toBe(0);
		await vi.advanceTimersByTimeAsync(3000);
		expect(cycleRoot(container).dataset.step).toBe("0");

		setVisibility("visible");
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("1");
	});

	it("shows the first swatch with no timer when motion is reduced", async () => {
		preferReducedMotion(true);
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "cycle",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(vi.getTimerCount()).toBe(0);
		await vi.advanceTimersByTimeAsync(3000);
		expect(cycleRoot(container).dataset.step).toBe("0");
		expect(lastBake().skin).toBe("uni:neon:hot");
	});

	it("stops on the first swatch when motion becomes reduced, and resumes after", async () => {
		const { container, unmount } = render(PalettePreview, {
			palette: NEON,
			mode: "cycle",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("1");

		changeReducedMotion(true);
		await vi.advanceTimersByTimeAsync(0);
		expect(vi.getTimerCount()).toBe(0);
		expect(cycleRoot(container).dataset.step).toBe("0");

		changeReducedMotion(false);
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("1");

		unmount();
		expect(motionListeners.size).toBe(0);
	});

	it("starts the cycle when reduced motion is turned off", async () => {
		preferReducedMotion(true);
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "cycle",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});
		expect(vi.getTimerCount()).toBe(0);

		changeReducedMotion(false);
		await vi.advanceTimersByTimeAsync(1000);
		expect(cycleRoot(container).dataset.step).toBe("1");
	});

	it("draws no frame around the avatar", () => {
		const cycleRule = previewSource.match(/\.palette-cycle\s*\{[^}]*\}/)?.[0] ?? "";
		expect(cycleRule).not.toMatch(/border|background|box-shadow/);
	});
});

describe("sampleItems", () => {
	it("skips owned background and fx items, even tintable ones", () => {
		const fixture = avatarFixture();
		const tableItem = (id: string, slot: CatalogueItem["slot"]): CatalogueItem => ({
			id,
			slot,
			name: id,
			asset: { kind: "strip", path: `${slot}/${id}.png` },
			regions: 1,
			rarity: "common",
			price: 100
		});
		fixture.items.push(
			tableItem("uni:backdrop_test", "background"),
			tableItem("uni:fx_draw_test", "fx_draw"),
			tableItem("uni:fx_win_test", "fx_win")
		);
		setCatalogueForTest(fixture);

		const owned = new Set(["uni:backdrop_test", "uni:fx_draw_test", "uni:fx_win_test"]);
		const slots = sampleItems(owned, VIEWER.shape).map((item) => item.slot);

		expect(slots.length).toBeGreaterThan(0);
		expect(slots).not.toContain("background");
		expect(slots).not.toContain("fx_draw");
		expect(slots).not.toContain("fx_win");
	});
});

describe("PalettePreview samples", () => {
	function tiles(container: HTMLElement): HTMLElement[] {
		return [...container.querySelectorAll<HTMLElement>(".sample-tile")];
	}

	it("shows the viewer's owned avatar items in the first visible swatch", () => {
		const owned = new Set(["uni:hat_cap", "uni:mask_bandit", "uni:body_scarf", "uni:round"]);
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "samples",
			viewer: VIEWER,
			owned
		});

		expect(tiles(container)).toHaveLength(3);
		const items = bakedLoadouts().flatMap((loadout) =>
			Object.values(loadout.slots).map((choice) => choice?.item)
		);
		expect(items).toEqual(["uni:hat_cap", "uni:mask_bandit", "uni:body_scarf"]);
		for (const loadout of bakedLoadouts()) {
			expect(loadout.skin).toBe("uni:neon:hot");
			const [choice] = Object.values(loadout.slots);
			expect(choice?.colours.length).toBeGreaterThan(0);
			expect(choice?.colours.every((colour) => colour === "uni:neon:hot")).toBe(true);
		}
	});

	it("caps the grid at four tiles", () => {
		const owned = new Set([
			"uni:eyes_wide",
			"uni:hat_cap",
			"uni:hat_float",
			"uni:mask_bandit",
			"uni:body_scarf"
		]);
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "samples",
			viewer: VIEWER,
			owned
		});

		expect(tiles(container)).toHaveLength(4);
	});

	it("pads with starter items for a viewer who owns nothing", () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "samples",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		const count = tiles(container).length;
		expect(count).toBeGreaterThanOrEqual(3);
		expect(count).toBeLessThanOrEqual(4);
		const items = bakedLoadouts().flatMap((loadout) =>
			Object.values(loadout.slots).map((choice) => choice?.item)
		);
		expect(items).toContain("uni:eyes_dot");
		expect(items).toContain("uni:mouth_smile");
	});

	it("shows skeleton tiles while baking", () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "samples",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(container.querySelectorAll(".sample-skeleton").length).toBe(tiles(container).length);
	});

	it("shows pixelated sprites once baked", () => {
		baked.url = "blob:sample";
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "samples",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(container.querySelectorAll(".sample-skeleton").length).toBe(0);
		expect(container.querySelectorAll(".avatar-sprite").length).toBe(tiles(container).length);
	});

	it("labels the grid", () => {
		const { container } = render(PalettePreview, {
			palette: NEON,
			mode: "samples",
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(container.textContent).toContain("On your items");
	});
});

describe("PalettePreview empty palette", () => {
	it.each(["strip", "cycle", "samples"] as const)("renders nothing in %s mode", (mode) => {
		const { container } = render(PalettePreview, {
			palette: EMPTY,
			mode,
			viewer: VIEWER,
			owned: NOTHING_OWNED
		});

		expect(container.querySelector("[data-mode]")).toBeNull();
		expect(vi.getTimerCount()).toBe(0);
	});
});
