// The shared purchase summary: the art on its rarity frame, the name, rarity
// and price, a rule set's mods and a failed buy's reason. It owns no actions;
// the purchase modal does.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, render, screen } from "@testing-library/svelte";
import ItemDetail from "$components/shop/ItemDetail.svelte";
import { itemPreviewLoadout } from "$lib/avatar/previewLoadout";
import type { BuyFailure } from "$lib/shop/shopBackend";
import type { RuleSetItem } from "$lib/shop/rules";
import type { CatalogueItem, Loadout } from "$lib/avatar/types";

const baked = vi.hoisted(() => ({ set: vi.fn(), destroy: vi.fn() }));

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		get url() {
			return "blob:item";
		},
		set: baked.set,
		destroy: baked.destroy
	})
}));

const viewer: Loadout = { shape: "uni:round", skin: "basic:green", slots: {} };

function makeItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: "uni:test",
		slot: "eyes",
		name: "Test Eyes",
		asset: { kind: "strip", path: "eyes/uni_eyes_dot.png" },
		regions: 1,
		rarity: "rare",
		price: 600,
		...overrides
	};
}

const ruleSet: RuleSetItem = {
	id: "uni:rules_party",
	name: "Party Rules",
	mods: ["progressive", "draw_stacking"],
	requires_mods: [],
	rarity: "rare",
	price: 250,
	starter: false,
	hidden: false,
	order: 10
};

function renderDetail(item: CatalogueItem | RuleSetItem, props: Record<string, unknown> = {}) {
	return render(ItemDetail, {
		props: {
			item,
			owned: false,
			error: null,
			loadout: viewer,
			...props
		}
	});
}

afterEach(cleanup);

describe("ItemDetail", () => {
	it("shows the name, the price and the rarity frame", () => {
		const { container } = renderDetail(makeItem());
		expect(screen.getByText("uni:test")).toBeInTheDocument();
		expect(screen.getByText("600")).toBeInTheDocument();
		expect(container.querySelector('[data-rarity="rare"]')).toBeTruthy();
	});

	it("bakes the item with default colors on the detail art", () => {
		baked.set.mockClear();
		const item = makeItem();
		const { container } = renderDetail(item, { owned: false });

		expect(container.querySelector(".item-art")?.getAttribute("style") ?? "").not.toContain(
			"background-image"
		);
		expect(baked.set).toHaveBeenCalledWith(itemPreviewLoadout(item, viewer, false));
	});

	it("lists a rule set's mods and shows no avatar art", () => {
		const { container } = renderDetail(ruleSet);

		expect(screen.getByText("Progressive")).toBeInTheDocument();
		expect(screen.getByText("Draw Stacking")).toBeInTheDocument();
		expect(container.querySelector(".detail-art")).toBeNull();
	});

	it("owns no BUY, TRY ON or CONFIRM action", () => {
		renderDetail(makeItem());

		expect(screen.queryByRole("button")).toBeNull();
	});

	const FAILURES: [BuyFailure, RegExp][] = [
		["insufficient_cash", /not enough blank/i],
		["already_owned", /already own/i],
		["not_available", /no longer available/i],
		["unknown_item", /does not exist/i],
		["guest", /register to buy/i]
	];

	for (const [reason, expected] of FAILURES) {
		it(`shows the ${reason} reason line for a failed buy`, () => {
			renderDetail(makeItem(), { error: reason });
			expect(screen.getByRole("alert")).toHaveTextContent(expected);
			cleanup();
		});
	}
});
