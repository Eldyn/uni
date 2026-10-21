// The marketplace secondary sidebar: a vertical icon rail with one button per
// section, each carrying a tooltip and an accessible name. The active section
// is the current page and carries a left marker.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import ShopSidebar from "$components/shop/ShopSidebar.svelte";
import sidebarSource from "../../components/shop/ShopSidebar.svelte?raw";

const LINKS = [
	{ id: "featured", label: "Featured" },
	{ id: "popular", label: "Popular" },
	{ id: "new", label: "New" },
	{ id: "wishlist", label: "Wishlist" },
	{ id: "character", label: "Character" },
	{ id: "table", label: "Table" },
	{ id: "collections", label: "Collections" },
	{ id: "rules", label: "Rules" }
] as const;

function renderSidebar(active: string = "featured") {
	return render(ShopSidebar, {
		props: {
			active,
			onselect: vi.fn(),
			label: "Shop categories",
			links: LINKS
		}
	});
}

afterEach(cleanup);

describe("ShopSidebar", () => {
	it("renders one rail button per section by accessible name", () => {
		renderSidebar();

		expect(
			screen.getAllByRole("button").map((button) => button.getAttribute("aria-label"))
		).toEqual([
			"Featured",
			"Popular",
			"New",
			"Wishlist",
			"Character",
			"Table",
			"Collections",
			"Rules"
		]);
	});

	it("uses every button's label as its tooltip", () => {
		renderSidebar();

		for (const link of LINKS) {
			expect(screen.getByRole("button", { name: link.label })).toHaveAttribute("title", link.label);
		}
	});

	it("shows icons instead of text labels", () => {
		const { container } = renderSidebar();

		const nav = container.querySelector(".shop-sidebar");
		expect(nav?.textContent?.trim()).toBe("");
		expect(nav?.querySelectorAll(".pia")).toHaveLength(LINKS.length);
	});

	it("marks only the active section with the accent marker", () => {
		const { container } = renderSidebar("table");

		const active = screen.getByRole("button", { name: "Table" });
		expect(active).toHaveAttribute("aria-current", "page");
		expect(active).toHaveAttribute("data-active", "true");
		expect(active.querySelector(".shop-rail-marker")).toBeInTheDocument();
		expect(container.querySelectorAll(".shop-rail-marker")).toHaveLength(1);

		const idle = screen.getByRole("button", { name: "Featured" });
		expect(idle).not.toHaveAttribute("aria-current");
		expect(idle).toHaveAttribute("data-active", "false");
		expect(idle.querySelector(".shop-rail-marker")).toBeNull();
	});

	it("paints the rail on the secondary sidebar colour", () => {
		expect(sidebarSource).toMatch(/\.shop-sidebar\s*\{[^}]*background:\s*var\(--surface-deep\)/);
	});

	it("reports the clicked section", async () => {
		const onselect = vi.fn();
		render(ShopSidebar, {
			props: {
				active: "featured",
				onselect,
				label: "Shop categories",
				links: LINKS
			}
		});

		await fireEvent.click(screen.getByRole("button", { name: "Wishlist" }));
		expect(onselect).toHaveBeenCalledWith("wishlist");
	});
});
