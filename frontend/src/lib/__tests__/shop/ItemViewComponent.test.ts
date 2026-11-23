// The shop item view: a preview stage with Isolated / On me modes for an
// avatar part and Game / Art modes for a table cosmetic, an info
// column (name, rarity, type plate, NEW flag, rule-set mods) and a sticky
// action bar (wishlist toggle and the buy / use / owned button).

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, waitFor, within } from "@testing-library/svelte";
import type { CatalogueItem } from "$lib/avatar/types";
import type { RuleSetItem } from "$lib/shop/rules";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		url: "blob:view",
		set: vi.fn(),
		destroy: vi.fn()
	})
}));

const availability = vi.hoisted(() => ({ game: true }));

vi.mock("$lib/gamePreview/previewAvailability", () => ({
	gamePreviewAvailable: () => availability.game
}));

vi.mock("$components/shop/GamePreviewStage.svelte", async () => {
	const { default: stage } = await import("./MockGamePreviewStage.svelte");
	return { default: stage };
});

import ItemView from "$components/shop/ItemView.svelte";
import { storeI18n } from "$stores/i18n.svelte";
import { stageProbe } from "./stageProbe";
import viewSource from "../../components/shop/ItemView.svelte?raw";
import chatDockSource from "../../components/chat/ChatDock.svelte?raw";

const NOW = Date.parse("2026-10-27T12:00:00Z");
const DAY_MS = 24 * 60 * 60 * 1000;

function catalogueItem(id: string): CatalogueItem {
	const item = avatarFixture().items.find((entry) => entry.id === id);
	if (!item) throw new Error(`missing fixture item ${id}`);
	return item;
}

function cardFaceItem(): CatalogueItem {
	return {
		id: "uni:face_neon",
		slot: "card_face",
		name: "Neon",
		asset: { kind: "still", path: "cards/faces/uni_face_neon" },
		regions: 0,
		rarity: "rare",
		price: 300
	} as CatalogueItem;
}

function saleItem(): CatalogueItem {
	return {
		...catalogueItem("uni:eyes_wide"),
		price: 100,
		sale: {
			price: 60,
			from: new Date(NOW - DAY_MS).toISOString(),
			until: new Date(NOW + DAY_MS).toISOString()
		}
	};
}

function ruleSetItem(): RuleSetItem {
	return {
		id: "uni:rules_party",
		name: "Party",
		mods: ["seven_zero", "jump_in"],
		requires_mods: [],
		rarity: "epic",
		price: 400,
		starter: false,
		hidden: false,
		unlisted: false,
		order: 1
	};
}

function renderView(item: CatalogueItem | RuleSetItem, props: Record<string, unknown> = {}) {
	const onbuy = vi.fn();
	const ontoggle = vi.fn();
	const onclose = vi.fn();
	const utils = render(ItemView, {
		props: {
			item,
			owned: false,
			viewer: fullLoadout(),
			wishlisted: false,
			wishlistCount: 3,
			showWishlist: true,
			nowMs: NOW,
			onbuy,
			ontoggle,
			onclose,
			...props
		}
	});
	return { onbuy, ontoggle, onclose, ...utils };
}

beforeEach(() => {
	setCatalogueForTest(avatarFixture());
	availability.game = true;
	stageProbe.reset();
});

afterEach(cleanup);

describe("ItemView info", () => {
	it("shows the name, the rarity label and the type plate", () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"));

		expect(screen.getByRole("heading", { level: 2 })).toBeInTheDocument();
		expect(container.querySelector(".view-rarity")).toHaveTextContent(/common|rare|epic/i);
		const plate = container.querySelector(".type-plate");
		expect(plate?.getAttribute("data-type")).toBe("avatar");
		expect(plate).toHaveTextContent("Avatar");
	});

	it("falls back to the catalogue name when the item has no message", () => {
		renderView(cardFaceItem());

		expect(screen.getByRole("heading", { level: 2 })).toHaveTextContent("Neon");
	});

	it("flags a new item", () => {
		const item = { ...catalogueItem("uni:eyes_wide"), added: new Date(NOW - DAY_MS).toISOString() };
		const { container } = renderView(item);

		expect(container.querySelector(".new-flag")).toHaveTextContent("NEW");
	});

	it("focuses the heading on mount", () => {
		const focus = vi.spyOn(HTMLElement.prototype, "focus");
		renderView(catalogueItem("uni:eyes_wide"));
		expect(focus).toHaveBeenCalledWith({ preventScroll: true });
		focus.mockRestore();

		const heading = screen.getByRole("heading", { level: 2 });
		expect(heading.getAttribute("tabindex")).toBe("-1");
		expect(document.activeElement).toBe(heading);
	});
});

describe("ItemView preview modes", () => {
	it("offers Isolated and On me for an avatar part, Isolated first", () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"));

		const group = screen.getByRole("radiogroup", { name: "Preview mode" });
		expect(group).toHaveClass("mode-toggle");
		const radios = screen.getAllByRole("radio");
		expect(radios).toHaveLength(2);
		expect(screen.getByRole("radio", { name: "Isolated" })).toHaveAttribute("aria-checked", "true");
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("isolated");
	});

	it("switches the stage to on me on click", async () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"));

		await fireEvent.click(screen.getByRole("radio", { name: "On me" }));

		expect(screen.getByRole("radio", { name: "On me" })).toHaveAttribute("aria-checked", "true");
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("onme");
	});

	it("moves the checked mode with the arrow keys", async () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"));
		const isolated = screen.getByRole("radio", { name: "Isolated" });
		const onMe = screen.getByRole("radio", { name: "On me" });
		expect(isolated).toHaveAttribute("tabindex", "0");
		expect(onMe).toHaveAttribute("tabindex", "-1");

		await fireEvent.keyDown(isolated, { key: "ArrowRight" });
		expect(onMe).toHaveAttribute("aria-checked", "true");
		expect(onMe).toHaveAttribute("tabindex", "0");
		expect(document.activeElement).toBe(onMe);
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("onme");

		await fireEvent.keyDown(onMe, { key: "ArrowLeft" });
		expect(isolated).toHaveAttribute("aria-checked", "true");
		expect(document.activeElement).toBe(isolated);
	});

	it("offers Game and Art for a table cosmetic and opens on Game", async () => {
		const { container } = renderView(cardFaceItem());

		screen.getByRole("radiogroup", { name: "Preview mode" });
		const radios = screen.getAllByRole("radio");
		expect(radios.map((radio) => radio.textContent?.trim())).toEqual(["Game", "Art"]);
		expect(screen.getByRole("radio", { name: "Game" })).toHaveAttribute("aria-checked", "true");
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("game");
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		expect(stageProbe.latest?.override).toEqual({ card_face: "uni:face_neon" });
	});

	it.each([
		["card_back", "cards/backs/stars.png"],
		["playmat", "playmat/dusk.png"],
		["background", "backdrops/midnight.png"]
	] as const)("previews a %s in the game with the item as the override", async (slot, path) => {
		const item = { ...cardFaceItem(), id: `uni:${slot}_x`, slot, asset: { kind: "still", path } };
		renderView(item as CatalogueItem);

		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		expect(stageProbe.latest?.override).toEqual({ [slot]: `uni:${slot}_x` });
		expect(stageProbe.latest?.posterUrl).toBe(`/assets/${path}`);
	});

	it("keeps the Game and Art picker and opens on the art without a runnable game", () => {
		availability.game = false;
		const { container } = renderView(cardFaceItem());

		// INFO: the picker stays so every table cosmetic offers the same modes;
		//       jsdom cannot resolve the computed styles of the card layers, so
		//       `hidden: true` skips its accessibility pass.
		const group = screen.getByRole("radiogroup", { name: "Preview mode", hidden: true });
		expect(group).toBeInTheDocument();
		expect(
			within(group)
				.getAllByRole("radio")
				.map((radio) => radio.textContent?.trim())
		).toEqual(["Game", "Art"]);
		expect(within(group).getByRole("radio", { name: "Art" })).toHaveAttribute(
			"aria-checked",
			"true"
		);
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("poster");
		expect(stageProbe.mounts).toBe(0);
	});

	it("offers no picker and only the art for a set", () => {
		const { container } = renderView(catalogueItem("uni:set_suit"));

		expect(screen.queryByRole("radiogroup")).toBeNull();
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("poster");
	});

	it("keeps a single game stage while the modes switch", async () => {
		const { container } = renderView(cardFaceItem());
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));

		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));
		expect(stageProbe.live).toHaveLength(0);
		expect(container.querySelector(".item-stage")?.getAttribute("data-mode")).toBe("poster");

		await fireEvent.click(screen.getByRole("radio", { name: "Game" }));
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));
		await fireEvent.click(screen.getByRole("radio", { name: "Game" }));
		expect(stageProbe.live).toHaveLength(1);
		expect(stageProbe.mounts).toBe(2);
	});

	it("moves between Game and Art with the arrow keys and Home / End", async () => {
		renderView(cardFaceItem());
		const game = screen.getByRole("radio", { name: "Game" });
		const art = screen.getByRole("radio", { name: "Art" });

		await fireEvent.keyDown(game, { key: "ArrowRight" });
		expect(art).toHaveAttribute("aria-checked", "true");
		expect(document.activeElement).toBe(art);

		await fireEvent.keyDown(art, { key: "Home" });
		expect(game).toHaveAttribute("aria-checked", "true");
		await fireEvent.keyDown(game, { key: "End" });
		expect(art).toHaveAttribute("aria-checked", "true");
	});

	it("drops the game stage when the view closes", async () => {
		const { unmount } = renderView(cardFaceItem());
		await waitFor(() => expect(stageProbe.live).toHaveLength(1));

		unmount();

		expect(stageProbe.live).toHaveLength(0);
	});

	it("names the Game and Art modes in the player's language", async () => {
		await storeI18n.setLocale("de");
		try {
			renderView(cardFaceItem());
			expect(screen.getByRole("radio", { name: "Spiel" })).toBeInTheDocument();
			expect(screen.getByRole("radio", { name: "Bild" })).toBeInTheDocument();
		} finally {
			await storeI18n.setLocale("en");
		}
	});

	it("draws the toggle as a pixel-bordered group with 44px options", () => {
		expect(viewSource).toMatch(/class="mode-toggle pixel-bordered"/);
		expect(viewSource).toMatch(/\.mode-option\s*\{[^}]*min-width:\s*44px;[^}]*min-height:\s*44px/);
	});

	it("gives a table cosmetic one 4:3 slot in the Game and Art modes", async () => {
		expect(viewSource).toMatch(/\.view-stage\[data-shape="wide"\]\s*\{[^}]*aspect-ratio:\s*4 \/ 3/);
		const { container } = renderView(cardFaceItem());
		const stage = () => container.querySelector(".view-stage");
		expect(stage()?.getAttribute("data-shape")).toBe("wide");
		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));
		expect(stage()?.getAttribute("data-shape")).toBe("wide");
		expect(container.querySelector(".item-stage")?.getAttribute("data-wide")).toBe("true");
	});

	it("draws the name behind the art in Art mode and keeps one accessible name", async () => {
		const playmat = {
			...cardFaceItem(),
			id: "uni:playmat_dusk",
			slot: "playmat",
			name: "Dusk",
			asset: { kind: "still", path: "playmat/dusk.png" }
		} as CatalogueItem;
		const { container } = renderView(playmat);

		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));

		const headings = screen.getAllByRole("heading", { level: 2 });
		expect(headings).toHaveLength(1);
		expect(headings[0]).toHaveClass("sr-only");
		const title = container.querySelector(".stage-title");
		expect(title?.textContent?.trim()).toBe("Dusk");
		expect(title?.getAttribute("aria-hidden")).toBe("true");
		const section = container.querySelector(".item-view");
		expect(section?.getAttribute("aria-labelledby")).toBe(headings[0].id);
		expect(section?.hasAttribute("aria-label")).toBe(false);
	});

	it("draws the gallery title behind a card face in Art mode", async () => {
		const { container } = renderView(cardFaceItem());

		await fireEvent.click(screen.getByRole("radio", { name: "Art" }));

		expect(screen.getAllByRole("heading", { level: 2 })).toHaveLength(1);
		const titles = container.querySelectorAll(".gallery-title");
		expect(titles).toHaveLength(1);
		expect(titles[0].textContent?.trim()).toBe("7");
		expect(container.querySelector(".gallery-name")?.textContent?.trim()).toBe("Neon");
		expect(container.querySelector(".stage-title")).toBeNull();
	});

	it("keeps the visible name in the info column outside Art mode", () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"));

		const heading = screen.getByRole("heading", { level: 2 });
		expect(heading).not.toHaveClass("sr-only");
		expect(container.querySelector(".stage-title")).toBeNull();
	});

	it("shows a rule set's mods without a stage or a mode toggle", () => {
		const { container } = renderView(ruleSetItem());

		expect(container.querySelector(".item-stage")).toBeNull();
		expect(screen.queryByRole("radiogroup")).toBeNull();
		const mods = container.querySelectorAll(".view-mods li");
		expect(mods).toHaveLength(2);
		expect(container.querySelector(".type-plate")?.getAttribute("data-type")).toBe("rules");
	});

	it("names a rule set's mods by their label, else by a readable id", () => {
		const { container } = renderView({ ...ruleSetItem(), mods: ["seven_zero", "wild_skip"] });

		const mods = [...container.querySelectorAll(".view-mods li")].map((entry) =>
			entry.textContent?.trim()
		);
		expect(mods).toEqual(["Seven-Zero", "Wild Skip"]);
	});

	it("shows a rules plate in the stage slot of a rule set", () => {
		const { container } = renderView(ruleSetItem());

		const plate = container.querySelector(".view-stage .rule-plate");
		expect(plate).not.toBeNull();
		expect(plate).toHaveAttribute("aria-hidden", "true");
	});
});

describe("ItemView action bar", () => {
	it("shows the price with the Blank icon and buys on click", async () => {
		const { container, onbuy } = renderView(catalogueItem("uni:eyes_wide"));

		const action = container.querySelector<HTMLButtonElement>(".item-action")!;
		expect(action.getAttribute("data-state")).toBe("buy");
		expect(action).toHaveTextContent(String(catalogueItem("uni:eyes_wide").price));
		expect(action.querySelector("[role='img']")).toHaveAccessibleName("Blank");

		await fireEvent.click(action);
		expect(onbuy).toHaveBeenCalledTimes(1);
	});

	it("strikes the old price and shows the percent off on sale", () => {
		const { container } = renderView(saleItem());

		const action = container.querySelector(".item-action")!;
		expect(action.querySelector("s")).toHaveTextContent("100");
		expect(action).toHaveTextContent("60");
		expect(action.querySelector(".sale-flag")).toHaveTextContent("-40%");
	});

	it("offers Use for an owned table cosmetic", async () => {
		const { container, onbuy } = renderView(cardFaceItem(), { owned: true });

		const action = container.querySelector<HTMLButtonElement>(".item-action")!;
		expect(action.getAttribute("data-state")).toBe("owned");
		expect(action).toHaveTextContent("Use");
		expect(action).not.toBeDisabled();

		await fireEvent.click(action);
		expect(onbuy).toHaveBeenCalledTimes(1);
	});

	it("disables the button for an owned avatar part", () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"), { owned: true });

		const action = container.querySelector<HTMLButtonElement>(".item-action")!;
		expect(action.getAttribute("data-state")).toBe("owned");
		expect(action).toHaveTextContent(/owned/i);
		expect(action).toBeDisabled();
		expect(action.querySelector("[role='img']")).toBeNull();
	});

	it("hides the wishlist toggle for guests", () => {
		renderView(catalogueItem("uni:eyes_wide"), { showWishlist: false });

		expect(screen.queryByRole("button", { name: /wishlist/i })).toBeNull();
	});

	it("toggles the wishlist and reflects the pressed state", async () => {
		const { ontoggle, rerender } = renderView(catalogueItem("uni:eyes_wide"));

		const toggle = screen.getByRole("button", { name: "Add to wishlist" });
		expect(toggle).toHaveAttribute("aria-pressed", "false");
		await fireEvent.click(toggle);
		expect(ontoggle).toHaveBeenCalledTimes(1);

		await rerender({ wishlisted: true });
		expect(screen.getByRole("button", { name: "Remove from wishlist" })).toHaveAttribute(
			"aria-pressed",
			"true"
		);
	});

	it("keeps the action bar a direct child of the scroller, so it can always stick", () => {
		const { container } = renderView(catalogueItem("uni:eyes_wide"));

		const bar = container.querySelector(".action-bar")!;
		expect(bar.parentElement?.classList.contains("view-scroll")).toBe(true);
	});

	it("closes on the back button", async () => {
		const { onclose } = renderView(catalogueItem("uni:eyes_wide"));

		await fireEvent.click(screen.getByRole("button", { name: "Back to shop" }));
		expect(onclose).toHaveBeenCalledTimes(1);
	});
});

describe("ItemView source", () => {
	it("lays out by container query with a sticky action bar and a pixel-bordered plate", () => {
		expect(viewSource).toMatch(/container-type:\s*size/);
		expect(viewSource).toMatch(/container-name:\s*item-view/);
		expect(viewSource).toMatch(/\.action-bar\s*\{[^}]*position:\s*sticky/);
		expect(viewSource).toMatch(/\.view-scroll\s*\{[^}]*flex:\s*1 1 0;[^}]*min-height:\s*0/);
		expect(viewSource).toMatch(/class="type-plate pixel-bordered"/);
		expect(viewSource).toMatch(/prefers-reduced-motion/);
	});

	it("sizes the stage by the view's own height, not the window's", () => {
		expect(viewSource).not.toMatch(/\d+vh\b/);
		expect(viewSource).toMatch(/\.view-stage\s*\{[^}]*cqh/);
	});

	it("puts the stage beside the info on a landscape view", () => {
		expect(viewSource).toMatch(/@container item-view \([^)]*\) or \(\(orientation: landscape\)/);
	});

	it("keeps the action bar clear of the chat launcher's footprint", () => {
		const launcher = chatDockSource.match(/class="chat-launcher [^"]*"/)?.[0] ?? "";
		expect(launcher).toMatch(/\bw-12\b/);
		expect(launcher).toMatch(/\bright-4\b/);
		expect(chatDockSource).toMatch(
			/\.chat-launcher\s*\{[^}]*right:\s*calc\(1rem \+ env\(safe-area-inset-right, 0px\)\)/
		);

		expect(viewSource).toMatch(
			/--chat-launcher-reserve:\s*calc\(3rem \+ 1rem \+ env\(safe-area-inset-right, 0px\)\)/
		);
		expect(viewSource).toMatch(
			/\.action-bar\s*\{[^}]*padding-inline-end:\s*var\(--chat-launcher-reserve\)/
		);
	});

	it("draws no box behind the action bar and lets clicks through its gaps", () => {
		const bar = viewSource.match(/\n\t\.action-bar\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(bar).toMatch(/position:\s*sticky/);
		expect(bar).not.toMatch(/background|border|box-shadow/);
		expect(bar).toMatch(/pointer-events:\s*none/);
		expect(viewSource).toMatch(/\.action-bar > \*\s*\{[^}]*pointer-events:\s*auto/);
	});

	it("keeps the disabled Owned button opaque over the shader backdrop", () => {
		const owned = viewSource.match(/\.item-action:disabled\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(owned).toMatch(/opacity:\s*1/);
		expect(owned).toMatch(/background:\s*color-mix\(/);
	});

	it("keeps the wishlist toggle on an opaque pixel-bordered fill", () => {
		const toggle = viewSource.match(/\.wishlist-toggle\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(toggle).toMatch(/--pc-fill:\s*var\(--surface\)/);
		expect(viewSource).toMatch(/class="wishlist-toggle pixel-bordered"/);
	});

	it("draws no focus ring on the programmatically focused title", () => {
		expect(viewSource).toMatch(
			/\.view-name:focus,\s*\.view-name:focus-visible\s*\{[^}]*outline:\s*none/
		);
		expect(viewSource).not.toMatch(/\.view-name:focus-visible\s*\{[^}]*outline:\s*\d/);
	});

	it("shows keyboard focus on the mode toggle, also on the accent-filled option", () => {
		const focusRule = viewSource.match(/\.mode-option:focus-visible\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(focusRule).toMatch(/box-shadow:[^;]*var\(--text-h\)/);
		expect(focusRule).not.toMatch(/var\(--accent\)/);

		const checkedRule = viewSource.match(/\.mode-option\[aria-checked="true"\]\s*\{([^}]*)\}/)?.[1];
		expect(checkedRule).toMatch(/color:\s*var\(--/);
		expect(viewSource).not.toMatch(/#fff\b/);
	});
});
