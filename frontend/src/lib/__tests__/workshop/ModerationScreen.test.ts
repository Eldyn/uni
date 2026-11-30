// The moderation screen: the queue, the states, the byte cap on the reason and
// the one place a server code becomes a localised sentence.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor, within } from "@testing-library/svelte";
import ModerationScreen from "$components/workshop/moderation/ModerationScreen.svelte";
import {
	storeWorkshopModeration,
	type ModerationPreview,
	type ModerationQueueItem,
	type ModerationQueuePage
} from "$stores/workshopModerationStore.svelte";

const ITEM: ModerationQueueItem = {
	mod_id: "eldyn:cards",
	name: "Cards Deluxe",
	author: "eldyn",
	version: "1.2.0",
	visibility: "public",
	status: "draft",
	bundle_bytes: 2048,
	created_s: 1_759_000_000,
	updated_s: 1_760_000_000,
	update: false
};

const PAGE: ModerationQueuePage = {
	items: [ITEM],
	page: 1,
	page_size: 20,
	total: 1
};

const PREVIEW: ModerationPreview = {
	...ITEM,
	summary: "A card pack.",
	description_md: "Adds three test cards.",
	credits: null,
	tags: [],
	published_s: 0,
	needs_identity: false,
	art: { available: false, capsule_url: null, gallery_urls: [] },
	versions: [{ version: "1.2.0", bundle_hash: "a".repeat(64), bundle_bytes: 2048, created_s: 1 }]
};

const APPROVED = {
	ok: true as const,
	data: { mod_id: "eldyn:cards", action: "approve" as const, status: "published" as const }
};

beforeEach(() => {
	vi.spyOn(storeWorkshopModeration, "listQueue").mockResolvedValue({ ok: true, data: PAGE });
	vi.spyOn(storeWorkshopModeration, "getPreview").mockResolvedValue({ ok: true, data: PREVIEW });
});

afterEach(() => {
	vi.restoreAllMocks();
});

async function openPreview(): Promise<void> {
	await fireEvent.click(await screen.findByRole("button", { name: /Cards Deluxe/ }));
	await screen.findByText("Adds three test cards.");
}

describe("ModerationScreen", () => {
	it("renders the queue with name, author, version, date and status", async () => {
		render(ModerationScreen);

		const row = await screen.findByRole("button", { name: /Cards Deluxe/ });
		expect(within(row).getByText("Cards Deluxe")).toBeInTheDocument();
		expect(within(row).getByText("eldyn")).toBeInTheDocument();
		expect(within(row).getByText("1.2.0")).toBeInTheDocument();
		expect(within(row).getByText("Pending")).toBeInTheDocument();
		expect(screen.getByText("1 awaiting review")).toBeInTheDocument();
	});

	it("shows the empty queue", async () => {
		vi.spyOn(storeWorkshopModeration, "listQueue").mockResolvedValue({
			ok: true,
			data: { items: [], page: 1, page_size: 20, total: 0 }
		});

		render(ModerationScreen);

		expect(await screen.findByText("Nothing to review.")).toBeInTheDocument();
	});

	it("shows the not-available state for the hidden-route 404 and names no route", async () => {
		vi.spyOn(storeWorkshopModeration, "listQueue").mockResolvedValue({
			ok: false,
			code: "not_available"
		});

		render(ModerationScreen);

		expect(await screen.findByText("Moderation not available")).toBeInTheDocument();
		expect(screen.queryByText(/moderation\/queue/)).not.toBeInTheDocument();
	});

	it("offers a retry after a queue error", async () => {
		const listQueue = vi.spyOn(storeWorkshopModeration, "listQueue");
		listQueue.mockResolvedValueOnce({ ok: false, code: "network" });

		render(ModerationScreen);

		expect(await screen.findByText("Could not load the review queue.")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "Retry" }));
		await waitFor(() => expect(listQueue).toHaveBeenCalledTimes(2));
		expect(await screen.findByRole("button", { name: /Cards Deluxe/ })).toBeInTheDocument();
	});

	it("requires a reason before it rejects, then sends the trimmed text", async () => {
		const reject = vi.spyOn(storeWorkshopModeration, "reject").mockResolvedValue({
			ok: true,
			data: { mod_id: "eldyn:cards", action: "reject", status: "rejected" }
		});
		render(ModerationScreen);
		await openPreview();

		await fireEvent.click(screen.getByRole("button", { name: "Reject" }));
		const dialog = await screen.findByRole("dialog", { name: "Reject this item?" });
		await fireEvent.click(within(dialog).getByRole("button", { name: "Reject" }));

		expect(within(dialog).getByText("Give a reason first.")).toBeInTheDocument();
		expect(reject).not.toHaveBeenCalled();

		await fireEvent.input(within(dialog).getByRole("textbox", { name: "Reason for the author" }), {
			target: { value: "  stolen art  " }
		});
		await fireEvent.click(within(dialog).getByRole("button", { name: "Reject" }));

		await waitFor(() => expect(reject).toHaveBeenCalledWith("eldyn:cards", "stolen art"));
	});

	it("refuses a reason past 500 bytes without calling the server", async () => {
		const reject = vi.spyOn(storeWorkshopModeration, "reject").mockResolvedValue({
			ok: true,
			data: { mod_id: "eldyn:cards", action: "reject", status: "rejected" }
		});
		render(ModerationScreen);
		await openPreview();

		await fireEvent.click(screen.getByRole("button", { name: "Reject" }));
		const dialog = await screen.findByRole("dialog", { name: "Reject this item?" });
		await fireEvent.input(within(dialog).getByRole("textbox", { name: "Reason for the author" }), {
			target: { value: "é".repeat(300) }
		});
		await fireEvent.click(within(dialog).getByRole("button", { name: "Reject" }));

		expect(within(dialog).getByText("Keep the reason under 500 bytes.")).toBeInTheDocument();
		expect(reject).not.toHaveBeenCalled();
	});

	it("approves after confirmation and reloads the queue", async () => {
		const approve = vi.spyOn(storeWorkshopModeration, "approve").mockResolvedValue(APPROVED);
		render(ModerationScreen);
		await openPreview();

		await fireEvent.click(screen.getByRole("button", { name: "Approve" }));
		const dialog = await screen.findByRole("dialog", { name: "Approve this item?" });
		await fireEvent.click(within(dialog).getByRole("button", { name: "Approve" }));

		await waitFor(() => expect(approve).toHaveBeenCalledWith("eldyn:cards"));
		await waitFor(() => expect(storeWorkshopModeration.listQueue).toHaveBeenCalledTimes(2));
		expect(await screen.findByText("Approved.")).toBeInTheDocument();
	});

	it("maps a server error to a localised sentence, never its English detail", async () => {
		vi.spyOn(storeWorkshopModeration, "approve").mockResolvedValue({
			ok: false,
			code: "conflict",
			status: 409
		});
		render(ModerationScreen);
		await openPreview();

		await fireEvent.click(screen.getByRole("button", { name: "Approve" }));
		const dialog = await screen.findByRole("dialog", { name: "Approve this item?" });
		await fireEvent.click(within(dialog).getByRole("button", { name: "Approve" }));

		expect(
			await within(dialog).findByText("This item changed meanwhile. Reload the queue.")
		).toBeInTheDocument();
	});

	it("takes down only a live item and asks for a reason", async () => {
		vi.spyOn(storeWorkshopModeration, "getPreview").mockResolvedValue({
			ok: true,
			data: { ...PREVIEW, status: "published", published_s: 1_760_000_000 }
		});
		const takedown = vi.spyOn(storeWorkshopModeration, "takedown").mockResolvedValue({
			ok: true,
			data: { mod_id: "eldyn:cards", action: "takedown", status: "taken_down" }
		});
		render(ModerationScreen);
		await openPreview();

		await fireEvent.click(screen.getByRole("button", { name: "Take down" }));
		const dialog = await screen.findByRole("dialog", { name: "Take down this item?" });
		await fireEvent.input(
			within(dialog).getByRole("textbox", { name: "Reason for the takedown" }),
			{
				target: { value: "offensive art" }
			}
		);
		await fireEvent.click(within(dialog).getByRole("button", { name: "Take down" }));

		await waitFor(() => expect(takedown).toHaveBeenCalledWith("eldyn:cards", "offensive art"));
	});
});
