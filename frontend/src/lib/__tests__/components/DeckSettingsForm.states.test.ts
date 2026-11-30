// DeckSettingsForm states: help text from a mod text, catalog loading and
// error with retry, and a commit the server refused or clamped.

import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import { render, screen, fireEvent, waitFor } from "@testing-library/svelte";
import { flushSync } from "svelte";
import DeckSettingsForm from "$components/lobby/settings/DeckSettingsForm.svelte";
import { storeDeckCatalog } from "$stores/deckCatalog.svelte";
import { storeLobby } from "$stores/lobby.svelte";

vi.mock("$stores/modTexts.svelte", () => ({
	storeModTexts: {
		revision: 0,
		resolve: (key: string, params: Record<string, number>) => {
			if (key === "uni:starting_cards.label") return "Starting hand";
			if (key === "uni:starting_cards.unit") return `${params.count} cards`;
			if (key === "uni:starting_cards.description") return "Cards dealt to each player.";
			return null;
		}
	}
}));

const DECL = {
	key: "uni:starting_cards",
	mod: "uni",
	label: "uni:starting_cards.label",
	unit: "uni:starting_cards.unit",
	step: 1,
	default: 7,
	min: 2,
	max: 20
};

function seedLobby(stored = 9) {
	(storeLobby as unknown as { current: unknown }).current = {
		host: "alice",
		settings: {
			deck: { id: "uni:classic", namespace: "uni", settings: { "uni:starting_cards": stored } }
		}
	};
}

function seedCatalog(decl: Record<string, unknown> = {}) {
	storeDeckCatalog.decks = [
		{
			id: "uni:classic",
			name: "Classic",
			namespace: "uni",
			mods: ["uni"],
			setting_decls: [{ ...DECL, ...decl }]
		}
	];
}

describe("DeckSettingsForm description", () => {
	beforeEach(() => {
		storeDeckCatalog.isLoading = false;
		storeDeckCatalog.error = false;
		seedLobby();
	});

	it("renders the description resolved from the mod texts", () => {
		seedCatalog({ description: "uni:starting_cards.description" });
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(screen.getByText("Cards dealt to each player.")).toBeTruthy();
	});

	it("renders no help when the setting ships no description", () => {
		seedCatalog();
		const { container } = render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(container.querySelector(".deck-setting-help")).toBeNull();
	});

	it("never prints a raw key when the description does not resolve", () => {
		seedCatalog({ description: "uni:missing.description" });
		const { container } = render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(screen.queryByText("uni:missing.description")).toBeNull();
		expect(container.querySelector(".deck-setting-help")).toBeNull();
	});
});

describe("DeckSettingsForm catalog states", () => {
	beforeEach(() => {
		storeDeckCatalog.decks = [];
		seedLobby();
	});

	afterEach(() => {
		storeDeckCatalog.isLoading = false;
		storeDeckCatalog.error = false;
		vi.restoreAllMocks();
	});

	it("shows a loading status instead of an empty form", () => {
		storeDeckCatalog.isLoading = true;
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(screen.getByRole("status").textContent).toMatch(/loading/i);
		expect(screen.queryByRole("slider")).toBeNull();
	});

	it("shows an error with a retry that forces a refetch", async () => {
		storeDeckCatalog.error = true;
		const fetchDecks = vi.spyOn(storeDeckCatalog, "fetchDecks").mockResolvedValue(undefined);
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(screen.getByRole("alert").textContent).toMatch(/could not load/i);
		await fireEvent.click(screen.getByRole("button", { name: /retry/i }));
		expect(fetchDecks).toHaveBeenCalledWith(true);
	});

	it("keeps the loaded form while a refresh runs in the background", () => {
		seedCatalog();
		storeDeckCatalog.isLoading = true;
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		expect(screen.getByRole("slider")).toBeTruthy();
		expect(screen.queryByRole("status")).toBeNull();
	});
});

describe("DeckSettingsForm commit result", () => {
	beforeEach(() => {
		storeDeckCatalog.isLoading = false;
		storeDeckCatalog.error = false;
		seedCatalog();
		seedLobby(9);
	});

	afterEach(() => vi.restoreAllMocks());

	it("resyncs the slider and shows a localised message after a refusal", async () => {
		vi.spyOn(storeLobby, "updateSettings").mockResolvedValue({ ok: false, code: "not_host" });
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /\+/ }));
		const alert = await screen.findByRole("alert");
		expect(alert.textContent).toContain("Only the host can do that.");
		await waitFor(() => expect((screen.getByRole("slider") as HTMLInputElement).value).toBe("9"));
	});

	it("resyncs the slider and tells the user when the server clamped the value", async () => {
		vi.spyOn(storeLobby, "updateSettings").mockResolvedValue({ ok: true });
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /\+/ }));
		const alert = await screen.findByRole("alert");
		expect(alert.textContent).toMatch(/adjusted/i);
		expect(alert.textContent).toContain("9 cards");
		await waitFor(() => expect((screen.getByRole("slider") as HTMLInputElement).value).toBe("9"));
	});

	it("shows no message when the server kept the value", async () => {
		vi.spyOn(storeLobby, "updateSettings").mockImplementation(async (patch) => {
			const bag = (patch as { deck_settings: Record<string, number> }).deck_settings;
			const lobby = (storeLobby as unknown as { current: { settings: { deck: any } } }).current;
			lobby.settings.deck = {
				...lobby.settings.deck,
				settings: { ...lobby.settings.deck.settings, ...bag }
			};
			return { ok: true };
		});
		render(DeckSettingsForm, { disabled: false });
		flushSync();
		await fireEvent.click(screen.getByRole("button", { name: /\+/ }));
		await new Promise((resolve) => setTimeout(resolve, 20));
		expect(screen.queryByRole("alert")).toBeNull();
	});
});
