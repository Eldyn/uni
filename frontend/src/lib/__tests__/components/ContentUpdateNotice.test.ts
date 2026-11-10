import { describe, expect, it, vi } from "vitest";
import { fireEvent, render } from "@testing-library/svelte";
import { flushSync } from "svelte";
import ContentUpdateNotice from "$components/common/ContentUpdateNotice.svelte";
import { ContentUpdateStore } from "$lib/stores/contentUpdate.svelte";

function renderNotice(reload = vi.fn()) {
	const store = new ContentUpdateStore({ reload });
	const view = render(ContentUpdateNotice, { props: { store } });
	return { store, reload, ...view };
}

describe("ContentUpdateNotice", () => {
	it("renders nothing while no update is available", () => {
		const { queryByRole } = renderNotice();
		expect(queryByRole("status")).toBeNull();
	});

	it("shows a polite status with refresh and dismiss once announced", () => {
		const { store, getByRole } = renderNotice();
		store.announce(2);
		flushSync();

		const notice = getByRole("status");
		expect(notice.getAttribute("aria-live")).toBe("polite");
		expect(notice.textContent).toContain("Shop content updated. Refresh to see it.");
		expect(getByRole("button", { name: "Refresh" })).toBeTruthy();
		expect(getByRole("button", { name: "Dismiss" })).toBeTruthy();
	});

	it("calls the injected reload on refresh", async () => {
		const { store, reload, getByRole } = renderNotice();
		store.announce(2);
		flushSync();

		await fireEvent.click(getByRole("button", { name: "Refresh" }));
		expect(reload).toHaveBeenCalledOnce();
	});

	it("hides on dismiss and shows again only for a newer version", async () => {
		const { store, getByRole, queryByRole } = renderNotice();
		store.announce(2);
		flushSync();

		await fireEvent.click(getByRole("button", { name: "Dismiss" }));
		expect(queryByRole("status")).toBeNull();

		store.announce(2);
		flushSync();
		expect(queryByRole("status")).toBeNull();

		store.announce(3);
		flushSync();
		expect(queryByRole("status")).not.toBeNull();
	});

	it("stays hidden during a live match and shows after it ends", () => {
		const store = new ContentUpdateStore({ reload: vi.fn() });
		let inMatch = true;
		const { queryByRole } = render(ContentUpdateNotice, { store, inMatch: () => inMatch });
		store.announce(2);
		flushSync();
		expect(queryByRole("status")).toBeNull();

		inMatch = false;
		store.announce(3);
		flushSync();
		expect(queryByRole("status")).not.toBeNull();
	});
});
