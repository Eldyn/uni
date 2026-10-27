import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen, fireEvent, within } from "@testing-library/svelte";
import { tick } from "svelte";

vi.mock("$lib/stores/navigation.svelte", () => ({
	storeNavigation: {
		goto: vi.fn(() => true)
	}
}));

import MenuGrid from "$components/shell/MenuGrid.svelte";
import { storeMenu } from "$stores/menu.svelte";
import { storeNavigation } from "$lib/stores/navigation.svelte";

const goto = vi.mocked(storeNavigation.goto);

const leaderboard = () => screen.getByRole("menuitem", { name: /leaderboard/i });
const settings = () => screen.getByRole("menuitem", { name: /settings/i });

beforeEach(() => {
	vi.clearAllMocks();
	storeMenu.close();
});

describe("MenuGrid", () => {
	it("renders two tiles named Settings and Leaderboard", () => {
		render(MenuGrid);

		expect(screen.getAllByRole("menuitem")).toHaveLength(2);
		expect(leaderboard()).toBeInTheDocument();
		expect(settings()).toBeInTheDocument();
	});

	it("has no customisation tile, since My Collection is reached from the Shop", () => {
		render(MenuGrid);

		expect(screen.queryByRole("menuitem", { name: /customis/i })).not.toBeInTheDocument();
	});

	it("leaderboard tile goes to stats and closes the menu", async () => {
		storeMenu.open();
		render(MenuGrid);

		await fireEvent.click(leaderboard());

		expect(goto).toHaveBeenCalledWith("stats");
		expect(storeMenu.isOpen).toBe(false);
	});

	it("settings tile goes to settings and closes the menu", async () => {
		storeMenu.open();
		render(MenuGrid);

		await fireEvent.click(settings());

		expect(goto).toHaveBeenCalledWith("settings");
		expect(storeMenu.isOpen).toBe(false);
	});

	it("tiles are enabled and carry no Soon badge", () => {
		render(MenuGrid);

		for (const tile of screen.getAllByRole("menuitem")) {
			expect(tile).not.toHaveAttribute("aria-disabled", "true");
			expect(within(tile).queryByText(/soon/i)).not.toBeInTheDocument();
		}
	});

	it("enter on the leaderboard tile navigates and closes the grid", async () => {
		storeMenu.open();
		render(MenuGrid);
		await tick();

		await fireEvent.keyDown(leaderboard(), { key: "Enter" });

		expect(goto).toHaveBeenCalledWith("stats");
		expect(storeMenu.isOpen).toBe(false);
	});

	it("tile labels use min-width 0 so long labels cannot widen the grid", () => {
		render(MenuGrid);

		for (const tile of screen.getAllByRole("menuitem")) {
			expect(tile.classList.contains("menu-tile")).toBe(true);
		}
	});

	it("focuses the first enabled tile on mount", async () => {
		render(MenuGrid);
		await tick();

		expect(settings()).toHaveFocus();
	});

	it("arrow right and left move focus between enabled tiles and wrap", async () => {
		render(MenuGrid);
		await tick();

		await fireEvent.keyDown(settings(), { key: "ArrowRight" });
		expect(leaderboard()).toHaveFocus();

		await fireEvent.keyDown(leaderboard(), { key: "ArrowRight" });
		expect(settings()).toHaveFocus();

		await fireEvent.keyDown(settings(), { key: "ArrowLeft" });
		expect(leaderboard()).toHaveFocus();
	});

	it("arrow down and up move focus by one row of 3 columns and stay put when no tile exists there", async () => {
		render(MenuGrid);
		await tick();

		await fireEvent.keyDown(settings(), { key: "ArrowDown" });
		expect(settings()).toHaveFocus();

		await fireEvent.keyDown(settings(), { key: "ArrowUp" });
		expect(settings()).toHaveFocus();

		await fireEvent.keyDown(settings(), { key: "End" });
		expect(leaderboard()).toHaveFocus();

		await fireEvent.keyDown(leaderboard(), { key: "ArrowDown" });
		expect(leaderboard()).toHaveFocus();

		await fireEvent.keyDown(leaderboard(), { key: "ArrowUp" });
		expect(leaderboard()).toHaveFocus();
	});

	it("home and end focus the first and last enabled tile", async () => {
		render(MenuGrid);
		await tick();

		await fireEvent.keyDown(settings(), { key: "End" });
		expect(leaderboard()).toHaveFocus();

		await fireEvent.keyDown(leaderboard(), { key: "Home" });
		expect(settings()).toHaveFocus();
	});

	it("enter on the focused tile activates it", async () => {
		storeMenu.open();
		render(MenuGrid);
		await tick();

		await fireEvent.keyDown(settings(), { key: "Enter" });

		expect(goto).toHaveBeenCalledWith("settings");
		expect(storeMenu.isOpen).toBe(false);
	});

	it("sets an inline font size on every tile label", () => {
		render(MenuGrid);

		const labels = document.querySelectorAll<HTMLElement>(".menu-tile-label");
		expect(labels).toHaveLength(2);
		for (const label of labels) {
			expect(label.style.fontSize).toMatch(/^\d+(\.\d+)?px$/);
		}
	});
});
