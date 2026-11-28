import { describe, it, expect, vi, beforeEach } from "vitest";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { render, screen, fireEvent } from "@testing-library/svelte";
import { tick } from "svelte";

vi.mock("$lib/stores/navigation.svelte", async () => {
	const { navigationMock } = await import("$lib/__tests__/helpers/reactiveNavigation.svelte");
	return {
		storeNavigation: navigationMock,
		pathForScreen: (screen: string) => `/${screen}`
	};
});
vi.mock("$lib/stores/auth.svelte", () => ({ storeAuth: { username: "eldyn", avatar: "" } }));
vi.mock("$lib/stores/lobby.svelte", () => ({
	storeLobby: { isInLobby: false, current: null }
}));
vi.mock("$components/shell/shopBackdropLoader", async () => {
	const { default: mock } =
		await import("$lib/__tests__/components/shell/__fixtures__/MockShopBackdrop.svelte");
	return { loadShopBackdrop: async () => ({ default: mock }) };
});

import ShellFrame from "$components/shell/ShellFrame.svelte";
import TestChild from "./__fixtures__/TestChild.svelte";
import { storeNavContext } from "$stores/navContext.svelte";
import type { NavContext, NavContextItem } from "$stores/navContext.svelte";
import { storeMenu } from "$stores/menu.svelte";
import { storeNavigation } from "$stores/navigation.svelte";
import { resetReactiveNavigation } from "$lib/__tests__/helpers/reactiveNavigation.svelte";
import { backdropProbe } from "./__fixtures__/backdropProbe";

const SECTION_NAV_LABEL = "Section navigation";
const MENU_OPEN_ATTRIBUTE = "data-menu-open";

const ITEMS: NavContextItem[] = [
	{ id: "home", label: "Home", icon: "pixelart-icons-font-home" },
	{ id: "new", label: "New", icon: "pixelart-icons-font-zap" },
	{ id: "popular", label: "Popular", icon: "pixelart-icons-font-heart" },
	{ id: "sale", label: "Sale", icon: "pixelart-icons-font-label" },
	{ id: "cheapest", label: "Cheapest", icon: "pixelart-icons-font-coins" }
];

const OTHER_ITEMS: NavContextItem[] = [
	{ id: "avatar", label: "Avatar", icon: "pixelart-icons-font-human" },
	{ id: "cards", label: "Cards", icon: "pixelart-icons-font-card" },
	{ id: "board", label: "Board", icon: "pixelart-icons-font-grid-2x2-2" },
	{ id: "rules", label: "Rules", icon: "pixelart-icons-font-book-open" },
	{ id: "background", label: "Background", icon: "pixelart-icons-font-image" }
];

function makeContext(items: NavContextItem[] = ITEMS): NavContext {
	return { items, activeId: items[0].id, onSelect: vi.fn(), onBack: vi.fn() };
}

function renderShell() {
	return render(ShellFrame, { props: { children: TestChild } });
}

/** The backdrop loads through a dynamic import; settle that before probing it. */
async function settleBackdrop() {
	for (let attempt = 0; attempt < 20; attempt++) {
		await tick();
		await new Promise((resolve) => setTimeout(resolve, 5));
	}
	await tick();
}

function primaryNav() {
	return screen.getByRole("navigation", { name: "Primary" });
}

function moreButton() {
	return screen.getByRole("button", { name: "More" });
}

function menuOpenAttributeSet() {
	return document.body.hasAttribute(MENU_OPEN_ATTRIBUTE);
}

beforeEach(() => {
	resetReactiveNavigation();
	storeNavContext.current = undefined;
	storeMenu.close();
	document.body.removeAttribute(MENU_OPEN_ATTRIBUTE);
	backdropProbe.reset();
});

describe("ShellFrame", () => {
	it("renders the nav landmark and the wrapped content together", () => {
		renderShell();
		expect(primaryNav()).toBeInTheDocument();
		expect(screen.getByText("child content")).toBeInTheDocument();
	});

	it("renders no section nav without a nav context", () => {
		renderShell();
		expect(screen.queryByRole("navigation", { name: SECTION_NAV_LABEL })).toBeNull();
		expect(screen.queryByRole("button", { name: "Back" })).toBeNull();
		expect(primaryNav()).not.toHaveClass("shell-navbar-has-context");
	});

	it("renders the context sidebar and bottom bar when a nav context is set", () => {
		storeNavContext.current = makeContext();
		renderShell();
		expect(screen.getAllByRole("navigation", { name: SECTION_NAV_LABEL })).toHaveLength(2);
		expect(document.querySelector(".shell-context-rail .shell-context-sidebar")).not.toBeNull();
		expect(document.querySelector(".shell-context-bottom .shell-context-bar")).not.toBeNull();
		expect(screen.getByRole("button", { name: "Back" })).toBeInTheDocument();
		expect(primaryNav()).toHaveClass("shell-navbar-has-context");
	});

	it("restores the shell nav once the nav context is cleared", async () => {
		storeNavContext.current = makeContext();
		renderShell();

		storeNavContext.current = undefined;
		await tick();

		expect(screen.queryByRole("navigation", { name: SECTION_NAV_LABEL })).toBeNull();
		expect(screen.queryByRole("button", { name: "Back" })).toBeNull();
		expect(primaryNav()).not.toHaveClass("shell-navbar-has-context");
	});
});

describe("ShellFrame backdrop", () => {
	it("keeps one backdrop with the right dim across shop, decks and lobby", async () => {
		storeNavigation.current = "shop";
		renderShell();
		await settleBackdrop();
		expect(backdropProbe.live).toHaveLength(1);
		const first = backdropProbe.live[0];
		expect(first.dim).toBe(0.15);

		storeNavigation.current = "decks";
		await tick();
		expect(backdropProbe.live).toHaveLength(1);
		expect(backdropProbe.live[0]).toBe(first);
		expect(backdropProbe.live[0].dim).toBe(0.35);

		storeNavigation.current = "lobby";
		await tick();
		expect(backdropProbe.live).toHaveLength(1);
		expect(backdropProbe.live[0]).toBe(first);
		expect(backdropProbe.live[0].dim).toBe(0.3);

		expect(backdropProbe.mounts).toBe(1);
		expect(backdropProbe.unmounts).toBe(0);
	});

	it("renders no backdrop on main", async () => {
		storeNavigation.current = "main";
		renderShell();
		await settleBackdrop();

		expect(backdropProbe.live).toHaveLength(0);
		expect(backdropProbe.mounts).toBe(0);
	});
});

describe("ShellFrame menu-open body attribute", () => {
	it("tracks the primary menu", async () => {
		renderShell();
		expect(menuOpenAttributeSet()).toBe(false);

		storeMenu.open();
		await tick();
		expect(menuOpenAttributeSet()).toBe(true);

		storeMenu.close();
		await tick();
		expect(menuOpenAttributeSet()).toBe(false);
	});

	it("is set while the context More sheet is open and cleared after it closes", async () => {
		storeNavContext.current = makeContext();
		renderShell();

		await fireEvent.click(moreButton());
		expect(menuOpenAttributeSet()).toBe(true);

		await fireEvent.click(moreButton());
		expect(menuOpenAttributeSet()).toBe(false);
	});

	it("stays set when the primary menu changes while More is open", async () => {
		storeNavContext.current = makeContext();
		renderShell();
		await fireEvent.click(moreButton());

		storeMenu.open();
		await tick();
		storeMenu.close();
		await tick();

		expect(menuOpenAttributeSet()).toBe(true);
	});

	it("is cleared when the nav context goes away with More open, and More stays closed after", async () => {
		storeNavContext.current = makeContext();
		renderShell();
		await fireEvent.click(moreButton());

		storeNavContext.current = undefined;
		await tick();
		expect(menuOpenAttributeSet()).toBe(false);

		storeNavContext.current = makeContext();
		await tick();
		expect(moreButton()).toHaveAttribute("aria-expanded", "false");
		expect(menuOpenAttributeSet()).toBe(false);
	});

	it("closes More when another screen swaps in its own context", async () => {
		storeNavigation.current = "shop";
		storeNavContext.current = makeContext();
		renderShell();
		await fireEvent.click(moreButton());
		expect(menuOpenAttributeSet()).toBe(true);

		storeNavigation.current = "collection";
		storeNavContext.current = makeContext(OTHER_ITEMS);
		await tick();

		expect(moreButton()).toHaveAttribute("aria-expanded", "false");
		expect(document.querySelector(".shell-context-more-sheet")).toBeNull();
		expect(menuOpenAttributeSet()).toBe(false);
	});

	it("is removed when the shell unmounts", async () => {
		const { unmount } = renderShell();
		storeMenu.open();
		await tick();

		unmount();
		expect(menuOpenAttributeSet()).toBe(false);
	});
});

describe("ShellFrame nav context CSS", () => {
	const RAIL_MEDIA = "@media (min-width: 768px), (max-height: 599px)";
	const BOTTOM_BAR_MEDIA = "@media (max-width: 767px) and (min-height: 600px)";
	const shellSource = readFileSync(
		resolve(__dirname, "../../../components/shell/ShellFrame.svelte"),
		"utf8"
	);
	const navBarSource = readFileSync(
		resolve(__dirname, "../../../components/shell/NavBar.svelte"),
		"utf8"
	);

	function mediaBlocks(source: string, media: string): string[] {
		const blocks: string[] = [];
		let start = source.indexOf(media);
		while (start !== -1) {
			const open = source.indexOf("{", start);
			let depth = 1;
			let cursor = open + 1;
			while (depth > 0 && cursor < source.length) {
				if (source[cursor] === "{") depth++;
				if (source[cursor] === "}") depth--;
				cursor++;
			}
			blocks.push(source.slice(open + 1, cursor - 1));
			start = source.indexOf(media, cursor);
		}
		return blocks;
	}

	function hides(blocks: string[], selector: string): boolean {
		const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
		const rule = new RegExp(`${escaped}\\s*\\{[^}]*display:\\s*none`);
		return blocks.some((block) => rule.test(block));
	}

	it("hides the context bottom bar on rail layouts", () => {
		expect(hides(mediaBlocks(shellSource, RAIL_MEDIA), ".shell-context-bottom")).toBe(true);
	});

	it("hides the context rail on bottom-bar layouts", () => {
		expect(hides(mediaBlocks(shellSource, BOTTOM_BAR_MEDIA), ".shell-context-rail")).toBe(true);
	});

	it("hides the primary bottom bar while a context owns it", () => {
		expect(hides(mediaBlocks(navBarSource, BOTTOM_BAR_MEDIA), ".shell-navbar-has-context")).toBe(
			true
		);
	});
});
