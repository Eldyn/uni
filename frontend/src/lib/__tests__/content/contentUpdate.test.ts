import { describe, expect, it, vi } from "vitest";
import { ContentUpdateStore } from "$lib/stores/contentUpdate.svelte";

describe("ContentUpdateStore", () => {
	it("starts with nothing available", () => {
		const store = new ContentUpdateStore();
		expect(store.available).toBe(false);
		expect(store.visible).toBe(false);
		expect(store.version).toBe(0);
	});

	it("shows after an announcement", () => {
		const store = new ContentUpdateStore();
		store.announce(3);
		expect(store.available).toBe(true);
		expect(store.version).toBe(3);
		expect(store.visible).toBe(true);
	});

	it("ignores an older or equal announcement", () => {
		const store = new ContentUpdateStore();
		store.announce(3);
		store.announce(2);
		store.announce(3);
		expect(store.version).toBe(3);
	});

	it("hides after dismiss until a newer version arrives", () => {
		const store = new ContentUpdateStore();
		store.announce(3);
		store.dismiss();
		expect(store.visible).toBe(false);
		expect(store.available).toBe(true);
		store.announce(3);
		expect(store.visible).toBe(false);
		store.announce(4);
		expect(store.visible).toBe(true);
	});

	it("refresh calls the injected reload", () => {
		const reload = vi.fn();
		const store = new ContentUpdateStore({ reload });
		store.refresh();
		expect(reload).toHaveBeenCalledOnce();
	});
});
