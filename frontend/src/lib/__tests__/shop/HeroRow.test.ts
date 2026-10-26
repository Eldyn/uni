// The shop home hero row: one large tile and the small tiles, laid out by
// container queries (wide 2x2 grid, medium stack, narrow swipe carousel).
// jsdom cannot evaluate container queries, so these tests check the DOM and
// the paging state, and read the source for the CSS contract. jsdom applies
// only the narrow base style, which hides the arrows, so tests find them by
// their aria-label.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import type { CatalogueItem } from "$lib/avatar/types";
import { fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

const bakedState = vi.hoisted(() => ({ url: null as string | null }));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return bakedState.url;
		},
		set: vi.fn(),
		destroy: vi.fn()
	})
}));

import HeroRow from "$components/shop/HeroRow.svelte";
import heroRowSource from "../../components/shop/HeroRow.svelte?raw";

function makeItem(index: number): CatalogueItem {
	return {
		id: `uni:hat_${index}`,
		slot: "head_top",
		name: `Hat ${index}`,
		asset: {
			kind: "still",
			path: `head_top/uni_hat_${index}.png`,
			bob: [[0, 0]] as [number, number][]
		},
		regions: 1,
		rarity: "rare",
		price: 80 + index
	};
}

function makeItems(count: number): CatalogueItem[] {
	return Array.from({ length: count }, (_, index) => makeItem(index));
}

function renderRow(items: CatalogueItem[], onselect = vi.fn()) {
	return render(HeroRow, {
		props: { items, loadout: fullLoadout(), onselect }
	});
}

function arrow(label: string): HTMLButtonElement | null {
	return document.querySelector<HTMLButtonElement>(`.hero-arrow[aria-label="${label}"]`);
}

function styleSource(source: string): string {
	return source.slice(source.indexOf("<style"));
}

beforeEach(() => {
	bakedState.url = "blob:avatar";
});

afterEach(cleanup);

describe("HeroRow", () => {
	it("renders nothing without items", () => {
		const { container } = renderRow([]);

		expect(container.querySelector(".hero-row")).toBeNull();
		expect(container.querySelector("[data-hero-id]")).toBeNull();
	});

	it("renders one large tile and no arrows or dots for a single item", () => {
		const { container } = renderRow(makeItems(1));

		const tiles = container.querySelectorAll("[data-hero-id]");
		expect(tiles).toHaveLength(1);
		expect(tiles[0].getAttribute("data-size")).toBe("large");
		expect(container.querySelector(".hero-dots")).toBeNull();
		expect(arrow("Previous")).toBeNull();
		expect(arrow("Next")).toBeNull();
	});

	it("keeps every tile in the DOM: the first large, the rest small", () => {
		const { container } = renderRow(makeItems(6));

		const tiles = Array.from(container.querySelectorAll("[data-hero-id]"));
		expect(tiles).toHaveLength(6);
		expect(tiles.map((tile) => tile.getAttribute("data-size"))).toEqual([
			"large",
			"small",
			"small",
			"small",
			"small",
			"small"
		]);
	});

	it("pages the small tiles with labelled arrows", async () => {
		const { container } = renderRow(makeItems(6));
		const row = container.querySelector(".hero-row")!;
		const previous = arrow("Previous")!;
		const next = arrow("Next")!;

		expect(row.getAttribute("data-page")).toBe("0");
		expect(previous).toBeDisabled();
		expect(next).toBeEnabled();

		await fireEvent.click(next);

		expect(row.getAttribute("data-page")).toBe("1");
		expect(previous).toBeEnabled();
		expect(next).toBeDisabled();

		await fireEvent.click(previous);
		expect(row.getAttribute("data-page")).toBe("0");
	});

	it("marks only the small tiles of the current page as on page", async () => {
		const { container } = renderRow(makeItems(6));
		const onPage = () =>
			Array.from(container.querySelectorAll('.hero-slot[data-on-page="true"]')).map((slot) =>
				slot.querySelector("[data-hero-id]")?.getAttribute("data-hero-id")
			);

		expect(onPage()).toEqual(["uni:hat_0", "uni:hat_1", "uni:hat_2", "uni:hat_3", "uni:hat_4"]);

		await fireEvent.click(arrow("Next")!);
		expect(onPage()).toEqual(["uni:hat_0", "uni:hat_5"]);
	});

	it("hides the arrows when every small tile fits on one page", () => {
		renderRow(makeItems(5));

		expect(arrow("Previous")).toBeNull();
		expect(arrow("Next")).toBeNull();
	});

	it("shows one dot per item, the first one current", () => {
		const { container } = renderRow(makeItems(6));

		const dots = container.querySelectorAll(".hero-dots .hero-dot");
		expect(dots).toHaveLength(6);
		expect(dots[0].getAttribute("aria-current")).toBe("true");
		expect(dots[1].getAttribute("aria-current")).toBeNull();
		expect(screen.getByRole("button", { name: "Hero 2 of 6" })).toBeTruthy();
	});

	it("follows the scroll position with the current dot", async () => {
		const { container } = renderRow(makeItems(3));
		const track = container.querySelector<HTMLElement>(".hero-track")!;
		Object.defineProperty(track, "clientWidth", { configurable: true, value: 300 });
		track.scrollLeft = 600;

		await fireEvent.scroll(track);

		const dots = container.querySelectorAll(".hero-dots .hero-dot");
		expect(dots[2].getAttribute("aria-current")).toBe("true");
		expect(dots[0].getAttribute("aria-current")).toBeNull();
	});

	it("asks the screen to open the pressed tile", async () => {
		const onselect = vi.fn();
		const items = makeItems(3);
		renderRow(items, onselect);

		await fireEvent.click(screen.getByRole("button", { name: "uni:hat_1" }));

		expect(onselect).toHaveBeenCalledTimes(1);
		expect(onselect).toHaveBeenCalledWith(items[1]);
	});

	it("lays out by container queries with no auto-advance and calm motion", () => {
		const css = styleSource(heroRowSource);

		expect(css).toMatch(/container-type:\s*inline-size/);
		expect(css).toMatch(/container-name:\s*shop-hero/);
		expect(css).toMatch(/@container shop-hero \(min-width: 720px\)/);
		expect(css).toMatch(/@container shop-hero \(min-width: 480px\)/);
		expect(css).toMatch(/scroll-snap-type:\s*x mandatory/);
		expect(css).toMatch(/@media \(prefers-reduced-motion: reduce\)/);
		expect(heroRowSource).not.toMatch(/setInterval|setTimeout|autoplay/i);
	});
});
