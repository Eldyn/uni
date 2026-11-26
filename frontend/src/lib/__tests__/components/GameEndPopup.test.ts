import { describe, it, expect, vi, afterEach } from "vitest";
import { render, screen } from "@testing-library/svelte";
import { tick } from "svelte";
import { storeAudio } from "$stores/audio.svelte";

const { mockGame, mockAuth } = vi.hoisted(() => ({
	mockGame: {
		state: null as null | Record<string, unknown>,
		placements: [] as string[],
		raceOutcome: null as "win" | "lose" | null,
		returnToLobby: vi.fn()
	},
	mockAuth: {
		username: ""
	}
}));

vi.mock("$stores/game.svelte", () => ({ storeGame: mockGame }));
vi.mock("$stores/auth.svelte", () => ({ storeAuth: mockAuth }));
vi.mock("$stores/audio.svelte", () => ({ storeAudio: { playSfx: vi.fn() } }));
vi.mock("$stores/i18n.svelte", () => ({ storeI18n: { locale: "en" } }));
const mockCapability = vi.hoisted(() => ({ reducedMotion: false }));
vi.mock("$stores/webglCapability.svelte", () => ({ storeWebglCapability: mockCapability }));

import GameEndPopup from "$components/game/GameEndPopup.svelte";

// Matches the real end-of-match shape: `placements` is BEST-FIRST and the
// eliminated local player has already been erased from `state.players`
// (only the first race_target finishers stay seated). Rank identity must therefore
// come from storeAuth.username, never from state.players.
function setEndState(opts: {
	mode: "race" | "standard";
	placements: string[];
	raceTarget?: number;
}): void {
	mockGame.state = {
		is_over: true,
		winner: opts.placements[0],
		mode: opts.mode,
		race_target: opts.raceTarget ?? 0,
		placements: opts.placements,
		players: [{ username: opts.placements[0], is_bot: false }]
	};
	mockGame.placements = opts.placements;
	// Mirrors StoreGame.raceOutcome at match end: placed within the winner share.
	const place = opts.placements.indexOf(mockAuth.username) + 1;
	mockGame.raceOutcome = place === 0 ? null : place <= (opts.raceTarget ?? 0) ? "win" : "lose";
}

function titleEl(): HTMLElement {
	return screen.getByRole("heading", { level: 1 });
}

describe("GameEndPopup race outcome", () => {
	afterEach(() => {
		document.body.innerHTML = "";
	});

	it("titles the local winner VICTORY! with the win style", () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "race", raceTarget: 3, placements: ["Alice", "Bob", "Cara", "Dan"] });

		render(GameEndPopup);

		expect(titleEl()).toHaveTextContent("VICTORY!");
		expect(titleEl()).toHaveClass("result--win");
	});

	it("titles 2nd place VICTORY! inside the winner share, even absent from state.players", () => {
		mockAuth.username = "Bob";
		setEndState({ mode: "race", raceTarget: 3, placements: ["Alice", "Bob", "Cara", "Dan"] });

		render(GameEndPopup);

		expect(titleEl()).toHaveTextContent("VICTORY!");
		expect(titleEl()).toHaveClass("result--win");
	});

	it("titles 3rd place VICTORY! inside the winner share, even absent from state.players", () => {
		mockAuth.username = "Cara";
		setEndState({ mode: "race", raceTarget: 3, placements: ["Alice", "Bob", "Cara", "Dan"] });

		render(GameEndPopup);

		expect(titleEl()).toHaveTextContent("VICTORY!");
		expect(titleEl()).toHaveClass("result--win");
	});

	it("titles 2nd place YOU LOST! when only one player wins the race", () => {
		mockAuth.username = "Bob";
		setEndState({ mode: "race", raceTarget: 1, placements: ["Alice", "Bob", "Cara"] });

		render(GameEndPopup);

		expect(titleEl()).toHaveTextContent("YOU LOST!");
		expect(titleEl()).toHaveClass("result--lose");
	});

	it("marks left-behind players in the standings with a loser row", () => {
		mockAuth.username = "Alice";
		setEndState({
			mode: "race",
			raceTarget: 4,
			placements: ["Alice", "Bob", "Cara", "Dan", "Eve", "Finn"]
		});

		render(GameEndPopup);

		const rows = Array.from(document.querySelectorAll(".standing-item"));
		expect(rows.map((row) => row.classList.contains("is-lost"))).toEqual([false, true, true]);
		expect(rows[1]).toHaveTextContent("Eve");
	});

	it("titles a left-behind player YOU LOST! with the loss style", () => {
		mockAuth.username = "Dan";
		setEndState({ mode: "race", raceTarget: 3, placements: ["Alice", "Bob", "Cara", "Dan"] });

		render(GameEndPopup);

		expect(titleEl()).toHaveTextContent("YOU LOST!");
		expect(titleEl()).toHaveClass("result--lose");
	});

	it("titles a standard-mode non-winner YOU LOST!", () => {
		mockAuth.username = "Bob";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });

		render(GameEndPopup);

		expect(titleEl()).toHaveTextContent("YOU LOST!");
		expect(titleEl()).toHaveClass("result--lose");
	});

	it("autofocuses the Back to Lobby button when the match ends", async () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });

		render(GameEndPopup);
		await tick();

		expect(document.activeElement).toBe(screen.getByRole("button", { name: "Back to Lobby" }));
	});

	it("shows the local earnings line", () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "race", raceTarget: 3, placements: ["Alice", "Bob", "Cara", "Dan"] });
		(mockGame.state as Record<string, unknown>).payouts = { Alice: 100 };

		render(GameEndPopup);

		expect(screen.getByText("Earned +100 Blank")).toBeInTheDocument();
	});

	it("leaves the result fanfare to the presentation bindings on a win", async () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });
		const playSfx = vi.mocked(storeAudio.playSfx);
		playSfx.mockClear();

		render(GameEndPopup);
		await tick();

		const ids = playSfx.mock.calls.map(([id]) => id);
		expect(ids).not.toContain("sfx.match.victory");
		expect(ids).not.toContain("sfx.match.defeat");
	});

	it("leaves the result fanfare to the presentation bindings on a loss", async () => {
		mockAuth.username = "Bob";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });
		const playSfx = vi.mocked(storeAudio.playSfx);
		playSfx.mockClear();

		render(GameEndPopup);
		await tick();

		const ids = playSfx.mock.calls.map(([id]) => id);
		expect(ids).not.toContain("sfx.match.victory");
		expect(ids).not.toContain("sfx.match.defeat");
	});
});

describe("GameEndPopup confetti", () => {
	afterEach(() => {
		document.body.innerHTML = "";
	});

	it("throws the win confetti layer over the screen on a win", () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });
		render(GameEndPopup);
		const layer = document.querySelector("canvas.pixel-confetti");
		expect(layer).not.toBeNull();
		expect(layer).toHaveAttribute("data-variant", "win");
		expect(layer).toHaveAttribute("aria-hidden", "true");
		expect(layer?.parentElement).toBe(document.body);
	});

	it("drifts the calm loss variant on a loss", () => {
		mockAuth.username = "Bob";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });
		render(GameEndPopup);
		expect(document.querySelector("canvas.pixel-confetti")).toHaveAttribute("data-variant", "lose");
	});

	it("marks the layer as one still frame under reduced motion", () => {
		mockCapability.reducedMotion = true;
		mockAuth.username = "Alice";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });
		render(GameEndPopup);
		expect(document.querySelector("canvas.pixel-confetti")).toHaveAttribute("data-still", "true");
		mockCapability.reducedMotion = false;
	});

	it("throws no confetti for an interrupted match", () => {
		mockAuth.username = "Alice";
		mockGame.state = { is_over: true, winner: null, mode: "standard", placements: [] };
		mockGame.placements = [];
		render(GameEndPopup);
		expect(document.querySelector("canvas.pixel-confetti")).toBeNull();
	});
});

const AVATAR_SELECTOR = ".avatar-sprite, .avatar-placeholder";
const AVATAR_GIF = /base_player\.gif|bot_animated\.gif/;
const BOT_STRIP = "/assets/bot_animated_strip.png";

describe("GameEndPopup avatars", () => {
	afterEach(() => {
		document.body.innerHTML = "";
	});

	it("renders winner avatars through Avatar", () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });

		render(GameEndPopup);

		expect(document.body.querySelector(AVATAR_SELECTOR)).toBeTruthy();
	});

	it("renders a bot winner with the bot strip", () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "standard", placements: ["Alice", "Bob"] });
		mockGame.state.players = [{ username: "Alice", is_bot: true }];

		render(GameEndPopup);

		const bot = document.body.querySelector(".avatar-sprite-strip") as HTMLElement;
		expect(bot.style.getPropertyValue("background-image")).toContain(BOT_STRIP);
	});

	it("references no avatar gif", () => {
		mockAuth.username = "Alice";
		setEndState({ mode: "race", raceTarget: 3, placements: ["Alice", "Bob", "Cara"] });

		render(GameEndPopup);

		expect(document.body.innerHTML).not.toMatch(AVATAR_GIF);
	});
});
