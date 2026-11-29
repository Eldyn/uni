// The detail title shows the mod's name and its author, never the raw id.

import { afterEach, describe, expect, it, vi } from "vitest";
import { render, screen, waitFor } from "@testing-library/svelte";
import WorkshopDetail from "$components/workshop/WorkshopDetail.svelte";
import { storeWorkshop, type WorkshopModDetail } from "$stores/workshopStore.svelte";

const DETAIL: WorkshopModDetail = {
	mod_id: "eldyn:cards",
	name: "Cards Deluxe",
	summary: "",
	author: { id: 1, username: "eldyn" },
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
});
