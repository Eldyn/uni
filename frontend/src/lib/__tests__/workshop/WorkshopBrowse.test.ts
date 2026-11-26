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
	owned: true
};

const BLOCKED: WorkshopMod = {
	...DRAFT,
	mod_id: "rival:boards",
	visibility: "public",
	status: "blocked",
	owned: false
};

const PUBLISHED: WorkshopMod = {
	...DRAFT,
	mod_id: "rival:published",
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
		expect(list.getByText("rival:published")).toBeInTheDocument();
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
		await fireEvent.click(screen.getByText("eldyn:cards"));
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
		expect(screen.getByText("rival:published")).toBeInTheDocument();

		await fireEvent.input(screen.getByPlaceholderText("Search mod id"), {
			target: { value: "boards" }
		});

		expect(screen.queryByText("rival:published")).not.toBeInTheDocument();
		expect(screen.getByText("rival:boards")).toBeInTheDocument();
	});

	it("shows the filtered-empty state and clears the filters", async () => {
		render(WorkshopBrowse, props({ mods: [PUBLISHED] }));

		await fireEvent.input(screen.getByPlaceholderText("Search mod id"), {
			target: { value: "nothing" }
		});
		expect(screen.getByText("No mods match these filters.")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Clear filters" }));
		expect(screen.getByText("rival:published")).toBeInTheDocument();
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

		const cards = screen.getAllByRole("button", { name: /eldyn:cards|rival:published/ });
		expect(cards).toHaveLength(2);
		for (const card of cards) {
			expect(card.querySelectorAll(".workshop-thumb-cell")).toHaveLength(25);
			expect(within(card).getByText("Mod")).toBeInTheDocument();
		}
		const [mine, theirs] = cards;
		expect(within(mine).getByText("Mine")).toBeInTheDocument();
		expect(within(theirs).getByText("Community")).toBeInTheDocument();
		expect(within(theirs).getByText("Needs purchase")).toBeInTheDocument();
		expect(within(mine).queryByText("Needs purchase")).not.toBeInTheDocument();
	});
});
