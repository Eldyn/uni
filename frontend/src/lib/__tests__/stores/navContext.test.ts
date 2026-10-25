import { describe, it, expect } from "vitest";
import {
	splitNavItems,
	storeNavContext,
	type NavContext,
	type NavContextItem,
} from "$stores/navContext.svelte";

function makeItems(count: number): NavContextItem[] {
	return Array.from({ length: count }, (_, index) => ({
		id: `item-${index}`,
		label: `Item ${index}`,
		icon: "folder",
	}));
}

function ids(items: NavContextItem[]): string[] {
	return items.map((item) => item.id);
}

describe("splitNavItems", () => {
	it("keeps the first four items primary and the rest in overflow, in order", () => {
		const { primary, overflow } = splitNavItems(makeItems(6));

		expect(ids(primary)).toEqual(["item-0", "item-1", "item-2", "item-3"]);
		expect(ids(overflow)).toEqual(["item-4", "item-5"]);
	});

	it("leaves overflow empty when every item fits", () => {
		const { primary, overflow } = splitNavItems(makeItems(3));

		expect(ids(primary)).toEqual(["item-0", "item-1", "item-2"]);
		expect(overflow).toEqual([]);
	});

	it("moves every item to overflow when no primary slots exist", () => {
		const { primary, overflow } = splitNavItems(makeItems(3), 0);

		expect(primary).toEqual([]);
		expect(ids(overflow)).toEqual(["item-0", "item-1", "item-2"]);
	});
});

describe("storeNavContext", () => {
	it("starts empty and round-trips an assigned context", () => {
		expect(storeNavContext.current).toBeUndefined();

		const context: NavContext = {
			items: makeItems(2),
			activeId: "item-0",
			onSelect: () => {},
			onBack: () => {},
		};
		storeNavContext.current = context;
		expect(storeNavContext.current).toEqual(context);

		storeNavContext.current = undefined;
		expect(storeNavContext.current).toBeUndefined();
	});
});
