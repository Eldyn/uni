// A shop home shelf row: a titled header with a See all button over a
// horizontal list of items, each drawn by the caller's snippet.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { createRawSnippet } from "svelte";
import ShelfRow from "$components/shop/ShelfRow.svelte";
import type { CatalogueItem } from "$lib/avatar/types";
import type { ShelfRowSpec } from "$lib/shop/shopRows";

afterEach(cleanup);

function makeItem(id: string): CatalogueItem {
	return {
		id: `uni:${id}`,
		slot: "eyes",
		name: id,
		asset: { kind: "strip", path: "x.png" },
		regions: 0,
		rarity: "common",
		price: 100
	};
}

const renderItem = createRawSnippet((item: () => { id: string }) => ({
	render: () => `<span class="probe-item">${item().id}</span>`
}));

function accessibleDescription(element: HTMLElement): string {
	const ids = element.getAttribute("aria-describedby")?.split(" ") ?? [];
	return ids.map((id) => document.getElementById(id)?.textContent ?? "").join(" ");
}

function makeSpec(overrides: Partial<ShelfRowSpec> = {}): ShelfRowSpec {
	return {
		id: "new",
		title: { kind: "message", key: "shop_row_new", fallback: "New" },
		items: [makeItem("a"), makeItem("b"), makeItem("c")],
		...overrides
	};
}

describe("ShelfRow", () => {
	it("titles the row from a message key", () => {
		render(ShelfRow, { props: { spec: makeSpec(), render: renderItem, onseeall: vi.fn() } });

		expect(screen.getByRole("heading", { name: "New" })).toBeTruthy();
	});

	it("titles the row from literal text", () => {
		const spec = makeSpec({ title: { kind: "literal", text: "Spooky picks" } });
		render(ShelfRow, { props: { spec, render: renderItem, onseeall: vi.fn() } });

		expect(screen.getByRole("heading", { name: "Spooky picks" })).toBeTruthy();
	});

	it("draws every item through the snippet inside list items", () => {
		render(ShelfRow, { props: { spec: makeSpec(), render: renderItem, onseeall: vi.fn() } });

		const list = screen.getByRole("list");
		const entries = within(list).getAllByRole("listitem");
		expect(entries).toHaveLength(3);
		expect(entries.map((entry) => entry.textContent?.trim())).toEqual(["uni:a", "uni:b", "uni:c"]);
	});

	it("draws a single item without scroll arrows", () => {
		const spec = makeSpec({ items: [makeItem("solo")] });
		render(ShelfRow, { props: { spec, render: renderItem, onseeall: vi.fn() } });

		expect(screen.getAllByRole("listitem")).toHaveLength(1);
		expect(screen.getAllByRole("button")).toHaveLength(1);
	});

	it("asks for the full list from See all", async () => {
		const onseeall = vi.fn();
		render(ShelfRow, { props: { spec: makeSpec(), render: renderItem, onseeall } });

		await fireEvent.click(screen.getByRole("button", { name: /See all/ }));
		expect(onseeall).toHaveBeenCalledTimes(1);
	});

	it("describes each See all button by its own row title", () => {
		render(ShelfRow, { props: { spec: makeSpec(), render: renderItem, onseeall: vi.fn() } });
		render(ShelfRow, {
			props: {
				spec: makeSpec({ id: "popular", title: { kind: "literal", text: "Hat week" } }),
				render: renderItem,
				onseeall: vi.fn()
			}
		});

		const buttons = screen.getAllByRole("button", { name: /See all/ });
		expect(buttons.map((button) => button.getAttribute("aria-describedby"))).toEqual([
			"shelf-row-title-new",
			"shelf-row-title-popular"
		]);
		expect(buttons.map((button) => accessibleDescription(button))).toEqual(["New", "Hat week"]);
	});

	it("renders nothing for an empty row", () => {
		const { container } = render(ShelfRow, {
			props: { spec: makeSpec({ items: [] }), render: renderItem, onseeall: vi.fn() }
		});

		expect(container.querySelector(".shelf-row")).toBeNull();
		expect(screen.queryByRole("button")).toBeNull();
	});
});
