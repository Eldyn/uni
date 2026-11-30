// The whitelist picker: friends by one click, a display-name search, chips
// that show display names, and only usernames in the state.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import WorkshopUserPicker from "$components/workshop/WorkshopUserPicker.svelte";

const { lookup } = vi.hoisted(() => ({ lookup: vi.fn() }));

vi.mock("$stores/workshopStore.svelte", () => ({
	storeWorkshop: { lookupWorkshopUsers: lookup }
}));

vi.mock("$stores/chat.svelte", () => ({
	chatStore: { friends: [{ username: "mia", status: "online", color: "#fff" }] }
}));

async function searchFor(text: string): Promise<void> {
	await fireEvent.input(screen.getByLabelText("Search by username"), {
		target: { value: text }
	});
	await fireEvent.click(screen.getByRole("button", { name: "Search" }));
}

describe("WorkshopUserPicker", () => {
	beforeEach(() => {
		vi.resetAllMocks();
	});

	it("adds a friend by username and removes it again", async () => {
		const onchange = vi.fn();
		render(WorkshopUserPicker, { value: [], onchange });

		await fireEvent.click(screen.getByRole("button", { name: "Add: mia" }));
		expect(onchange).toHaveBeenCalledWith(["mia"]);

		render(WorkshopUserPicker, { value: ["mia"], onchange });
		await fireEvent.click(screen.getByRole("button", { name: "Remove: mia" }));
		await waitFor(() => expect(onchange).toHaveBeenLastCalledWith([]));
	});

	it("searches by name, shows the display name and keeps the username in state", async () => {
		lookup.mockResolvedValueOnce({
			ok: true,
			data: [{ username: "sam", display_name: "Sam" }]
		});
		const onchange = vi.fn();
		render(WorkshopUserPicker, { value: [], onchange });

		await searchFor("sa");

		expect(await screen.findByText("Sam")).toBeInTheDocument();
		expect(lookup).toHaveBeenCalledWith("sa");
		expect(screen.queryByText("sam")).not.toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Add: Sam" }));

		expect(onchange).toHaveBeenCalledWith(["sam"]);
	});

	it("says so when the search finds nobody", async () => {
		lookup.mockResolvedValueOnce({ ok: true, data: [] });
		render(WorkshopUserPicker, { value: [], onchange: vi.fn() });

		await searchFor("ghost");

		expect(await screen.findByText("No player has that username.")).toBeInTheDocument();
	});

	it("shows the lookup failure as its own message", async () => {
		lookup.mockResolvedValueOnce({ ok: false, code: "unavailable", detail: "" });
		render(WorkshopUserPicker, { value: [], onchange: vi.fn() });

		await searchFor("sa");

		expect(
			await screen.findByText("Player search is not available right now.")
		).toBeInTheDocument();
	});
});
