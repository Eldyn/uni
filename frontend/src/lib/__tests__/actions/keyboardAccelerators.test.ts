import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";

const { gotoMock, openSettingsMock, chatOpenMock, keepDrawnMock } = vi.hoisted(() => ({
	gotoMock: vi.fn(),
	openSettingsMock: vi.fn(),
	chatOpenMock: vi.fn(),
	keepDrawnMock: vi.fn()
}));

vi.mock("$stores/navigation.svelte", () => ({
	storeNavigation: { goto: gotoMock, openSettings: openSettingsMock }
}));
vi.mock("$stores/modal.svelte", () => ({ storeModal: { isAnyOpen: false } }));
vi.mock("$stores/lobby.svelte", () => ({ storeLobby: { isInLobby: false } }));
vi.mock("$stores/game.svelte", () => ({
	storeGame: {
		state: null,
		isPreview: false,
		get inMatch() {
			return this.state !== null && !this.isPreview;
		},
		activePrompt: null,
		activeWindow: null,
		keepDrawn: keepDrawnMock
	}
}));
vi.mock("$stores/chat.svelte", () => ({ chatStore: { open: chatOpenMock } }));

import { initKeyboardAccelerators } from "$lib/actions/keyboardAccelerators";
import { storeModal } from "$stores/modal.svelte";
import { storeLobby } from "$stores/lobby.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeMenu } from "$stores/menu.svelte";
import { storeShopSpace } from "$stores/shopSpace.svelte";
import { storeNavContext } from "$stores/navContext.svelte";

function press(key: string, target: EventTarget = document.body) {
	const event = new KeyboardEvent("keydown", { key, bubbles: true });
	Object.defineProperty(event, "target", { value: target });
	document.dispatchEvent(event);
}

describe("keyboard accelerators", () => {
	let cleanup: () => void;

	beforeEach(() => {
		vi.clearAllMocks();
		storeMenu.close();
		storeModal.isAnyOpen = false;
		storeLobby.isInLobby = false;
		storeGame.state = null;
		storeGame.isPreview = false;
		storeGame.activePrompt = null;
		storeGame.activeWindow = null;
		cleanup = initKeyboardAccelerators();
	});

	afterEach(() => {
		cleanup();
	});

	it("1 navigates home", () => {
		press("1");
		expect(gotoMock).toHaveBeenCalledWith("main");
	});

	it("2 navigates to browse", () => {
		press("2");
		expect(gotoMock).toHaveBeenCalledWith("lobbies");
	});

	it.each(["shop", "collection"] as const)("4 reopens the last shop tab (%s)", (tab) => {
		storeShopSpace.lastTab = tab;
		press("4");
		expect(gotoMock).toHaveBeenCalledWith(tab);
	});

	it("5 toggles the menu grid", () => {
		press("5");
		expect(storeMenu.isOpen).toBe(true);
		expect(gotoMock).not.toHaveBeenCalledWith("settings");

		press("5");
		expect(storeMenu.isOpen).toBe(false);
	});

	describe("5 with a screen nav context", () => {
		const BOTTOM_BAR_QUERY = "(max-width: 767px) and (min-height: 600px)";

		function stubLayout(bottomBar: boolean) {
			vi.stubGlobal("matchMedia", (query: string) => ({
				matches: bottomBar && query === BOTTOM_BAR_QUERY,
				media: query,
				onchange: null,
				addListener: vi.fn(),
				removeListener: vi.fn(),
				addEventListener: vi.fn(),
				removeEventListener: vi.fn(),
				dispatchEvent: vi.fn()
			}));
		}

		beforeEach(() => {
			storeNavContext.current = {
				items: [],
				activeId: "",
				onSelect: () => {},
				onBack: () => {}
			};
		});

		afterEach(() => {
			storeNavContext.current = undefined;
			vi.unstubAllGlobals();
		});

		it("does nothing on the bottom-bar layout, where the menu is hidden", () => {
			stubLayout(true);
			press("5");
			expect(storeMenu.isOpen).toBe(false);
		});

		it("still toggles the menu on the rail layout", () => {
			stubLayout(false);
			press("5");
			expect(storeMenu.isOpen).toBe(true);
		});

		it("still toggles the menu on the bottom-bar layout without a context", () => {
			stubLayout(true);
			storeNavContext.current = undefined;
			press("5");
			expect(storeMenu.isOpen).toBe(true);
		});
	});

	it("C opens chat", () => {
		press("c");
		expect(chatOpenMock).toHaveBeenCalled();
	});

	it("K keeps the held draw", () => {
		storeGame.state = { current_turn: "me" };
		press("K");
		expect(keepDrawnMock).toHaveBeenCalledTimes(1);
	});

	it("Escape opens the settings modal while in a lobby", () => {
		storeLobby.isInLobby = true;
		press("Escape");
		expect(openSettingsMock).toHaveBeenCalled();
	});

	it("Escape opens the settings modal in a real match", () => {
		storeGame.state = { current_turn: "me" };
		press("Escape");
		expect(openSettingsMock).toHaveBeenCalled();
	});

	it("Escape does nothing while only a shop preview holds the state", () => {
		storeGame.state = { current_turn: "me" };
		storeGame.isPreview = true;
		press("Escape");
		expect(openSettingsMock).not.toHaveBeenCalled();
	});

	it("Escape does nothing outside a lobby or match", () => {
		press("Escape");
		expect(openSettingsMock).not.toHaveBeenCalled();
	});

	it("ignores keys while a modal is open", () => {
		storeModal.isAnyOpen = true;
		press("1");
		expect(gotoMock).not.toHaveBeenCalled();
	});

	it("ignores screen shortcuts while a game prompt is open", () => {
		storeGame.state = { current_turn: "me" };
		storeGame.activePrompt = { prompt_id: "p1" };
		press("1");
		press("c");
		expect(gotoMock).not.toHaveBeenCalled();
		expect(chatOpenMock).not.toHaveBeenCalled();
	});

	it("still opens settings with Escape while a game prompt is open", () => {
		storeGame.state = { current_turn: "me" };
		storeGame.activePrompt = { prompt_id: "p1" };
		press("Escape");
		expect(openSettingsMock).toHaveBeenCalled();
	});

	it("ignores keys while focus is in a text input", () => {
		const input = document.createElement("input");
		document.body.appendChild(input);
		press("1", input);
		expect(gotoMock).not.toHaveBeenCalled();
		input.remove();
	});

	it("cleanup removes the listener", () => {
		cleanup();
		press("1");
		expect(gotoMock).not.toHaveBeenCalled();
	});
});
