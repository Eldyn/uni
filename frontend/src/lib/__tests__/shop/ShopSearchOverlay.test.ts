// The shop search overlay: a modal dialog with a search field, type chips
// and a sort, over a results grid drawn by the caller's card snippet.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import { tick } from "svelte";
import SearchOverlayProbe from "./SearchOverlayProbe.svelte";
import overlaySource from "../../components/shop/ShopSearchOverlay.svelte?raw";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";
import type { CatalogueItem } from "$lib/avatar/types";
import type { ShopType } from "$lib/shop/itemTypes";
import type { RuleSetItem } from "$lib/shop/rules";
import type { SearchEntry } from "$lib/shop/shopSearch";

afterEach(cleanup);

const fixtureItems = avatarFixture().items;

function catalogueItem(id: string, patch: Partial<CatalogueItem> = {}): CatalogueItem {
	const base = fixtureItems.find((item) => item.id === id) ?? fixtureItems[4];
	return { ...base, id, ...patch };
}

function ruleSet(id: string, name: string, price: number, order: number): RuleSetItem {
	return {
		id,
		name,
		mods: ["progressive"],
		requires_mods: [],
		rarity: "rare",
		price,
		starter: false,
		hidden: false,
		unlisted: false,
		order
	};
}

const ENTRIES: SearchEntry[] = [
	{ kind: "item", item: catalogueItem("uni:eyes_wide") },
	{ kind: "item", item: catalogueItem("uni:hat_cap") },
	{ kind: "item", item: catalogueItem("uni:hat_gelato", { price: 120 }) },
	{ kind: "item", item: catalogueItem("uni:mask_bandit") },
	{ kind: "rule", item: ruleSet("uni:rules_party", "Party Rules", 250, 10) },
	{ kind: "rule", item: ruleSet("uni:rules_turbo", "Turbo Race", 30, 20) }
];

const TYPES: ShopType[] = ["avatar", "rules"];

function renderOverlay(onclose = vi.fn()) {
	const result = render(SearchOverlayProbe, {
		props: { entries: ENTRIES, types: TYPES, onclose }
	});
	return { ...result, onclose };
}

function dialog(): HTMLElement {
	return screen.getByRole("dialog");
}

function input(): HTMLInputElement {
	return dialog().querySelector<HTMLInputElement>("[data-search-input]")!;
}

function resultIds(): string[] {
	return [...dialog().querySelectorAll<HTMLElement>("[data-search-results] [data-item-id]")].map(
		(card) => card.dataset.itemId!
	);
}

async function typeQuery(text: string): Promise<void> {
	await fireEvent.input(input(), { target: { value: text } });
}

describe("ShopSearchOverlay", () => {
	it("is a modal dialog labelled by its visible title", () => {
		renderOverlay();

		const panel = dialog();
		expect(panel).toHaveAttribute("aria-modal", "true");
		const title = document.getElementById(panel.getAttribute("aria-labelledby")!);
		expect(title).toHaveTextContent("Search the shop");
		expect(title).toBeVisible();
	});

	it("moves focus to the search field on open", async () => {
		renderOverlay();
		await tick();
		await tick();

		expect(document.activeElement).toBe(input());
		expect(input()).toHaveAttribute("type", "search");
		expect(input()).toHaveAttribute("placeholder", "Search items and rules");
	});

	it("shows every entry for a whitespace-only query", async () => {
		renderOverlay();
		await typeQuery("   ");

		expect(resultIds()).toHaveLength(ENTRIES.length);
	});

	it("shows only the matching entry for a typed query", async () => {
		renderOverlay();
		await typeQuery("ela");

		expect(resultIds()).toEqual(["uni:hat_gelato"]);
	});

	it("offers All first and Rules last as type chips", () => {
		renderOverlay();

		const chips = [...dialog().querySelectorAll<HTMLElement>("[data-search-type]")];
		expect(chips.map((chip) => chip.dataset.searchType)).toEqual(["all", "avatar", "rules"]);
		expect(chips[0]).toHaveAttribute("aria-pressed", "true");
	});

	it("shows only rule sets under the Rules chip", async () => {
		renderOverlay();
		await fireEvent.click(dialog().querySelector('[data-search-type="rules"]')!);

		expect(resultIds()).toEqual(["uni:rules_party", "uni:rules_turbo"]);
		expect(dialog().querySelector('[data-search-type="rules"]')).toHaveAttribute(
			"aria-pressed",
			"true"
		);
	});

	it("reorders the results by price, high to low", async () => {
		renderOverlay();
		const sort = dialog().querySelector<HTMLSelectElement>("[data-search-sort]")!;
		await fireEvent.change(sort, { target: { value: "priceDesc" } });

		expect(resultIds()).toEqual([
			"uni:rules_party",
			"uni:mask_bandit",
			"uni:hat_gelato",
			"uni:hat_cap",
			"uni:eyes_wide",
			"uni:rules_turbo"
		]);
	});

	it("announces the results count in a live region", async () => {
		renderOverlay();
		await fireEvent.click(dialog().querySelector('[data-search-type="rules"]')!);

		const live = dialog().querySelector("[aria-live]");
		expect(live).toHaveTextContent("Results: 2");
	});

	it("shows the query and a clear button when nothing matches", async () => {
		renderOverlay();
		await typeQuery("zzz");

		const empty = dialog().querySelector("[data-search-empty]");
		expect(empty).toHaveTextContent('No results for "zzz"');
		expect(dialog().querySelector("[data-search-results] [data-item-id]")).toBeNull();
		expect(empty?.querySelector("[data-search-clear]")).toHaveTextContent("Clear search");
	});

	it("clears the query back to every entry and refocuses the field", async () => {
		renderOverlay();
		await fireEvent.click(dialog().querySelector('[data-search-type="rules"]')!);
		await typeQuery("zzz");

		await fireEvent.click(dialog().querySelector("[data-search-clear]")!);
		await tick();

		expect(input().value).toBe("");
		expect(resultIds()).toHaveLength(ENTRIES.length);
		expect(document.activeElement).toBe(input());
	});

	it("closes on Escape and hands focus back to the opener", async () => {
		const opener = document.createElement("button");
		document.body.append(opener);
		opener.focus();
		const { onclose, unmount } = renderOverlay();
		await tick();

		await fireEvent.keyDown(input(), { key: "Escape" });
		expect(onclose).toHaveBeenCalledOnce();

		unmount();
		expect(document.activeElement).toBe(opener);
		opener.remove();
	});

	it("closes from its close button", async () => {
		const { onclose } = renderOverlay();
		await fireEvent.click(screen.getByRole("button", { name: "Close search" }));

		expect(onclose).toHaveBeenCalledOnce();
	});

	it("keeps Tab inside the dialog", async () => {
		renderOverlay();
		await tick();
		await tick();
		const close = screen.getByRole("button", { name: "Close search" });
		const focusables = [
			...dialog().querySelectorAll<HTMLElement>("button:not([tabindex='-1']), input, select")
		];
		const last = focusables[focusables.length - 1];
		last.focus();

		await fireEvent.keyDown(last, { key: "Tab" });

		expect(dialog().contains(document.activeElement)).toBe(true);
		expect(document.activeElement).toBe(focusables[0]);
		expect(focusables).toContain(close);
	});

	it("sizes itself to the visual viewport while open", async () => {
		const fakeViewport = Object.assign(new EventTarget(), { height: 500 });
		const addSpy = vi.spyOn(fakeViewport, "addEventListener");
		const removeSpy = vi.spyOn(fakeViewport, "removeEventListener");
		vi.stubGlobal("visualViewport", fakeViewport);
		try {
			const { unmount } = renderOverlay();
			await tick();
			const viewportHeight = () => dialog().style.getPropertyValue("--search-viewport-height");

			expect(viewportHeight()).toBe("500px");

			fakeViewport.height = 320;
			fakeViewport.dispatchEvent(new Event("resize"));
			expect(viewportHeight()).toBe("320px");

			fakeViewport.height = 300;
			fakeViewport.dispatchEvent(new Event("scroll"));
			expect(viewportHeight()).toBe("300px");

			unmount();
			const added = addSpy.mock.calls.map(([type, listener]) => [type, listener]);
			const removed = removeSpy.mock.calls.map(([type, listener]) => [type, listener]);
			expect(added.map(([type]) => type).sort()).toEqual(["resize", "scroll"]);
			expect(removed).toEqual(expect.arrayContaining(added));
		} finally {
			vi.unstubAllGlobals();
		}
	});

	it("leaves the size to CSS when there is no visual viewport", async () => {
		vi.stubGlobal("visualViewport", undefined);
		try {
			renderOverlay();
			await tick();

			expect(dialog().style.getPropertyValue("--search-viewport-height")).toBe("");
		} finally {
			vi.unstubAllGlobals();
		}
	});

	it("goes full screen in the bottom-bar layout and centres a panel on the rail", () => {
		// jsdom has no layout, so the breakpoints are pinned in the source.
		expect(overlaySource).toMatch(/@media \(max-width: 767px\) and \(min-height: 600px\)/);
		expect(overlaySource).toMatch(
			/height: 100%;\s*height: var\(--search-viewport-height, 100dvh\);/
		);
		expect(overlaySource).toMatch(/pixel-bordered/);
	});
});
