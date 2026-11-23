// The shop home hero row: one large tile and the small tiles, laid out by
// container queries (wide 2x2 grid, medium stack, narrow swipe carousel).
// jsdom cannot evaluate container queries, so these tests check the DOM and
// the paging state, and read the source for the CSS contract. jsdom applies
// only the narrow base style, which hides the arrows, so tests find them by
// their aria-label.

import { tick } from "svelte";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import type { CatalogueItem } from "$lib/avatar/types";
import type { RuleSetItem } from "$lib/shop/rules";
import type { HeroEntry } from "$lib/shop/shopRows";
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

import HeroRow, { MEDIUM_MIN_WIDTH, WIDE_MIN_WIDTH } from "$components/shop/HeroRow.svelte";
import heroRowSource from "../../components/shop/HeroRow.svelte?raw";
import ruleSetHeroSource from "../../components/shop/RuleSetHero.svelte?raw";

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

const PARTY_RULES: RuleSetItem = {
	id: "uni:rules_party",
	name: "Party Rules",
	mods: ["progressive", "draw_stacking"],
	requires_mods: [],
	rarity: "rare",
	price: 250,
	starter: false,
	hidden: false,
	unlisted: false,
	order: 10
};

function itemEntries(items: CatalogueItem[]): HeroEntry[] {
	return items.map((item) => ({ kind: "item", item }));
}

function renderEntries(entries: HeroEntry[], onselect = vi.fn(), owned = new Set<string>()) {
	return render(HeroRow, {
		props: { entries, loadout: fullLoadout(), onselect, owned }
	});
}

function renderRow(items: CatalogueItem[], onselect = vi.fn()) {
	return renderEntries(itemEntries(items), onselect);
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
		expect(previous.getAttribute("aria-disabled")).toBe("true");
		expect(next.getAttribute("aria-disabled")).toBe("false");

		await fireEvent.click(next);

		expect(row.getAttribute("data-page")).toBe("1");
		expect(previous.getAttribute("aria-disabled")).toBe("false");
		expect(next.getAttribute("aria-disabled")).toBe("true");

		await fireEvent.click(previous);
		expect(row.getAttribute("data-page")).toBe("0");
	});

	it("draws the arrow border along the notched corners", () => {
		renderRow(makeItems(6));

		for (const label of ["Previous", "Next"]) {
			const button = arrow(label)!;
			expect(button).toHaveClass("pixel-bordered");
			expect(button).not.toHaveClass("pixel-corners");
		}

		const css = styleSource(heroRowSource);
		const rule = css.match(/\.hero-arrow\s*\{([^}]*)\}/)![1];
		expect(rule).toMatch(/--pc-border:\s*var\(--accent\)/);
		expect(rule).toMatch(/--pc-fill:\s*var\(--surface-deep\)/);
		expect(rule).not.toMatch(/border:\s*2px solid/);
		expect(rule).not.toMatch(/background:/);
		expect(css).toMatch(
			/\.hero-arrow:hover:not\(\[aria-disabled="true"\]\)\s*\{[^}]*--pc-fill:\s*color-mix/
		);
		expect(css).toMatch(/\.hero-arrow\[aria-disabled="true"\]\s*\{[^}]*--pc-border:/);
	});

	it("keeps the end arrows focusable and makes them do nothing", async () => {
		const { container } = renderRow(makeItems(6));
		const row = container.querySelector(".hero-row")!;
		const previous = arrow("Previous")!;
		const next = arrow("Next")!;

		expect(previous).toBeEnabled();
		await fireEvent.click(previous);
		expect(row.getAttribute("data-page")).toBe("0");

		await fireEvent.click(next);
		next.focus();
		await fireEvent.click(next);

		expect(row.getAttribute("data-page")).toBe("1");
		expect(next).toBeEnabled();
		expect(document.activeElement).toBe(next);
	});

	it("tells the CSS how many small tiles the current page holds", async () => {
		const { container } = renderRow(makeItems(6));
		const row = container.querySelector(".hero-row")!;
		const positions = () =>
			Array.from(container.querySelectorAll('.hero-slot[data-on-page="true"]')).map((slot) =>
				slot.getAttribute("data-page-position")
			);

		expect(row.getAttribute("data-page-smalls")).toBe("4");
		expect(positions()).toEqual(["0", "1", "2", "3", "4"]);

		await fireEvent.click(arrow("Next")!);

		expect(row.getAttribute("data-page-smalls")).toBe("1");
		expect(positions()).toEqual(["0", "1"]);
	});

	it("reports no small tiles for a lone item", () => {
		const { container } = renderRow(makeItems(1));

		expect(container.querySelector(".hero-row")?.getAttribute("data-page-smalls")).toBe("0");
	});

	it("names itself a carousel only in the narrow layout", () => {
		const { container } = renderRow(makeItems(3));

		expect(container.querySelector(".hero-row")?.hasAttribute("aria-roledescription")).toBe(false);
		expect(container.querySelector(".hero-slot")?.hasAttribute("aria-roledescription")).toBe(false);
		expect(heroRowSource).toMatch(/isCarousel \? "carousel" : undefined/);
		expect(heroRowSource).toMatch(/isCarousel \? "slide" : undefined/);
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
		expect(screen.getByRole("button", { name: "Featured 2 of 6" })).toBeTruthy();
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

	it("keeps the current dot in range when the items shrink", async () => {
		const { container, rerender } = renderRow(makeItems(3));
		const track = container.querySelector<HTMLElement>(".hero-track")!;
		Object.defineProperty(track, "clientWidth", { configurable: true, value: 300 });
		track.scrollLeft = 600;
		await fireEvent.scroll(track);

		await rerender({ entries: itemEntries(makeItems(2)) });

		const dots = container.querySelectorAll(".hero-dots .hero-dot");
		expect(dots).toHaveLength(2);
		expect(dots[1].getAttribute("aria-current")).toBe("true");
	});

	it("goes back to the first page when the layout changes", async () => {
		let resize: ((entries: { contentRect: { width: number } }[]) => void) | null = null;
		vi.stubGlobal(
			"ResizeObserver",
			class {
				constructor(callback: typeof resize) {
					resize = callback;
				}
				observe() {}
				disconnect() {}
			}
		);
		try {
			const { container } = renderRow(makeItems(6));
			const row = container.querySelector(".hero-row")!;
			resize!([{ contentRect: { width: WIDE_MIN_WIDTH } }]);
			await fireEvent.click(arrow("Next")!);
			expect(row.getAttribute("data-page")).toBe("1");

			resize!([{ contentRect: { width: MEDIUM_MIN_WIDTH } }]);
			await tick();

			expect(row.getAttribute("data-page")).toBe("0");
			expect(row.getAttribute("data-page-smalls")).toBe("2");
		} finally {
			vi.unstubAllGlobals();
		}
	});

	it("asks the screen to open the pressed tile", async () => {
		const onselect = vi.fn();
		const items = makeItems(3);
		renderRow(items, onselect);

		await fireEvent.click(screen.getByRole("button", { name: "uni:hat_1" }));

		expect(onselect).toHaveBeenCalledTimes(1);
		expect(onselect).toHaveBeenCalledWith({ kind: "item", item: items[1] });
	});

	it("draws a rule-set hero with its badge, name, mods and price", () => {
		const { container } = renderEntries([{ kind: "rule", item: PARTY_RULES }]);

		const hero = container.querySelector<HTMLElement>(`[data-hero-id="${PARTY_RULES.id}"]`)!;
		expect(hero).toBeTruthy();
		expect(hero.dataset.size).toBe("large");
		expect(hero).toHaveTextContent("[RULESET]");
		expect(hero).toHaveTextContent("Party Rules");
		expect(hero).toHaveTextContent("Mods: 2");
		expect(hero).toHaveTextContent("250");
		expect(hero).not.toHaveTextContent("OWNED");
		expect(hero.querySelector(".rule-hero-badge")?.getAttribute("aria-hidden")).toBe("true");
	});

	it("clamps the rule-set name and drops the mods line on a small tile", () => {
		const css = styleSource(ruleSetHeroSource);

		expect(css).toMatch(
			/\[data-size="small"\] \.rule-hero-name\s*\{[^}]*-webkit-line-clamp:\s*2;[^}]*line-clamp:\s*2;/
		);
		expect(css).toMatch(/\[data-size="small"\] \.rule-hero-mods\s*\{[^}]*display:\s*none;/);
	});

	it("keeps the badge text off the rarity colour so it stays readable", () => {
		const badgeRule = styleSource(ruleSetHeroSource).match(/\.rule-hero-badge\s*\{[^}]*\}/)![0];

		expect(badgeRule).toMatch(/--pc-fill:\s*var\(--surface-deep\);/);
		expect(badgeRule).toMatch(/--pc-border:\s*var\(--rarity-colour\);/);
		expect(badgeRule).toMatch(/\scolor:\s*var\(--text-h\);/);
	});

	it("marks an owned rule-set hero instead of showing its price", () => {
		const { container } = renderEntries(
			[{ kind: "rule", item: PARTY_RULES }],
			vi.fn(),
			new Set([PARTY_RULES.id])
		);

		const hero = container.querySelector<HTMLElement>(`[data-hero-id="${PARTY_RULES.id}"]`)!;
		expect(hero).toHaveTextContent("OWNED");
		expect(hero).not.toHaveTextContent("250");
	});

	it("opens a rule-set hero and keeps every tile one tab stop", async () => {
		const onselect = vi.fn();
		const [first] = makeItems(1);
		const { container } = renderEntries(
			[
				{ kind: "item", item: first },
				{ kind: "rule", item: PARTY_RULES }
			],
			onselect
		);

		const buttons = [...container.querySelectorAll<HTMLButtonElement>("[data-hero-id] button")];
		expect(buttons).toHaveLength(2);
		expect(buttons.every((button) => button.tabIndex === 0)).toBe(true);
		expect(
			container.querySelector(`[data-hero-id="${PARTY_RULES.id}"]`)?.getAttribute("data-size")
		).toBe("small");

		await fireEvent.click(screen.getByRole("button", { name: "Party Rules" }));

		expect(onselect).toHaveBeenCalledWith({ kind: "rule", item: PARTY_RULES });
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

	it("keeps the @container widths equal to the JS layout widths", () => {
		const css = styleSource(heroRowSource);

		expect(css).toContain(`@container shop-hero (min-width: ${WIDE_MIN_WIDTH}px)`);
		expect(css).toContain(`@container shop-hero (min-width: ${MEDIUM_MIN_WIDTH}px)`);
	});

	it("fills the row when a page holds fewer tiles than the grid", () => {
		const css = styleSource(heroRowSource);

		expect(css).toMatch(/\.hero-slot\.hero-lead:only-child\s*\{\s*grid-column:\s*1 \/ -1;/);
		expect(css).toMatch(
			/\[data-page-smalls="1"\] \.hero-slot\[data-page-position="1"\]\s*\{\s*grid-row:\s*span 2;/
		);
		expect(css).toMatch(
			/\[data-page-smalls="1"\] \.hero-slot\[data-page-position="1"\]\s*\{\s*grid-column:\s*span 2;/
		);
		expect(css).toMatch(
			/\[data-page-smalls="2"\] \.hero-slot:not\(\.hero-lead\)\s*\{\s*grid-row:\s*span 2;/
		);
		expect(css).toMatch(
			/\[data-page-smalls="3"\] \.hero-slot\[data-page-position="3"\]\s*\{\s*grid-column:\s*span 2;/
		);
	});

	it("puts the snap stop on the slides, outside the motion block", () => {
		const css = styleSource(heroRowSource);
		const reducedMotion = css.slice(css.indexOf("@media (prefers-reduced-motion: reduce)"));

		expect(css).toMatch(/\.hero-slot\s*\{[^}]*scroll-snap-stop:\s*always;/);
		expect(css).not.toMatch(/\.hero-track\s*\{[^}]*scroll-snap-stop/);
		expect(reducedMotion.slice(0, reducedMotion.indexOf("@container"))).not.toContain(
			"scroll-snap-stop"
		);
	});
});
