// The responsive tile row: six tiles across at wide, four at medium, three at
// narrow, and no empty shell when a row has nothing to show.

import { afterEach, describe, expect, it } from "vitest";
import { cleanup, render } from "@testing-library/svelte";
import { createRawSnippet } from "svelte";
import CategoryRow from "$components/customisation/CategoryRow.svelte";
import type { Snippet } from "svelte";
import rowSource from "../../components/customisation/CategoryRow.svelte?raw";
import appCss from "../../../app.css?raw";

function tileSnippet(): Snippet {
	return createRawSnippet(() => ({ render: () => "<span data-tile>tile</span>" }));
}

function cssBlock(source: string, selector: string): string {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	const match = source.match(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`));
	if (!match) throw new Error(`rule not found: ${selector}`);
	return match[1];
}

afterEach(cleanup);

describe("CategoryRow", () => {
	it("renders six tiles across at the wide breakpoint", () => {
		expect(cssBlock(rowSource, ".category-row-grid")).toMatch(
			/grid-template-columns:\s*repeat\(6,\s*minmax\(0,\s*1fr\)\)/
		);
	});

	it("drops to four and then three on narrower screens", () => {
		expect(rowSource).toMatch(
			/@media \(max-width: 1200px\)[\s\S]*?grid-template-columns:\s*repeat\(4,\s*minmax\(0,\s*1fr\)\)/
		);
		expect(rowSource).toMatch(
			/@media \(max-width: 900px\)[\s\S]*?grid-template-columns:\s*repeat\(3,\s*minmax\(0,\s*1fr\)\)/
		);
	});

	it("renders nothing when the row is empty", () => {
		const { container } = render(CategoryRow, {
			props: { label: "For you", items: [], children: tileSnippet() }
		});
		expect(container.querySelector(".category-row")).toBeNull();
	});

	it("renders the supplied tiles when there are items", () => {
		const items = [{ id: "uni:eyes_wide" }];
		const { container } = render(CategoryRow, {
			props: { label: "For you", items, children: tileSnippet() }
		});
		expect(container.querySelectorAll("[data-tile]")).toHaveLength(1);
	});

	it("renders the For you row's title in the thick Pypx face", () => {
		const { container } = render(CategoryRow, {
			props: {
				label: "For you",
				items: [{ id: "uni:eyes_wide" }],
				showTitle: true,
				variant: "for-you",
				children: tileSnippet()
			}
		});
		const title = container.querySelector(".category-row-title");
		expect(title).toHaveClass("pypx-thick");
		expect(cssBlock(appCss, ".pypx-thick")).toMatch(/font-family:\s*var\(--pypx\)/);
		expect(cssBlock(appCss, ".pypx-thick")).toMatch(/font-weight:\s*800/);
	});

	it("keeps the For you tiles smaller and on a single line", () => {
		expect(cssBlock(rowSource, '.category-row[data-row="for-you"] .category-row-grid')).toMatch(
			/grid-template-columns:\s*repeat\(8,\s*minmax\(0,\s*1fr\)\)/
		);
	});
});
