import { describe, it, expect, vi } from "vitest";
import { render, screen, fireEvent, within } from "@testing-library/svelte";
import ContextSidebar from "$components/shell/ContextSidebar.svelte";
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
		activeId: "popular",
		onSelect: vi.fn(),
		onBack: vi.fn(),
		...overrides
	};
}

// `context` is also a Svelte mount option, so it must go under `props`.
function renderSidebar(context: NavContext) {
	return render(ContextSidebar, { props: { context } });
}

function sectionNav() {
	return screen.getByRole("navigation", { name: "Section navigation" });
}

describe("ContextSidebar", () => {
	it("renders a navigation landmark named Section navigation", () => {
		renderSidebar(makeContext());
		expect(sectionNav()).toBeTruthy();
	});

	it("renders every item as a button in order", () => {
		renderSidebar(makeContext());
		const labels = within(sectionNav())
			.getAllByRole("button")
			.map((button) => button.textContent?.trim());
		expect(labels).toEqual(ITEMS.map((item) => item.label));
	});

	it("marks only the active item with aria-current=page", () => {
		renderSidebar(makeContext());
		for (const item of ITEMS) {
			const button = screen.getByRole("button", { name: item.label });
			if (item.id === "popular") expect(button.getAttribute("aria-current")).toBe("page");
			else expect(button.hasAttribute("aria-current")).toBe(false);
		}
	});

	it("calls onSelect with the item id on click", async () => {
		const context = makeContext();
		renderSidebar(context);
		await fireEvent.click(screen.getByRole("button", { name: "Sale" }));
		expect(context.onSelect).toHaveBeenCalledWith("sale");
	});

	it("applies the item colour, falling back to the accent", () => {
		renderSidebar(makeContext());
		const colored = screen.getByRole("button", { name: "New" });
		const plain = screen.getByRole("button", { name: "Home" });
		expect(colored.style.getPropertyValue("--nav-item-color")).toBe("var(--yellowCard)");
		expect(plain.style.getPropertyValue("--nav-item-color")).toBe("var(--accent)");
	});

	it("omits the search button when the context has no search", () => {
		renderSidebar(makeContext());
		expect(screen.queryByRole("button", { name: "Search the shop" })).toBeNull();
	});

	it("renders a search button first that calls search.onOpen", async () => {
		const onOpen = vi.fn();
		renderSidebar(makeContext({ search: { label: "Search the shop", onOpen } }));
		const buttons = within(sectionNav()).getAllByRole("button");
		expect(buttons[0].textContent?.trim()).toBe("Search the shop");
		expect(buttons).toHaveLength(ITEMS.length + 1);
		await fireEvent.click(buttons[0]);
		expect(onOpen).toHaveBeenCalledOnce();
	});

	it("does not render a back button", () => {
		renderSidebar(makeContext({ search: { label: "Search", onOpen: vi.fn() } }));
		expect(screen.queryByRole("button", { name: /back/i })).toBeNull();
	});
});
