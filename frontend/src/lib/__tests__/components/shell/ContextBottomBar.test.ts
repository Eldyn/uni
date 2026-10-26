import { describe, it, expect, vi } from "vitest";
import { render, screen, fireEvent, within } from "@testing-library/svelte";
import ContextBottomBar from "$components/shell/ContextBottomBar.svelte";
import type { NavContext, NavContextItem } from "$stores/navContext.svelte";

const ITEMS: NavContextItem[] = [
	{ id: "home", label: "Home", icon: "pixelart-icons-font-home" },
	{ id: "new", label: "New", icon: "pixelart-icons-font-zap", color: "var(--yellowCard)" },
	{ id: "popular", label: "Popular", icon: "pixelart-icons-font-heart" },
	{ id: "sale", label: "Sale", icon: "pixelart-icons-font-label" },
	{ id: "cheapest", label: "Cheapest", icon: "pixelart-icons-font-coins" },
	{ id: "wishlist", label: "Wishlist", icon: "pixelart-icons-font-bookmark" }
];

function makeContext(overrides: Partial<NavContext> = {}): NavContext {
	return {
		items: ITEMS,
		activeId: "home",
		onSelect: vi.fn(),
		onBack: vi.fn(),
		...overrides
	};
}

// `context` is also a Svelte mount option, so it must go under `props`.
function renderBar(context: NavContext) {
	return render(ContextBottomBar, { props: { context } });
}

function barButtonLabels(): (string | undefined)[] {
	return within(screen.getByRole("navigation", { name: "Section navigation" }))
		.getAllByRole("button")
		.filter((button) => button.getAttribute("role") !== "menuitem")
		.map((button) => button.textContent?.trim());
}

function moreButton() {
	return screen.getByRole("button", { name: "More" });
}

describe("ContextBottomBar", () => {
	it("renders the primary items, then More, then Back", () => {
		renderBar(makeContext());
		expect(barButtonLabels()).toEqual(["Home", "New", "Popular", "Sale", "More", "Back"]);
		expect(screen.queryByRole("button", { name: "Cheapest" })).toBeNull();
		expect(screen.queryByRole("button", { name: "Wishlist" })).toBeNull();
	});

	it("marks only the active primary item with aria-current=page", () => {
		renderBar(makeContext());
		expect(screen.getByRole("button", { name: "Home" }).getAttribute("aria-current")).toBe("page");
		expect(screen.getByRole("button", { name: "New" }).hasAttribute("aria-current")).toBe(false);
		expect(moreButton().hasAttribute("aria-current")).toBe(false);
	});

	it("calls onSelect when a primary item is clicked", async () => {
		const context = makeContext();
		renderBar(context);
		await fireEvent.click(screen.getByRole("button", { name: "Sale" }));
		expect(context.onSelect).toHaveBeenCalledWith("sale");
	});

	it("opens the More sheet with the overflow items and selects one", async () => {
		const context = makeContext();
		renderBar(context);
		expect(moreButton().getAttribute("aria-expanded")).toBe("false");
		expect(screen.queryByRole("menu")).toBeNull();

		await fireEvent.click(moreButton());
		expect(moreButton().getAttribute("aria-expanded")).toBe("true");
		const items = within(screen.getByRole("menu", { name: "More" }))
			.getAllByRole("menuitem")
			.map((item) => item.textContent?.trim());
		expect(items).toEqual(["Cheapest", "Wishlist"]);

		await fireEvent.click(screen.getByRole("menuitem", { name: "Wishlist" }));
		expect(context.onSelect).toHaveBeenCalledWith("wishlist");
		expect(screen.queryByRole("menu")).toBeNull();
		expect(moreButton().getAttribute("aria-expanded")).toBe("false");
	});

	it("marks the active overflow tile inside the sheet", async () => {
		renderBar(makeContext({ activeId: "cheapest" }));
		await fireEvent.click(moreButton());
		expect(screen.getByRole("menuitem", { name: "Cheapest" }).getAttribute("aria-current")).toBe(
			"true"
		);
		expect(screen.getByRole("menuitem", { name: "Wishlist" }).hasAttribute("aria-current")).toBe(
			false
		);
	});

	it("returns focus to More after a tile is selected", async () => {
		renderBar(makeContext());
		await fireEvent.click(moreButton());
		const tile = screen.getByRole("menuitem", { name: "Wishlist" });
		tile.focus();

		await fireEvent.click(tile);

		expect(screen.queryByRole("menu")).toBeNull();
		expect(document.activeElement).toBe(moreButton());
	});

	it("closes the sheet on Escape and returns focus to More", async () => {
		renderBar(makeContext());
		await fireEvent.click(moreButton());
		const menu = screen.getByRole("menu");
		await fireEvent.keyDown(menu, { key: "Escape" });
		expect(screen.queryByRole("menu")).toBeNull();
		expect(document.activeElement).toBe(moreButton());
	});

	it("closes the sheet on a click outside", async () => {
		renderBar(makeContext());
		await fireEvent.click(moreButton());
		await fireEvent.click(document.body);
		expect(screen.queryByRole("menu")).toBeNull();
	});

	it("toggles the sheet closed when More is clicked again", async () => {
		renderBar(makeContext());
		await fireEvent.click(moreButton());
		await fireEvent.click(moreButton());
		expect(screen.queryByRole("menu")).toBeNull();
	});

	it("calls onBack from the Back button", async () => {
		const context = makeContext();
		renderBar(context);
		await fireEvent.click(screen.getByRole("button", { name: "Back" }));
		expect(context.onBack).toHaveBeenCalledOnce();
	});

	it("marks More as the current page when an overflow item is active", () => {
		renderBar(makeContext({ activeId: "wishlist" }));
		expect(moreButton().getAttribute("aria-current")).toBe("page");
	});

	it("omits More when every item fits in the bar", () => {
		renderBar(makeContext({ items: ITEMS.slice(0, 4) }));
		expect(screen.queryByRole("button", { name: "More" })).toBeNull();
		expect(barButtonLabels()).toEqual(["Home", "New", "Popular", "Sale", "Back"]);
	});

	it("renders Search first and calls search.onOpen", async () => {
		const onOpen = vi.fn();
		renderBar(makeContext({ search: { label: "Search the shop", onOpen } }));
		expect(barButtonLabels()[0]).toBe("Search");
		await fireEvent.click(screen.getByRole("button", { name: "Search" }));
		expect(onOpen).toHaveBeenCalledOnce();
	});
});
