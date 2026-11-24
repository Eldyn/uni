// The Shop space's three tabs: Shop, My Collection and Workshop. The compact
// (phone) mode keeps each tab as an icon plus a three-letter mark, WRK for the
// Workshop, so the third tab fits beside the identity button.

import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/svelte";

const { navState } = vi.hoisted(() => ({ navState: { current: "shop" } }));

vi.mock("$lib/stores/navigation.svelte", () => ({
	storeNavigation: {
		get current() {
			return navState.current;
		},
		goto: vi.fn(() => true)
	},
	pathForScreen: (screen: string) => `/${screen}`
}));

import ShopSpaceTabs from "$components/shell/ShopSpaceTabs.svelte";
import { storeNavigation } from "$stores/navigation.svelte";

describe("ShopSpaceTabs", () => {
	beforeEach(() => {
		navState.current = "shop";
		vi.mocked(storeNavigation.goto).mockClear();
	});

	it("renders each tab with the notched pixel border", () => {
		render(ShopSpaceTabs);

		for (const name of ["Shop", "My Collection", "Workshop", "Decks"]) {
			expect(screen.getByRole("link", { name })).toHaveClass("pixel-bordered");
		}
	});

	it("marks the Workshop WRK and Decks DCK for the compact icon mode", () => {
		render(ShopSpaceTabs);

		expect(screen.getByText("WRK")).toBeInTheDocument();
		expect(screen.getByText("DCK")).toBeInTheDocument();
		expect(screen.getByText("SHP")).toBeInTheDocument();
		expect(screen.getByText("COL")).toBeInTheDocument();
	});

	it("marks the tab the app is on", () => {
		navState.current = "workshop";
		render(ShopSpaceTabs);

		expect(screen.getByRole("link", { name: "Workshop" })).toHaveAttribute("aria-current", "page");
		expect(screen.getByRole("link", { name: "Shop" })).not.toHaveAttribute("aria-current");
	});

	it("marks the Decks tab on the Decks screen", () => {
		navState.current = "decks";
		render(ShopSpaceTabs);

		expect(screen.getByRole("link", { name: "Decks" })).toHaveAttribute("aria-current", "page");
	});

	it("switches tabs in place, without growing the history", async () => {
		render(ShopSpaceTabs);

		await fireEvent.click(screen.getByRole("link", { name: "Decks" }));

		expect(storeNavigation.goto).toHaveBeenCalledWith("decks", { replace: true });
	});
});

describe("ShopSpaceTabs compact CSS", () => {
	const source = readFileSync(
		resolve(__dirname, "../../../components/shell/ShopSpaceTabs.svelte"),
		"utf8"
	);
	const compact = source.match(
		/@media \(max-width: 767px\) and \(min-height: 600px\)\s*\{([\s\S]*?)\n\t\}/
	);

	it("hides the full label and shows the mark on the phone layout", () => {
		expect(compact).toBeTruthy();
		expect(compact![1]).toMatch(/\.shop-space-tab-label\s*\{[^}]*display:\s*none/);
		expect(compact![1]).toMatch(/\.shop-space-tab-mark\s*\{[^}]*display:\s*block/);
	});

	it("paints every tab through the pixel-bordered tokens", () => {
		expect(source).toMatch(/--pc-fill:\s*var\(--surface-deep\)/);
		expect(source).toMatch(/--pc-border:\s*var\(--border\)/);
		expect(source).toMatch(/--pc-border:\s*var\(--accent\)/);
		expect(source).not.toMatch(/border:\s*2px solid/);
	});
});
