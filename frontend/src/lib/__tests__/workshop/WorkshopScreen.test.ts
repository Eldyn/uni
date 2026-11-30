// The Workshop screen end to end with a fake server: a sort tab, a tag and a
// search each become one request with the right parameters, and Your files
// asks for scope=mine.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import WorkshopScreen from "$components/workshop/WorkshopScreen.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeNavContext } from "$stores/navContext.svelte";
import { storeWorkshop } from "$stores/workshopStore.svelte";
import { storeWorkshopModeration } from "$stores/workshopModerationStore.svelte";

global.fetch = vi.fn();

const ROW = {
	mod_id: "rival:published",
	version: "1.0.0",
	visibility: "public",
	status: "published",
	bundle_bytes: 100,
	updated_s: 1_760_000_000,
	published_s: 1_760_000_000,
	entitlement_required: false,
	owned: false,
	name: "Published Pack",
	summary: "Bombs.",
	author: { username: "rival" },
	tags: ["cards"]
};

function serve(): void {
	vi.mocked(fetch).mockImplementation(async () => {
		return new Response(
			JSON.stringify({
				schema: 2,
				total: 1,
				page: 1,
				page_size: 1,
				facets: { tags: [{ tag: "cards", count: 1 }] },
				items: [ROW]
			}),
			{ status: 200 }
		);
	});
}

const urls = (): string[] => vi.mocked(fetch).mock.calls.map((call) => String(call[0]));

/**
 * Serves a result of `pages` pages that always answers `page`, whatever page
 * was asked, which is how the server answers a page past the end.
 */
function servePage(page: number, pages: number): void {
	vi.mocked(fetch).mockImplementation(
		async () =>
			new Response(
				JSON.stringify({
					schema: 2,
					total: pages * 24,
					page,
					page_size: 24,
					facets: { tags: [{ tag: "cards", count: 1 }] },
					items: [ROW]
				}),
				{ status: 200 }
			)
	);
}

describe("WorkshopScreen", () => {
	beforeEach(() => {
		vi.resetAllMocks();
		storeWorkshop.reset();
		serve();
	});
	afterEach(() => vi.useRealTimers());

	it("loads the approved list and the strip on open", async () => {
		render(WorkshopScreen);
		await waitFor(() => expect(screen.getAllByText("Published Pack").length).toBeGreaterThan(0));
		expect(urls()).toContain("/workshop/mods?scope=browse&sort=updated&page_size=24");
	});

	it("sends a sort tab to the server", async () => {
		render(WorkshopScreen);
		await waitFor(() => expect(screen.getAllByText("Published Pack").length).toBeGreaterThan(0));
		await fireEvent.click(screen.getByRole("button", { name: "Newest" }));
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=browse&sort=newest&page_size=24")
		);
	});

	it("sends a tag to the server and keeps the sort", async () => {
		render(WorkshopScreen);
		await waitFor(() => screen.getByRole("button", { name: /^cards/ }));
		await fireEvent.click(screen.getByRole("button", { name: "Name A–Z" }));
		await fireEvent.click(screen.getByRole("button", { name: /^cards/ }));
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=browse&sort=name&tag=cards&page_size=24")
		);
	});

	it("sends a search to the server on Enter", async () => {
		render(WorkshopScreen);
		await waitFor(() => screen.getByPlaceholderText("Name, author or tag"));
		const box = screen.getByPlaceholderText("Name, author or tag");
		await fireEvent.input(box, { target: { value: "bomb" } });
		await fireEvent.submit(box.closest("form") as HTMLFormElement);
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=browse&sort=updated&q=bomb&page_size=24")
		);
	});

	it("adds the Moderation tab only after the queue probe succeeds", async () => {
		vi.mocked(fetch).mockImplementation(async (input) => {
			const url = String(input);
			if (url.startsWith("/workshop/moderation/queue")) {
				return new Response(JSON.stringify({ total: 0, page: 1, page_size: 20, items: [] }), {
					status: 200
				});
			}
			return new Response(
				JSON.stringify({
					schema: 2,
					total: 1,
					page: 1,
					page_size: 1,
					facets: { tags: [] },
					items: [ROW]
				}),
				{ status: 200 }
			);
		});
		storeAuth.isLoggedIn = true;
		storeAuth.username = "op";

		const { unmount } = render(WorkshopScreen);
		await waitFor(() =>
			expect(storeNavContext.current?.items.map((item) => item.id)).toEqual([
				"browse",
				"mine",
				"upload",
				"moderation"
			])
		);
		unmount();

		vi.mocked(fetch).mockImplementation(async (input) => {
			const url = String(input);
			if (url.startsWith("/workshop/moderation/queue")) {
				return new Response("", { status: 404 });
			}
			return new Response(
				JSON.stringify({
					schema: 2,
					total: 0,
					page: 1,
					page_size: 1,
					facets: { tags: [] },
					items: []
				}),
				{ status: 200 }
			);
		});
		storeWorkshopModeration.reset();
		render(WorkshopScreen);
		await waitFor(() => expect(storeNavContext.current).toBeDefined());
		expect(storeNavContext.current?.items.map((item) => item.id)).toEqual([
			"browse",
			"mine",
			"upload"
		]);
		storeAuth.isLoggedIn = false;
		storeAuth.username = "";
	});

	it("asks for scope=mine from the Your files entry and keeps Browse's own query", async () => {
		render(WorkshopScreen);
		await waitFor(() => screen.getByRole("button", { name: "Newest" }));
		await fireEvent.click(screen.getByRole("button", { name: "Newest" }));
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=browse&sort=newest&page_size=24")
		);

		await waitFor(() => expect(storeNavContext.current).toBeDefined());
		const nav = storeNavContext.current;
		expect(nav?.items.map((item) => item.id)).toEqual(["browse", "mine", "upload"]);
		nav?.onSelect("mine");
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=mine&sort=updated&page_size=24")
		);

		nav?.onSelect("browse");
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=browse&sort=newest&page_size=24")
		);
	});

	it("opens another page with every filter still on it", async () => {
		servePage(1, 5);
		render(WorkshopScreen);
		await waitFor(() => screen.getByRole("button", { name: "Popular" }));
		await fireEvent.click(screen.getByRole("button", { name: "Popular" }));
		await fireEvent.change(screen.getByRole("combobox", { name: "Played in" }), {
			target: { value: "month" }
		});
		const box = screen.getByPlaceholderText("Name, author or tag");
		await fireEvent.input(box, { target: { value: "pack" } });
		await fireEvent.submit(box.closest("form") as HTMLFormElement);
		await waitFor(() =>
			expect(urls()).toContain(
				"/workshop/mods?scope=browse&sort=popular&range=month&q=pack&page_size=24"
			)
		);

		await fireEvent.click(await screen.findByRole("button", { name: "Page 2" }));
		await waitFor(() =>
			expect(urls()).toContain(
				"/workshop/mods?scope=browse&sort=popular&range=month&q=pack&page=2&page_size=24"
			)
		);
	});

	it("follows the page the server answered when the asked one is past the end", async () => {
		servePage(1, 5);
		render(WorkshopScreen);
		await waitFor(() => screen.getByRole("button", { name: "Next page" }));
		servePage(1, 1);
		await fireEvent.click(screen.getByRole("button", { name: "Next page" }));
		await waitFor(() =>
			expect(urls()).toContain("/workshop/mods?scope=browse&sort=updated&page=2&page_size=24")
		);
		// INFO: the server answered page 1, so the pager follows the answer
		//       instead of staying on a page the result does not have.
		await waitFor(() =>
			expect(screen.queryByRole("navigation", { name: "Pages" })).not.toBeInTheDocument()
		);
	});
});
