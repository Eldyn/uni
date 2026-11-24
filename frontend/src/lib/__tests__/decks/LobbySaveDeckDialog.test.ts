// The lobby save dialog: the form fields, the client-side checks and the
// server refusal. A refused save lists one chip per missing mod id.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import LobbySaveDeckDialog from "$components/decks/LobbySaveDeckDialog.svelte";

const lobby = vi.hoisted(() => ({ saveDeck: vi.fn() }));

vi.mock("$stores/lobby.svelte", () => ({ storeLobby: lobby }));

describe("LobbySaveDeckDialog", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		lobby.saveDeck.mockResolvedValue({ ok: true });
	});

	it("lists one needs-this-mod chip per missing id", async () => {
		lobby.saveDeck.mockResolvedValue({
			ok: false,
			code: "rule_not_owned",
			detail: "seven_zero, draw_stacking"
		});
		render(LobbySaveDeckDialog, { open: true, ondone: vi.fn() });

		await fireEvent.input(screen.getByLabelText("Deck name"), {
			target: { value: "Needs mods" }
		});
		await fireEvent.click(screen.getByRole("button", { name: "Save deck" }));

		await waitFor(() =>
			expect(
				screen.getByText("You do not own every mod this lobby needs. These are missing:")
			).toBeInTheDocument()
		);
		const chips = screen.getAllByText("needs this mod");
		expect(chips).toHaveLength(2);
		expect(chips[0].closest("li")).toHaveTextContent("seven_zero");
		expect(chips[1].closest("li")).toHaveTextContent("draw_stacking");
		expect(screen.queryByText("seven_zero, draw_stacking")).not.toBeInTheDocument();
	});
});
