// The browse screen: every state, the card anatomy, and the rule that search,
// tag and sort leave the component as a query for the server, never as a
// client-side filter.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, within } from "@testing-library/svelte";
import WorkshopBrowse from "$components/workshop/WorkshopBrowse.svelte";
import { defaultWorkshopQuery, type WorkshopMod } from "$stores/workshopStore.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storePresentation } from "$stores/presentation.svelte";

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
	players: 0,
	name: "Cards Deluxe",
	summary: "",
	author: { username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: []
};

const BLOCKED: WorkshopMod = {
	...DRAFT,
	mod_id: "rival:boards",
	name: "Boards Block",
	status: "blocked",
	owned: false
};

const PUBLISHED: WorkshopMod = {
	...DRAFT,
	mod_id: "rival:published",
	name: "Published Pack",
	summary: "A pack that changes the bombs.",
	author: { username: "rival" },
	status: "published",
	tags: ["cards", "chaos", "art", "extra"],
	owned: false
};

const noop = () => {};

function props(overrides: Record<string, unknown> = {}) {
	const mods = (overrides.mods as WorkshopMod[] | undefined) ?? [];
	return {
		mods: [] as WorkshopMod[],
		status: "ready" as const,
		failure: null,
		tags: [],
		query: defaultWorkshopQuery(),
		total: mods.length,
		pageCount: 1,
		strip: [] as WorkshopMod[],
		featured: [] as WorkshopMod[],
		onquery: noop,
		onretry: noop,
		onupload: noop,
		onopen: noop,
		...overrides
	};
}

describe("WorkshopBrowse states", () => {
	beforeEach(() => vi.restoreAllMocks());

	it("shows the empty state with an upload entry when nothing is published", () => {
		render(WorkshopBrowse, props());
		expect(screen.getByText("No public mods yet.")).toBeInTheDocument();
		expect(screen.getByText(/Nobody has published a mod yet/)).toBeInTheDocument();
		expect(screen.getAllByRole("button", { name: "Upload a mod" })).toHaveLength(2);
	});

	it("shows a skeleton of 12 card frames while it loads, with a spoken status", () => {
		const { container } = render(WorkshopBrowse, props({ status: "loading" }));
		expect(container.querySelectorAll(".workshop-skeleton")).toHaveLength(12);
		expect(screen.getByRole("status")).toHaveTextContent("Loading mods");
		expect(screen.queryByText("No public mods yet.")).not.toBeInTheDocument();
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
				failure: { ok: false, code: "server", detail: "database busy" },
				onretry
			})
		);
		expect(screen.getByText("database busy")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "Retry" }));
		expect(onretry).toHaveBeenCalledTimes(1);
	});

	it("says it cannot reach the server on a network failure", () => {
		render(
			WorkshopBrowse,
			props({ status: "error", failure: { ok: false, code: "network", detail: "" } })
		);
		expect(screen.getByText("Could not reach the server.")).toBeInTheDocument();
	});

	it("keeps the last good page under a dim when a refresh fails", () => {
		const { container } = render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				status: "error",
				failure: { ok: false, code: "network", detail: "" }
			})
		);
		expect(screen.getByText("Showing the last list that loaded.")).toBeInTheDocument();
		expect(screen.getByText("Published Pack")).toBeInTheDocument();
		expect(container.querySelector(".workshop-dim")).not.toBeNull();
	});

	it("shows the no-results state only when a filter is on, and clears it", async () => {
		const onquery = vi.fn();
		render(WorkshopBrowse, props({ query: { ...defaultWorkshopQuery(), tag: "chaos" }, onquery }));
		expect(screen.getByText("No mods match these filters.")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: "Clear filters" }));
		expect(onquery).toHaveBeenCalledWith({ tag: "", q: "" });
	});

	it("titles Your files and has its own empty text", () => {
		render(WorkshopBrowse, props({ query: defaultWorkshopQuery("mine") }));
		expect(screen.getAllByText("Your files").length).toBeGreaterThan(0);
		expect(screen.getByText(/You have not uploaded a mod yet/)).toBeInTheDocument();
	});
});

describe("WorkshopBrowse cards", () => {
	it("draws the card anatomy: capsule, name, author, summary, date and tag chips", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED] }));
		const card = screen.getByRole("button", { name: /Published Pack/ });
		expect(card.querySelector(".workshop-capsule-generated")).not.toBeNull();
		expect(within(card).getByText("Published Pack")).toBeInTheDocument();
		expect(within(card).getByText("by rival")).toBeInTheDocument();
		expect(within(card).getByText("A pack that changes the bombs.")).toBeInTheDocument();
		expect(within(card).getByText(/^Updated /)).toBeInTheDocument();
		// INFO: three chips at most; the page lists the rest.
		expect(within(card).getByText("cards")).toBeInTheDocument();
		expect(within(card).getByText("art")).toBeInTheDocument();
		expect(within(card).queryByText("extra")).not.toBeInTheDocument();
		expect(within(card).queryByText("rival:published")).not.toBeInTheDocument();
	});

	it("marks an owned mod and a locked mod, and opens a card", async () => {
		const onopen = vi.fn();
		render(
			WorkshopBrowse,
			props({ mods: [DRAFT, { ...PUBLISHED, entitlement_required: true }], onopen })
		);
		const [mine, theirs] = screen.getAllByRole("button", { name: /Cards Deluxe|Published Pack/ });
		expect(within(mine).getByText("Mine")).toBeInTheDocument();
		expect(within(theirs).getByText("Needs purchase")).toBeInTheDocument();
		await fireEvent.click(mine);
		expect(onopen).toHaveBeenCalledWith("eldyn:cards");
	});

	it("explains a pending or blocked mod on its card", () => {
		render(WorkshopBrowse, props({ mods: [DRAFT, BLOCKED] }));
		expect(screen.getByText("Pending review")).toBeInTheDocument();
		expect(screen.getByText(/stays in review until the server approves/)).toBeInTheDocument();
		expect(screen.getByText(/server blocked this mod/)).toBeInTheDocument();
	});

	it("draws the bundle capsule when the row has one", () => {
		const capsule_url = "/workshop/mods/rival:published/art/" + "a".repeat(64);
		render(WorkshopBrowse, props({ mods: [{ ...PUBLISHED, capsule_url }] }));
		const card = screen.getByRole("button", { name: /Published Pack/ });
		expect(card.querySelector("img.workshop-capsule")?.getAttribute("src")).toBe(capsule_url);
	});

	it("shows the mod count in the hero once the list is ready", () => {
		render(WorkshopBrowse, props({ mods: [DRAFT, PUBLISHED, BLOCKED] }));
		expect(within(screen.getByRole("banner")).getByText("3 mods")).toBeInTheDocument();
	});
});

describe("WorkshopBrowse home", () => {
	it("opens with a spotlight and a strip of the newest updates", async () => {
		const onopen = vi.fn();
		render(WorkshopBrowse, props({ mods: [PUBLISHED], strip: [PUBLISHED, BLOCKED], onopen }));
		const spotlight = screen.getByRole("region", { name: "Latest update" });
		expect(within(spotlight).getByText("Published Pack")).toBeInTheDocument();
		await fireEvent.click(within(spotlight).getByRole("button", { name: /Open/ }));
		expect(onopen).toHaveBeenCalledWith("rival:published");
		expect(screen.getByRole("heading", { name: "Recently updated" })).toBeInTheDocument();
	});

	it("hides the spotlight and strip when there is nothing to show", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED] }));
		expect(screen.queryByRole("region", { name: "Latest update" })).not.toBeInTheDocument();
	});

	it("hides the spotlight and strip while a filter or another sort is on", () => {
		const { unmount } = render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				strip: [PUBLISHED],
				query: { ...defaultWorkshopQuery(), q: "pa" }
			})
		);
		expect(screen.queryByRole("region", { name: "Latest update" })).not.toBeInTheDocument();
		unmount();
		render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				strip: [PUBLISHED],
				query: { ...defaultWorkshopQuery(), sort: "name" }
			})
		);
		expect(screen.queryByRole("region", { name: "Latest update" })).not.toBeInTheDocument();
	});

	it("hides the spotlight in Your files", () => {
		render(
			WorkshopBrowse,
			props({ mods: [DRAFT], strip: [PUBLISHED], query: defaultWorkshopQuery("mine") })
		);
		expect(screen.queryByRole("region", { name: "Latest update" })).not.toBeInTheDocument();
	});
});

describe("WorkshopBrowse sends queries to the server", () => {
	beforeEach(() => vi.useFakeTimers());
	afterEach(() => vi.useRealTimers());

	it("sends a sort tab at once, with the state in aria-pressed", async () => {
		const onquery = vi.fn();
		render(WorkshopBrowse, props({ mods: [PUBLISHED], onquery }));
		const group = screen.getByRole("group", { name: "Sort by" });
		expect(within(group).getByRole("button", { name: "Recently updated" })).toHaveAttribute(
			"aria-pressed",
			"true"
		);
		await fireEvent.click(within(group).getByRole("button", { name: "Name A–Z" }));
		expect(onquery).toHaveBeenCalledWith({ sort: "name" });
	});

	it("sends a tag, and sends it again to clear it", async () => {
		const onquery = vi.fn();
		const tags = [
			{ tag: "cards", count: 2 },
			{ tag: "chaos", count: 1 }
		];
		const { unmount } = render(WorkshopBrowse, props({ mods: [PUBLISHED], tags, onquery }));
		await fireEvent.click(screen.getByRole("button", { name: /^chaos/ }));
		expect(onquery).toHaveBeenLastCalledWith({ tag: "chaos" });
		unmount();

		render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				tags,
				query: { ...defaultWorkshopQuery(), tag: "chaos" },
				onquery
			})
		);
		await fireEvent.click(screen.getByRole("button", { name: /^chaos/ }));
		expect(onquery).toHaveBeenLastCalledWith({ tag: "" });
		expect(screen.getByRole("button", { name: /^chaos/ })).toHaveAttribute("aria-pressed", "true");
	});

	it("waits 300 ms after the last key, then sends the search once", async () => {
		const onquery = vi.fn();
		render(WorkshopBrowse, props({ mods: [PUBLISHED], onquery }));
		const box = screen.getByPlaceholderText("Name, author or tag");
		await fireEvent.input(box, { target: { value: "bo" } });
		await fireEvent.input(box, { target: { value: "bomb" } });
		vi.advanceTimersByTime(299);
		expect(onquery).not.toHaveBeenCalled();
		vi.advanceTimersByTime(1);
		expect(onquery).toHaveBeenCalledTimes(1);
		expect(onquery).toHaveBeenCalledWith({ q: "bomb" });
	});

	it("sends the search at once on Enter", async () => {
		const onquery = vi.fn();
		render(WorkshopBrowse, props({ mods: [PUBLISHED], onquery }));
		const box = screen.getByPlaceholderText("Name, author or tag");
		await fireEvent.input(box, { target: { value: "bomb" } });
		await fireEvent.submit(box.closest("form") as HTMLFormElement);
		expect(onquery).toHaveBeenCalledWith({ q: "bomb" });
		vi.advanceTimersByTime(1000);
		expect(onquery).toHaveBeenCalledTimes(1);
	});

	it("filters nothing on the client: the rows it gets are the rows it draws", async () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED, BLOCKED] }));
		await fireEvent.input(screen.getByPlaceholderText("Name, author or tag"), {
			target: { value: "zzz" }
		});
		expect(screen.getByText("Published Pack")).toBeInTheDocument();
		expect(screen.getByText("Boards Block")).toBeInTheDocument();
	});

	it("gives the tag rail no tag list in Your files", () => {
		render(
			WorkshopBrowse,
			props({
				mods: [DRAFT],
				tags: [{ tag: "cards", count: 1 }],
				query: defaultWorkshopQuery("mine")
			})
		);
		expect(screen.queryByRole("list", { name: "Tags" })).not.toBeInTheDocument();
	});
});

describe("WorkshopBrowse paging", () => {
	it("shows the total over every page, not the rows of this page", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED], total: 61, pageCount: 3 }));
		expect(screen.getByText("61 mod(s)")).toBeInTheDocument();
		expect(within(screen.getByRole("banner")).getByText("61 mods")).toBeInTheDocument();
	});

	it("numbers the pages, marks the current one and its row range", () => {
		render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				total: 61,
				pageCount: 3,
				query: { ...defaultWorkshopQuery(), page: 2 }
			})
		);
		const pager = screen.getByRole("navigation", { name: "Pages" });
		expect(within(pager).getByRole("button", { name: "Page 2" })).toHaveAttribute(
			"aria-current",
			"page"
		);
		expect(within(pager).getByText("Page 2 of 3 · mods 25–48 of 61")).toBeInTheDocument();
	});

	it("keeps every filter when another page is opened", async () => {
		const onquery = vi.fn();
		render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				total: 61,
				pageCount: 3,
				query: {
					...defaultWorkshopQuery(),
					sort: "popular",
					range: "month",
					tag: "chaos",
					q: "bo"
				},
				onquery
			})
		);
		await fireEvent.click(screen.getByRole("button", { name: "Page 3" }));
		expect(onquery).toHaveBeenCalledWith({ page: 3 });
		await fireEvent.click(screen.getByRole("button", { name: "Next page" }));
		expect(onquery).toHaveBeenLastCalledWith({ page: 2 });
	});

	it("disables the arrows at the ends and shows no pager for one page", () => {
		const { unmount } = render(
			WorkshopBrowse,
			props({ mods: [PUBLISHED], total: 61, pageCount: 3 })
		);
		expect(screen.getByRole("button", { name: "Previous page" })).toBeDisabled();
		expect(screen.getByRole("button", { name: "Next page" })).toBeEnabled();
		unmount();

		render(WorkshopBrowse, props({ mods: [PUBLISHED], total: 3, pageCount: 1 }));
		expect(screen.queryByRole("navigation", { name: "Pages" })).not.toBeInTheDocument();
	});

	it("hides the home rows from page two, where they would repeat the grid", () => {
		render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				strip: [PUBLISHED],
				total: 61,
				pageCount: 3,
				query: { ...defaultWorkshopQuery(), page: 2 }
			})
		);
		expect(screen.queryByRole("region", { name: "Latest update" })).not.toBeInTheDocument();
	});
});

describe("WorkshopBrowse popular and featured", () => {
	it("offers a time range only with the popular sort, and sends it", async () => {
		const onquery = vi.fn();
		const { unmount } = render(WorkshopBrowse, props({ mods: [PUBLISHED], onquery }));
		expect(screen.queryByRole("combobox", { name: "Played in" })).not.toBeInTheDocument();
		unmount();

		render(
			WorkshopBrowse,
			props({
				mods: [PUBLISHED],
				query: { ...defaultWorkshopQuery(), sort: "popular" },
				onquery
			})
		);
		const range = screen.getByRole("combobox", { name: "Played in" });
		expect(range).toHaveValue("week");
		await fireEvent.change(range, { target: { value: "month" } });
		expect(onquery).toHaveBeenCalledWith({ range: "month" });
	});

	it("shows the featured row from the most played rows, with no strip needed", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED], featured: [{ ...PUBLISHED, players: 9 }] }));
		const row = screen.getByRole("heading", { name: "Featured" }).closest("section");
		expect(row).not.toBeNull();
		expect(within(row as HTMLElement).getByText("Published Pack")).toBeInTheDocument();
	});

	it("hides the featured row when no mod has a player", () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED], featured: [] }));
		expect(screen.queryByRole("heading", { name: "Featured" })).not.toBeInTheDocument();
	});
});

describe("WorkshopBrowse calm mode", () => {
	afterEach(() => storePresentation.setQuality("auto"));

	it("turns calm mode on for the low tier", () => {
		storePresentation.setQuality("low");
		const { container } = render(WorkshopBrowse, props({ mods: [PUBLISHED] }));
		expect(container.querySelector(".workshop-browse")).toHaveAttribute("data-calm", "true");
	});

	it("turns calm mode on when the player disabled animations", () => {
		storeAnimation.enabled = false;
		const { container } = render(WorkshopBrowse, props({ mods: [PUBLISHED] }));
		expect(container.querySelector(".workshop-browse")).toHaveAttribute("data-calm", "true");
		storeAnimation.enabled = true;
	});

	it("keeps the lift and the animation on a capable device", () => {
		storePresentation.setQuality("high");
		storeAnimation.enabled = true;
		const { container } = render(WorkshopBrowse, props({ mods: [PUBLISHED] }));
		expect(container.querySelector(".workshop-browse")).toHaveAttribute("data-calm", "false");
	});
});
