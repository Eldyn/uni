import { describe, it, expect, vi, afterEach } from "vitest";
import { render } from "@testing-library/svelte";
import { tick } from "svelte";

const { mockGame, playSfx } = vi.hoisted(() => ({
	mockGame: {
		state: { is_over: false },
		justFinished: true,
		raceOutcome: "win" as "win" | "lose" | null
	},
	playSfx: vi.fn()
}));

vi.mock("$stores/game.svelte", () => ({ storeGame: mockGame }));
vi.mock("$stores/audio.svelte", () => ({ storeAudio: { playSfx } }));
vi.mock("$stores/i18n.svelte", () => ({ storeI18n: { locale: "en" } }));
vi.mock("gsap", () => {
	const timeline = () => {
		const t = { from: () => t, to: () => t };
		return t;
	};
	return { gsap: { timeline } };
});

import RaceOutcomeBanner from "$components/game/popup/RaceOutcomeBanner.svelte";

describe("RaceOutcomeBanner", () => {
	afterEach(() => {
		document.body.innerHTML = "";
		mockGame.state.is_over = false;
		mockGame.justFinished = true;
		mockGame.raceOutcome = "win";
		playSfx.mockClear();
	});

	it("leaves the win fanfare to the presentation bindings", async () => {
		mockGame.raceOutcome = "win";

		render(RaceOutcomeBanner);
		await tick();

		expect(document.body).toHaveTextContent("VICTORY!");
		expect(playSfx.mock.calls.some(([id]) => id === "sfx.match.victory")).toBe(false);
		expect(playSfx.mock.calls.some(([id]) => id === "sfx.match.defeat")).toBe(false);
	});

	it("leaves the defeat fanfare to the presentation bindings", async () => {
		mockGame.raceOutcome = "lose";

		render(RaceOutcomeBanner);
		await tick();

		expect(document.body).toHaveTextContent("YOU LOST!");
		expect(playSfx.mock.calls.some(([id]) => id === "sfx.match.victory")).toBe(false);
		expect(playSfx.mock.calls.some(([id]) => id === "sfx.match.defeat")).toBe(false);
	});
});
