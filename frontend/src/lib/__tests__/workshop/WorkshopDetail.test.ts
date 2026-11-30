// The item page: title and author, the assembled sections, a sanitised
// description, the free Get action, and the stacked-then-split layout.

import { afterEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor, within } from "@testing-library/svelte";
import WorkshopDetail from "$components/workshop/WorkshopDetail.svelte";
import { storeAuth } from "$stores/auth.svelte";
import { storeWorkshop, type WorkshopModDetail } from "$stores/workshopStore.svelte";

const DETAIL: WorkshopModDetail = {
	mod_id: "eldyn:cards",
	name: "Cards Deluxe",
	summary: "",
	author: { username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: [],
	description_md: "",
	gallery_urls: [],
	version: "1.0.0",
	visibility: "public",
	status: "published",
	bundle_bytes: 2048,
	updated_s: 1_760_000_000,
	published_s: 1_760_000_000,
	entitlement_required: false,
	owned: false,
	versions: []
};

afterEach(() => vi.restoreAllMocks());

describe("WorkshopDetail", () => {
	it("titles the page with the name and shows the author", async () => {
		vi.spyOn(storeWorkshop, "getWorkshopMod").mockResolvedValue({ ok: true, data: DETAIL });

		render(WorkshopDetail, {
			modId: "eldyn:cards",
			onback: () => {},
			onedit: () => {},
			ondeleted: () => {}
		});

		const title = await waitFor(() => screen.getByRole("heading", { name: "Cards Deluxe" }));
		expect(title).toBeInTheDocument();
		expect(screen.getByText("by eldyn")).toBeInTheDocument();
		expect(screen.queryByRole("heading", { name: "eldyn:cards" })).not.toBeInTheDocument();
	});

	async function open(detail: Partial<WorkshopModDetail> = {}) {
		vi.spyOn(storeWorkshop, "getWorkshopMod").mockResolvedValue({
			ok: true,
			data: { ...DETAIL, ...detail }
		});
		const view = render(WorkshopDetail, {
			modId: "eldyn:cards",
			onback: () => {},
			onedit: () => {},
			ondeleted: () => {}
		});
		await waitFor(() => screen.getByRole("heading", { name: "Cards Deluxe" }));
		return view;
	}

	it("assembles gallery, facts, description and versions", async () => {
		await open({
			credits: "Bomb art by X",
			tags: ["cards", "chaos"],
			description_md: "## Why\n\nIt **ticks**.",
			gallery_urls: ["/workshop/mods/eldyn:cards/art/" + "b".repeat(64)],
			versions: [
				{
					version: "1.0.0",
					bundle_hash: "c".repeat(64),
					bundle_bytes: 100,
					created_s: 1_760_000_000
				}
			]
		});

		expect(screen.getByRole("region", { name: "Pictures of the mod" })).toBeInTheDocument();
		const facts = screen.getByRole("complementary", { name: "Facts" });
		expect(within(facts).getByText("v1.0.0")).toBeInTheDocument();
		expect(within(facts).getByText("cards")).toBeInTheDocument();
		expect(within(facts).getByText("chaos")).toBeInTheDocument();
		expect(screen.getByText("Credits: Bomb art by X")).toBeInTheDocument();
		expect(screen.getByRole("heading", { name: "Description" })).toBeInTheDocument();
		expect(screen.getByRole("heading", { name: "Why" })).toBeInTheDocument();
		expect(screen.getByText("ticks").tagName).toBe("STRONG");
		expect(screen.getByRole("heading", { name: "Versions" })).toBeInTheDocument();
		expect(screen.getByText("1.0.0")).toBeInTheDocument();
	});

	it("never draws a hostile description as markup", async () => {
		const { container } = await open({
			description_md:
				'<script>alert(1)</script>\n\n<img src=x onerror="alert(2)">\n\n[go](javascript:alert(3))'
		});
		expect(container.querySelector("script")).toBeNull();
		expect(container.querySelector("img[onerror], [onerror]")).toBeNull();
		expect(container.querySelector('a[href^="javascript" i]')).toBeNull();
	});

	it("shows the empty description text for the server's no-description sentence", async () => {
		await open({ description_md: "The author wrote no description." });
		expect(screen.getByText("The author wrote no description.")).toBeInTheDocument();
	});

	describe("Get", () => {
		function signIn(): void {
			storeAuth.isLoggedIn = true;
			storeAuth.isGuest = false;
			storeAuth.username = "mia";
		}

		afterEach(() => {
			storeAuth.isLoggedIn = false;
			storeAuth.username = "";
		});

		it("offers a free Get to a signed-in viewer who does not own the mod", async () => {
			signIn();
			const { container } = await open();
			const slot = container.querySelector('[data-slot="get"]') as HTMLElement;
			expect(within(slot).getByRole("button", { name: "Get" })).toBeEnabled();
			expect(within(slot).getByText("Free")).toBeInTheDocument();
			expect(slot.textContent).not.toMatch(/[$€£]|Blanks/);
		});

		it("hides Get for an owned mod and links to Decks", async () => {
			signIn();
			await open({ owned: true, players: 3 });
			expect(screen.queryByRole("button", { name: "Get" })).toBeNull();
			expect(screen.getByText("Owned")).toBeInTheDocument();
			expect(screen.getByRole("button", { name: "In your decks" })).toBeInTheDocument();
			expect(screen.getByText("Players: 3")).toBeInTheDocument();
		});

		it("hides Get for a signed-out viewer and says why", async () => {
			const { container } = await open();
			expect(screen.queryByRole("button", { name: "Get" })).toBeNull();
			expect(container.querySelector('[data-slot="get"]')?.textContent).toContain(
				"Sign in to get this mod."
			);
		});

		it("sends one acquire per click burst and flips to owned with the players", async () => {
			signIn();
			let finish!: (value: Awaited<ReturnType<typeof storeWorkshop.acquireWorkshopMod>>) => void;
			const acquire = vi
				.spyOn(storeWorkshop, "acquireWorkshopMod")
				.mockReturnValue(new Promise((resolve) => (finish = resolve)));
			await open();
			const button = screen.getByRole("button", { name: "Get" });
			await fireEvent.click(button);
			await fireEvent.click(button);
			expect(acquire).toHaveBeenCalledTimes(1);
			expect(acquire).toHaveBeenCalledWith("eldyn:cards");
			expect(screen.getByRole("button", { name: "Getting…" })).toBeDisabled();

			finish({ ok: true, data: { mod_id: "eldyn:cards", owned: true, players: 7 } });
			await waitFor(() => screen.getByText("Owned"));
			expect(screen.getByText("Players: 7")).toBeInTheDocument();
			expect(screen.getByRole("status")).toHaveTextContent("Added. You can pick it in Decks.");
			expect(screen.queryByRole("button", { name: "Get" })).toBeNull();
		});

		it("shows a localised failure and allows a retry", async () => {
			signIn();
			const acquire = vi
				.spyOn(storeWorkshop, "acquireWorkshopMod")
				.mockResolvedValueOnce({ ok: false, code: "server", detail: "" })
				.mockResolvedValueOnce({
					ok: true,
					data: { mod_id: "eldyn:cards", owned: true, players: 1 }
				});
			await open();
			await fireEvent.click(screen.getByRole("button", { name: "Get" }));
			await waitFor(() =>
				expect(screen.getByRole("alert")).toHaveTextContent("Could not get this mod. Try again.")
			);
			await fireEvent.click(screen.getByRole("button", { name: "Get" }));
			await waitFor(() => screen.getByText("Owned"));
			expect(acquire).toHaveBeenCalledTimes(2);
		});
	});

	it("shows Report as a disabled placeholder that says why", async () => {
		await open();
		const report = screen.getByRole("button", { name: "Report" });
		expect(report).toBeDisabled();
		expect(report).toHaveAccessibleDescription("Reporting opens in a later update.");
	});

	it("hides owner facts and actions from a visitor, and shows them to the owner", async () => {
		storeAuth.username = "";
		const { unmount } = await open();
		expect(screen.queryByRole("button", { name: "Edit" })).toBeNull();
		expect(screen.queryByText("Visibility")).toBeNull();
		unmount();

		storeAuth.username = "eldyn";
		await open({ owned: true });
		expect(screen.getByRole("button", { name: "Edit" })).toBeInTheDocument();
		expect(screen.getAllByText("Visibility").length).toBeGreaterThan(0);
	});

	it("keeps the owner's controls from an entitled player", async () => {
		storeAuth.username = "mia";
		const { unmount } = await open({ owned: true });
		expect(screen.getByText("Mine")).toBeInTheDocument();
		expect(screen.queryByRole("button", { name: "Edit" })).toBeNull();
		expect(screen.queryByRole("button", { name: "Delete" })).toBeNull();
		unmount();
		storeAuth.username = "";
	});

	it("shows the not-found state for a missing or hidden mod", async () => {
		vi.spyOn(storeWorkshop, "getWorkshopMod").mockResolvedValue({
			ok: false,
			code: "not_found",
			detail: ""
		});
		render(WorkshopDetail, {
			modId: "gone:mod",
			onback: () => {},
			onedit: () => {},
			ondeleted: () => {}
		});
		await waitFor(() => screen.getByText("Mod not found"));
	});

	it("moves between pictures with the arrow keys and never by itself", async () => {
		vi.useFakeTimers();
		try {
			vi.spyOn(storeWorkshop, "getWorkshopMod").mockResolvedValue({
				ok: true,
				data: { ...DETAIL, gallery_urls: ["/a.png", "/b.png"] }
			});
			render(WorkshopDetail, {
				modId: "eldyn:cards",
				onback: () => {},
				onedit: () => {},
				ondeleted: () => {}
			});
			await vi.waitFor(() => screen.getByRole("group"));
			const stage = screen.getAllByRole("group")[0];
			expect(screen.getByRole("button", { name: "Show picture 1 of 3" })).toHaveAttribute(
				"aria-pressed",
				"true"
			);

			vi.advanceTimersByTime(60_000);
			expect(screen.getByRole("button", { name: "Show picture 1 of 3" })).toHaveAttribute(
				"aria-pressed",
				"true"
			);

			await fireEvent.keyDown(stage, { key: "ArrowRight" });
			expect(screen.getByRole("button", { name: "Show picture 2 of 3" })).toHaveAttribute(
				"aria-pressed",
				"true"
			);
			expect(screen.getByRole("img", { name: "Cards Deluxe, picture 2 of 3" })).toHaveAttribute(
				"src",
				"/a.png"
			);
			await fireEvent.keyDown(stage, { key: "ArrowLeft" });
			await fireEvent.keyDown(stage, { key: "ArrowLeft" });
			expect(screen.getByRole("button", { name: "Show picture 3 of 3" })).toHaveAttribute(
				"aria-pressed",
				"true"
			);
		} finally {
			vi.useRealTimers();
		}
	});
});
