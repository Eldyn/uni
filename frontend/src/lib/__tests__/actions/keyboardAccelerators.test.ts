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
	storeGame: { state: null, activePrompt: null, activeWindow: null, keepDrawn: keepDrawnMock }
}));
vi.mock("$stores/chat.svelte", () => ({ chatStore: { open: chatOpenMock } }));

import { initKeyboardAccelerators } from "$lib/actions/keyboardAccelerators";
import { storeModal } from "$stores/modal.svelte";
import { storeLobby } from "$stores/lobby.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeMenu } from "$stores/menu.svelte";
import { storeShopSpace } from "$stores/shopSpace.svelte";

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
