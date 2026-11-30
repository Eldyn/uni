/**
 * The numbered pager of the Workshop browse screen, as plain data.
 *
 * The current page and the filters in force live in the list query; this
 * module only decides which page buttons to draw, so the rule is testable
 * without a component.
 */

import type { WorkshopListQuery } from "$stores/workshopStore.svelte";

/** One slot of the pager: a page button, or a gap that stands for hidden pages. */
export type PagerSlot = { kind: "page"; page: number } | { kind: "gap"; after: number };

/** Pages that show on each side of the current page on a wide screen. */
export const PAGER_SIBLINGS_WIDE = 1;

/** Pages that show on each side of the current page on a phone. */
export const PAGER_SIBLINGS_PHONE = 0;

/**
 * @brief The slots of a pager over `pageCount` pages with `page` current.
 *
 * The first and last page always show, so a user can jump to both ends. The
 * pages within `siblings` of the current one show next to it. A gap of exactly
 * one hidden page shows that page instead, since a gap button would be no
 * smaller. A single page gives no slots: there is nothing to page.
 */
export function pagerSlots(page: number, pageCount: number, siblings: number): PagerSlot[] {
	if (pageCount <= 1) return [];
	const current = Math.min(Math.max(1, Math.trunc(page)), pageCount);
	const keep = new Set<number>([1, pageCount, current]);
	for (let offset = 1; offset <= siblings; offset++) {
		keep.add(current - offset);
		keep.add(current + offset);
	}
	const shown = [...keep].filter((n) => n >= 1 && n <= pageCount).sort((a, b) => a - b);

	const slots: PagerSlot[] = [];
	let last = 0;
	for (const n of shown) {
		const hidden = n - last - 1;
		if (last > 0 && hidden === 1) slots.push({ kind: "page", page: last + 1 });
		else if (last > 0 && hidden > 1) slots.push({ kind: "gap", after: last });
		slots.push({ kind: "page", page: n });
		last = n;
	}
	return slots;
}

/** One row range of a page: its first and last row, one-based and inclusive. */
export interface PageWindow {
	first: number;
	last: number;
}

/**
 * @brief The rows page `page` holds, for the line under the pager.
 *
 * The server clamps a page past the end to the last page, so this does the
 * same; the two must agree or the count line names rows the grid does not
 * show. No rows gives `null`: there is no range to name.
 */
export function pageWindow(page: number, pageSize: number, total: number): PageWindow | null {
	if (total <= 0) return null;
	const size = Math.max(1, Math.trunc(pageSize));
	const lastPage = Math.max(1, Math.ceil(total / size));
	const current = Math.min(Math.max(1, Math.trunc(page)), lastPage);
	const first = (current - 1) * size + 1;
	return { first, last: Math.min(total, current * size) };
}

/**
 * The query after a filter change. A new sort, range, tag or search starts at
 * page one, because the old page number points into a different result. A
 * change to the page alone keeps everything else.
 */
export function mergeQuery(
	query: WorkshopListQuery,
	next: Partial<WorkshopListQuery>
): WorkshopListQuery {
	const changesResult = (Object.keys(next) as (keyof WorkshopListQuery)[]).some(
		(key) => key !== "page" && key !== "pageSize" && next[key] !== query[key]
	);
	const page = next.page !== undefined ? next.page : changesResult ? 1 : query.page;
	return { ...query, ...next, page: Math.max(1, Math.trunc(page)) };
}
