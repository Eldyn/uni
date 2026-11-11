import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { beforeEach, describe, it, expect, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/svelte";

const lobbyState = { current: null as { invite_code: string; members: unknown[] } | null };

const { balanceState } = vi.hoisted(() => ({
	balanceState: {
		balance: 1500 as number,
		status: "ready" as "idle" | "loading" | "ready" | "error"
	}
}));

const { avatarState } = vi.hoisted(() => ({
	avatarState: { loadout: null as { shape: string; skin: string; slots: object } | null }
}));

const { navState } = vi.hoisted(() => ({ navState: { current: "lobbies" } }));

const { blanksState } = vi.hoisted(() => ({
	blanksState: {
		open: false,
		openSheet: vi.fn(async () => undefined),
		close: vi.fn(),
		load: vi.fn(async () => undefined)
	}
}));

vi.mock("$lib/stores/navigation.svelte", () => ({
	storeNavigation: {
		get current() {
			return navState.current;
		},
		goto: vi.fn(() => true)
	}
}));
vi.mock("$lib/stores/auth.svelte", () => ({
	storeAuth: { username: "eldyn", avatar: "", isGuest: false }
}));
vi.mock("$lib/stores/shop.svelte", () => ({
	storeShop: {
		get balance() {
			return balanceState.balance;
		},
		get status() {
			return balanceState.status;
		}
	}
}));
vi.mock("$lib/stores/avatar.svelte", () => ({ storeAvatar: avatarState }));
vi.mock("$lib/stores/blanks.svelte", () => ({
	storeBlanks: {
		get open() {
			return blanksState.open;
		},
		status: "loading",
		providers: [],
		isEmpty: false,
		running: new Set<string>(),
		messages: {},
		serverNow: () => 0,
		openSheet: blanksState.openSheet,
		close: blanksState.close,
		load: blanksState.load,
		run: vi.fn()
	}
}));
vi.mock("$lib/stores/lobby.svelte", () => ({
	storeLobby: {
		get isInLobby() {
			return lobbyState.current !== null;
		},
		get current() {
			return lobbyState.current;
		}
	}
}));

// The real Avatar bakes through this helper; the fake records the last loadout
// it was handed and always exposes a sprite URL.
const baked = vi.hoisted(() => ({
	loadout: null as { shape: string; skin: string; slots: object } | null,
	set: vi.fn(),
	destroy: vi.fn()
}));
vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return baked.loadout ? `blob:${baked.loadout.shape}/${baked.loadout.skin}` : "blob:default";
		},
		set(loadout: { shape: string; skin: string; slots: object } | null) {
			baked.loadout = loadout;
			baked.set(loadout);
		},
		destroy: baked.destroy
	})
}));

import TopBar from "$components/shell/TopBar.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeNavigation } from "$stores/navigation.svelte";

describe("TopBar", () => {
	beforeEach(() => {
		lobbyState.current = null;
		avatarState.loadout = null;
		baked.loadout = null;
		baked.set.mockClear();
		baked.destroy.mockClear();
		balanceState.balance = 1500;
		balanceState.status = "ready";
		storeAuth.isGuest = false;
		navState.current = "lobbies";
		blanksState.open = false;
		blanksState.openSheet.mockClear();
	});

	it("titles the collection screen My Collection", () => {
		navState.current = "collection";
		render(TopBar);
		expect(screen.getByRole("heading", { level: 1 })).toHaveTextContent("My Collection");
	});

	it.each([
		{ from: "shop", label: "Switch to My Collection", target: "collection" },
		{ from: "collection", label: "Switch to Shop", target: "shop" }
	])("swaps $from to $target from the title", async ({ from, label, target }) => {
		navState.current = from;
		vi.mocked(storeNavigation.goto).mockClear();
		render(TopBar);

		await fireEvent.click(screen.getByRole("button", { name: label }));

		expect(storeNavigation.goto).toHaveBeenCalledWith(target, { replace: true });
	});

	it.each(["shop", "collection"])(
		"puts the swap before the %s title, so the title length cannot move it",
		(current) => {
			navState.current = current;
			render(TopBar);

			const swap = screen.getByRole("button", { name: /^Switch to/ });
			const title = screen.getByRole("heading", { level: 1 });
			expect(swap.compareDocumentPosition(title) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
			expect(swap.parentElement).toHaveClass("shell-topbar-swap-slot");
			expect(swap.parentElement).not.toContainElement(title);
		}
	);

	it.each(["main", "decks"])("has no title swap on %s", (current) => {
		navState.current = current;
		render(TopBar);
		expect(screen.queryByRole("button", { name: /^Switch to/ })).not.toBeInTheDocument();
	});

	it("shows the username", () => {
		render(TopBar);
		expect(screen.getByText("eldyn")).toBeInTheDocument();
	});

	it("names the identity button after the user even when its label is hidden", () => {
		render(TopBar);
		expect(screen.getByRole("button", { name: /eldyn/ })).toHaveClass("shell-topbar-identity");
	});

	it("shows the Blank balance chip at the far right, after the identity button", () => {
		const { container } = render(TopBar);

		const right = container.querySelector(".shell-topbar-right");
		const chip = right?.querySelector<HTMLElement>(".shop-balance");
		const amount = chip?.querySelector<HTMLElement>("[data-balance]");
		const identity = right?.querySelector(".shell-topbar-identity");

		expect(chip).toBeInTheDocument();
		expect(amount?.getAttribute("data-balance")).toBe("1500");
		expect(amount?.querySelector('.blank-icon[role="img"]')?.getAttribute("aria-label")).toBe(
			"Blank"
		);
		expect(right?.lastElementChild).toBe(chip);
		expect(identity).not.toBeNull();
		expect(
			identity!.compareDocumentPosition(chip!) & Node.DOCUMENT_POSITION_FOLLOWING
		).toBeTruthy();
	});

	it("hides the balance chip and its Get Blanks button for a guest", () => {
		storeAuth.isGuest = true;

		const { container } = render(TopBar);

		expect(container.querySelector("[data-balance]")).toBeNull();
		expect(screen.queryByRole("button", { name: "Get Blanks" })).not.toBeInTheDocument();
	});

	it("opens the Get Blanks sheet from the chip's [+] button", async () => {
		render(TopBar);

		await fireEvent.click(screen.getByRole("button", { name: "Get Blanks" }));

		expect(blanksState.openSheet).toHaveBeenCalledTimes(1);
	});

	it("mounts the Get Blanks sheet only while it is open", () => {
		const { unmount } = render(TopBar);
		expect(screen.queryByRole("dialog")).not.toBeInTheDocument();
		unmount();

		blanksState.open = true;
		render(TopBar);

		expect(screen.getByRole("dialog", { name: "Get Blanks" })).toBeInTheDocument();
	});

	it.each(["idle", "loading", "error"] as const)(
		"hides the balance chip while the economy is %s",
		(status) => {
			balanceState.status = status;

			const { container } = render(TopBar);

			expect(container.querySelector("[data-balance]")).toBeNull();
		}
	);

	it("bakes the identity avatar from the saved loadout", () => {
		const savedLook = {
			shape: "uni:round",
			skin: "sunset_4",
			slots: { eyes: { item: "uni:eyes_wide", colours: [] } }
		};
		avatarState.loadout = savedLook;

		const { container } = render(TopBar);

		expect(baked.set).toHaveBeenCalledWith(savedLook);
		expect(container.querySelector(".shell-topbar-identity .avatar-sprite")).toBeInTheDocument();
	});

	it("hides the lobby chip when not in a lobby", () => {
		lobbyState.current = null;
		render(TopBar);
		expect(screen.queryByText(/lobby/i)).not.toBeInTheDocument();
	});

	it("shows the lobby chip with a ready count when in a lobby", () => {
		lobbyState.current = {
			invite_code: "ABCD",
			// Real LobbyMember shape (no `is_ready` field yet). Until it
			// exists, TopBar's readyCount filter reads `is_ready` as
			// undefined/falsy on every member, so the chip reads 0/2 rather
			// than the eventual 1/2.
			members: [
				{ username: "eldyn", is_connected: true, is_host: true, is_bot: false },
				{ username: "rival", is_connected: true, is_host: false, is_bot: false }
			]
		};
		render(TopBar);
		expect(screen.getByText(/0\s*\/\s*2/)).toBeInTheDocument();
	});

	it("shows a green ready check in the chip when the local player is ready", () => {
		lobbyState.current = {
			invite_code: "ABCD",
			members: [
				{ username: "eldyn", is_connected: true, is_host: true, is_bot: false, is_ready: true },
				{ username: "rival", is_connected: true, is_host: false, is_bot: false, is_ready: false }
			]
		};
		const { container } = render(TopBar);
		const glyph = container.querySelector(".pixelart-icons-font-check");
		expect(glyph).toBeInTheDocument();
		expect(glyph).toHaveClass("text-success");
	});

	it("shows a yellow clock in the chip when the local player is not ready", () => {
		lobbyState.current = {
			invite_code: "ABCD",
			members: [
				{ username: "eldyn", is_connected: true, is_host: true, is_bot: false, is_ready: false },
				{ username: "rival", is_connected: true, is_host: false, is_bot: false, is_ready: true }
			]
		};
		const { container } = render(TopBar);
		const glyph = container.querySelector(".pixelart-icons-font-clock");
		expect(glyph).toBeInTheDocument();
		expect(glyph).toHaveClass("text-gold");
	});
});

describe("TopBar title CSS", () => {
	const source = readFileSync(
		resolve(__dirname, "../../../components/shell/TopBar.svelte"),
		"utf8"
	);
	const rulesFor = (selector: string, css: string = source) =>
		[...css.matchAll(new RegExp(`${selector.replace(/[.]/g, "\\.")}\\s*\\{([^}]*)\\}`, "g"))].map(
			(match) => match[1]
		);
	const bottomBarBlocks = [
		...source.matchAll(
			/@media \(max-width: 767px\) and \(min-height: 600px\)\s*\{([\s\S]*?)\n\t\}/g
		)
	].map((match) => match[1]);

	it("keeps the title on one line and ellipsizes it as a last resort", () => {
		const titleRule = rulesFor(".shell-topbar-title").join("\n");
		expect(titleRule).toMatch(/white-space:\s*nowrap/);
		expect(titleRule).toMatch(/min-width:\s*0/);
		expect(titleRule).toMatch(/overflow:\s*hidden/);
		expect(titleRule).toMatch(/text-overflow:\s*ellipsis/);
	});

	it("shrinks the title on the bottom-bar layout", () => {
		const compactTitle = bottomBarBlocks
			.flatMap((block) => rulesFor(".shell-topbar-title", block))
			.join("\n");
		expect(compactTitle).toMatch(/font-size:/);
	});

	it("hides the username label on the bottom-bar layout only", () => {
		const compactUsername = bottomBarBlocks
			.flatMap((block) => rulesFor(".shell-topbar-username", block))
			.join("\n");
		expect(compactUsername).toMatch(/display:\s*none/);
		const outsideBottomBar = bottomBarBlocks.reduce((css, block) => css.replace(block, ""), source);
		expect(rulesFor(".shell-topbar-username", outsideBottomBar)).toEqual([]);
	});

	it("draws the swap glyph in the heading colour", () => {
		const swapRule = rulesFor(".shell-topbar-swap").join("\n");
		expect(swapRule).toMatch(/color:\s*var\(--text-h\)/);
	});

	it("gives the chromeless swap button a visible keyboard focus ring", () => {
		const focusRule = rulesFor(".shell-topbar-swap:focus-visible").join("\n");
		expect(focusRule).toMatch(/outline:\s*2px solid var\(--accent\)/);
	});

	it("sizes the swap glyph proportionally to the title", () => {
		const swapRule = rulesFor(".shell-topbar-swap").join("\n");
		expect(swapRule).toMatch(/font-size:/);
	});

	it("boxes the swap button with the shell's 2px pixel border", () => {
		const swapRule = rulesFor(".shell-topbar-swap").join("\n");
		expect(swapRule).toMatch(/border:\s*2px solid var\(--border\)/);
		expect(source).toMatch(/class="shell-topbar-swap pixel-corners"/);
	});

	it("turns the swap box accent on hover and focus", () => {
		for (const state of [":hover", ":focus-visible"]) {
			const stateRule = rulesFor(`.shell-topbar-swap${state}`).join("\n");
			expect(stateRule).toMatch(/border-color:\s*var\(--accent\)/);
			expect(stateRule).toMatch(/color:\s*var\(--accent\)/);
		}
	});

	it("gives the swap a fixed 44px slot that never grows or shrinks", () => {
		const slotRule = rulesFor(".shell-topbar-swap-slot").join("\n");
		expect(slotRule).toMatch(/flex:\s*none/);
		expect(slotRule).toMatch(/width:\s*44px/);
		const swapRule = rulesFor(".shell-topbar-swap").join("\n");
		expect(swapRule).toMatch(/\bwidth:\s*44px/);
		expect(swapRule).toMatch(/\bheight:\s*44px/);
	});

	it("draws the swap glyph at 24px or more on the bottom-bar layout", () => {
		const compactSize = bottomBarBlocks
			.flatMap((block) => rulesFor(".shell-topbar", block))
			.join("\n")
			.match(/--swap-glyph-size:\s*(\d+)px/);
		expect(Number(compactSize?.[1])).toBeGreaterThanOrEqual(24);
	});
});
