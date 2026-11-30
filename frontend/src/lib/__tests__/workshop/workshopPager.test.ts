// The numbered pager of the browse screen as data: which page buttons show,
// which row range the page holds, and the rule that every filter survives a
// page change while a new filter starts again at page one.

import { describe, expect, it } from "vitest";
import {
	PAGER_SIBLINGS_PHONE,
	PAGER_SIBLINGS_WIDE,
	mergeQuery,
	pageWindow,
	pagerSlots
} from "$lib/workshop/workshopPager";
import { defaultWorkshopQuery } from "$stores/workshopStore.svelte";

const pages = (slots: ReturnType<typeof pagerSlots>): string[] =>
	slots.map((slot) => (slot.kind === "page" ? String(slot.page) : "…"));

describe("pagerSlots", () => {
	it("shows no pager for a single page", () => {
		expect(pagerSlots(1, 1, PAGER_SIBLINGS_WIDE)).toEqual([]);
		expect(pagerSlots(1, 0, PAGER_SIBLINGS_WIDE)).toEqual([]);
	});

	it("shows every page when they all fit", () => {
		expect(pages(pagerSlots(1, 3, PAGER_SIBLINGS_WIDE))).toEqual(["1", "2", "3"]);
	});

	it("keeps the first page, the last page and the neighbours of the current one", () => {
		expect(pages(pagerSlots(5, 10, PAGER_SIBLINGS_WIDE))).toEqual([
			"1",
			"…",
			"4",
			"5",
			"6",
			"…",
			"10"
		]);
	});

	it("draws a lone hidden page instead of a gap, since it takes the same room", () => {
		expect(pages(pagerSlots(1, 3, PAGER_SIBLINGS_PHONE))).toEqual(["1", "2", "3"]);
		expect(pages(pagerSlots(1, 6, PAGER_SIBLINGS_PHONE))).toEqual(["1", "…", "6"]);
	});

	it("drops the neighbours on a phone and keeps both ends reachable", () => {
		expect(pages(pagerSlots(4, 10, PAGER_SIBLINGS_PHONE))).toEqual(["1", "…", "4", "…", "10"]);
	});

	it("clamps a page past the end to the last page", () => {
		expect(pages(pagerSlots(99, 3, PAGER_SIBLINGS_WIDE))).toEqual(["1", "2", "3"]);
	});
});

describe("pageWindow", () => {
	it("names the first and last row of the page for the count line", () => {
		expect(pageWindow(1, 24, 61)).toEqual({ first: 1, last: 24 });
		expect(pageWindow(3, 24, 61)).toEqual({ first: 49, last: 61 });
	});

	it("has no rows to name when the result is empty", () => {
		expect(pageWindow(1, 24, 0)).toBeNull();
	});

	it("clamps a page past the end, matching the server's own clamp", () => {
		expect(pageWindow(9, 24, 61)).toEqual({ first: 49, last: 61 });
	});
});

describe("mergeQuery", () => {
	const popular = { ...defaultWorkshopQuery(), sort: "popular", range: "month" } as const;
	const onPageFive = { ...popular, tag: "chaos", q: "bomb", page: 5 };

	it("keeps every filter when only the page changes", () => {
		expect(mergeQuery(onPageFive, { page: 2 })).toEqual({ ...onPageFive, page: 2 });
	});

	it("starts at page one when a filter changes the result", () => {
		expect(mergeQuery(onPageFive, { sort: "name" }).page).toBe(1);
		expect(mergeQuery(onPageFive, { range: "week" }).page).toBe(1);
		expect(mergeQuery(onPageFive, { tag: "art" }).page).toBe(1);
		expect(mergeQuery(onPageFive, { q: "bombs" }).page).toBe(1);
		expect(mergeQuery(onPageFive, { scope: "mine" }).page).toBe(1);
	});

	it("keeps the page when a filter is sent again unchanged", () => {
		expect(mergeQuery(onPageFive, { tag: "chaos" }).page).toBe(5);
	});

	it("never yields a page below one", () => {
		expect(mergeQuery(onPageFive, { page: 0 }).page).toBe(1);
	});
});
