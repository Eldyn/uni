// The browse screen's states and rows: empty, unavailable, filtered, and the
// draft/blocked explanation a host needs before the mod is usable.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, within } from "@testing-library/svelte";
import WorkshopBrowse from "$components/workshop/WorkshopBrowse.svelte";
import type { WorkshopMod } from "$stores/workshopStore.svelte";

const DRAFT: WorkshopMod = {
	mod_id: "eldyn:cards",
	version: "1.0.0",
	visibility: "public",
	status: "draft",
	bundle_bytes: 2048,
	updated_s: 1_760_000_000,
	published_s: 0,
	entitlement_required: false,
	owned: true,
	name: "Cards Deluxe",
	summary: "",
	author: { id: 1, username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: []
};

const BLOCKED: WorkshopMod = {
	...DRAFT,
	mod_id: "rival:boards",
	name: "Boards Block",
	visibility: "public",
	status: "blocked",
	owned: false
};

const PUBLISHED: WorkshopMod = {
	...DRAFT,
	mod_id: "rival:published",
	name: "Published Pack",
	author: { id: 2, username: "rival" },
	status: "published",
	owned: false
};

const noop = () => {};

function props(overrides: Record<string, unknown> = {}) {
	return {
		mods: [] as WorkshopMod[],
		status: "ready" as const,
		failure: null,
		onretry: noop,
		onupload: noop,
		onopen: noop,
		...overrides
	};
}

describe("WorkshopBrowse", () => {
	beforeEach(() => {
		vi.restoreAllMocks();
	});

	it("shows both empty states before the first upload", () => {
		render(WorkshopBrowse, props());

		expect(screen.getByText("No public mods yet.")).toBeInTheDocument();
		expect(screen.getByText(/have not uploaded a mod yet/)).toBeInTheDocument();
		expect(screen.getAllByRole("button", { name: "Upload a mod" })).toHaveLength(2);
	});

	it("shows the unavailable state when the server has the feature off", () => {
		render(WorkshopBrowse, props({ status: "unavailable" }));

		expect(screen.getByText("Workshop unavailable")).toBeInTheDocument();
	});

	it("offers registration to a guest and login to an expired session", () => {
		const { unmount } = render(WorkshopBrowse, props({ status: "guest" }));
		expect(screen.getByRole("button", { name: "Register" })).toBeInTheDocument();
		unmount();

		render(WorkshopBrowse, props({ status: "unauthorized" }));
		expect(screen.getByRole("button", { name: "Sign in" })).toBeInTheDocument();
	});

	it("shows the server detail on an error and retries", async () => {
		const onretry = vi.fn();
		render(
			WorkshopBrowse,
			props({
				status: "error",
				failure: { ok: false, code: "network", detail: "connection lost" },
				onretry
			})
		);

		expect(screen.getByText("connection lost")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "Retry" }));
		expect(onretry).toHaveBeenCalledTimes(1);
	});

	it("renders every requested row field", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED] }));

		const list = within(screen.getByRole("list", { name: "Workshop mods" }));
		expect(list.getByText("Published Pack")).toBeInTheDocument();
		expect(list.getByText("v1.0.0")).toBeInTheDocument();
		expect(list.getByText("Public")).toBeInTheDocument();
		expect(list.getByText("2.0 KiB")).toBeInTheDocument();
		expect(list.getByText("Published")).toBeInTheDocument();
		expect(list.queryByText("Mine")).not.toBeInTheDocument();
	});

	it("marks an owned mod and opens it", async () => {
		const onopen = vi.fn();
		render(WorkshopBrowse, props({ mods: [DRAFT], onopen }));

		expect(screen.getByText("Mine")).toBeInTheDocument();
		await fireEvent.click(screen.getByText("Cards Deluxe"));
		expect(onopen).toHaveBeenCalledWith("eldyn:cards");
	});

	it("explains a public draft as pending review", () => {
		render(WorkshopBrowse, props({ mods: [DRAFT] }));

		expect(screen.getByText("Pending review")).toBeInTheDocument();
		expect(screen.getByText(/stays in review until the server approves/)).toBeInTheDocument();
	});

	it("explains a blocked mod", () => {
		render(WorkshopBrowse, props({ mods: [BLOCKED] }));

		const list = within(screen.getByRole("list", { name: "Workshop mods" }));
		expect(list.getByText("Blocked")).toBeInTheDocument();
		expect(list.getByText(/server blocked this mod/)).toBeInTheDocument();
	});

	it("filters by the search field", async () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED, BLOCKED] }));
		expect(screen.getByText("Published Pack")).toBeInTheDocument();

		await fireEvent.input(screen.getByPlaceholderText("Search mod id"), {
			target: { value: "boards" }
		});

		expect(screen.queryByText("Published Pack")).not.toBeInTheDocument();
		expect(screen.getByText("Boards Block")).toBeInTheDocument();
	});

	it("shows the filtered-empty state and clears the filters", async () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED] }));

		await fireEvent.input(screen.getByPlaceholderText("Search mod id"), {
			target: { value: "nothing" }
		});
		expect(screen.getByText("No mods match these filters.")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Clear filters" }));
		expect(screen.getByText("Published Pack")).toBeInTheDocument();
	});

	it("heads the page with the mod counts and the upload entry", async () => {
		const onupload = vi.fn();
		render(WorkshopBrowse, props({ mods: [DRAFT, PUBLISHED, BLOCKED], onupload }));

		const hero = within(screen.getByRole("banner"));
		expect(hero.getByRole("heading", { name: "Workshop" })).toBeInTheDocument();
		expect(hero.getByText("3 mods")).toBeInTheDocument();
		expect(hero.getByText("Yours: 1")).toBeInTheDocument();
		await fireEvent.click(hero.getByRole("button", { name: "Upload a mod" }));
		expect(onupload).toHaveBeenCalledTimes(1);
	});

	it("hides the counts while the list loads", () => {
		render(WorkshopBrowse, props({ status: "loading" }));
		expect(screen.getByRole("heading", { name: "Workshop" })).toBeInTheDocument();
		expect(screen.queryByText(/^\d+ mods$/)).not.toBeInTheDocument();
	});

	it("draws each mod as a card with a thumbnail, kind and owner", () => {
		render(WorkshopBrowse, props({ mods: [DRAFT, { ...PUBLISHED, entitlement_required: true }] }));

		const cards = screen.getAllByRole("button", { name: /Cards Deluxe|Published Pack/ });
		expect(cards).toHaveLength(2);
		for (const card of cards) {
			expect(card.querySelector(".workshop-capsule-generated")).not.toBeNull();
			expect(within(card).getByText("Mod")).toBeInTheDocument();
		}
		const [mine, theirs] = cards;
		expect(within(mine).getByText("Mine")).toBeInTheDocument();
		expect(within(theirs).getByText("Community")).toBeInTheDocument();
		expect(within(theirs).getByText("Needs purchase")).toBeInTheDocument();
		expect(within(mine).queryByText("Needs purchase")).not.toBeInTheDocument();
	});

	it("shows the name and the author instead of the id", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED] }));

		const card = screen.getByRole("button", { name: /Published Pack/ });
		expect(within(card).getByText("Published Pack")).toBeInTheDocument();
		expect(within(card).getByText("by rival")).toBeInTheDocument();
		expect(within(card).queryByText("rival:published")).not.toBeInTheDocument();
	});

	it("draws the bundle capsule when the row has one", () => {
		const capsule_url = "/workshop/mods/rival:published/art/" + "a".repeat(64);
		render(WorkshopBrowse, props({ mods: [{ ...PUBLISHED, capsule_url }] }));

		const card = screen.getByRole("button", { name: /Published Pack/ });
		expect(card.querySelector("img.workshop-capsule")?.getAttribute("src")).toBe(capsule_url);
		expect(card.querySelector(".workshop-capsule-generated")).toBeNull();
	});

	it("finds a mod by its name or its author", async () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED, BLOCKED] }));

		await fireEvent.input(screen.getByPlaceholderText("Search mod id"), {
			target: { value: "published pack" }
		});
		expect(screen.getByText("Published Pack")).toBeInTheDocument();
		expect(screen.queryByText("Boards Block")).not.toBeInTheDocument();
	});
});
