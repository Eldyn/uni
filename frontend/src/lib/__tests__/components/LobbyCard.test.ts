import { describe, it, expect, vi } from "vitest";
import { render, screen } from "@testing-library/svelte";

vi.mock("$stores/catalog.svelte", () => ({ storeCatalog: { rules: [] } }));
vi.mock("$stores/i18n.svelte", () => ({ storeI18n: { locale: "en" } }));
vi.mock("$utils/censor.svelte", () => ({
	censorText: (text: string) => text,
	loadCensorData: vi.fn()
}));

const baked = vi.hoisted(() => ({ set: vi.fn(), destroy: vi.fn() }));
vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return "blob:seat";
		},
		set: baked.set,
		destroy: baked.destroy
	})
}));

import LobbyCard from "$components/lobby/LobbyCard.svelte";
import { defaultLoadout } from "$lib/avatar/defaultLoadout";
import type { BrowseLobby } from "$lib/utils/lobbyBrowse";

function browseLobby(overrides: Partial<BrowseLobby> = {}): BrowseLobby {
	return {
		invite_code: "ABCD",
		name: "Test lobby",
		status: "open",
		humans: 2,
		bots: 0,
		max: 4,
		deck: "Default",
		allowBotTakeover: false,
		rules: [],
		...overrides
	};
}

describe("LobbyCard player count", () => {
	it("renders the member count unchanged", () => {
		render(LobbyCard, { props: { lobby: browseLobby(), cardW: 420, onjoin: vi.fn() } });

		expect(screen.getByText("2/4")).toBeInTheDocument();
	});

	it("gives every player-count avatar the default body", () => {
		baked.set.mockClear();

		render(LobbyCard, { props: { lobby: browseLobby(), cardW: 420, onjoin: vi.fn() } });

		const shapes = baked.set.mock.calls.map((call) => call[0].shape);
		expect(shapes).toEqual(Array(2).fill(defaultLoadout().shape));
	});
});
