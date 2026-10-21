import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import {
	defaultItemChoice,
	itemPreviewLoadout,
	storefrontBase,
	wearItem
} from "$lib/avatar/previewLoadout";
import { resolveLayers } from "$lib/avatar/slotRules";
import { hexToRgb } from "$lib/avatar/tint";
import type { CatalogueItem, Loadout } from "$lib/avatar/types";
import { avatarFixture } from "./avatarFixture";

const FIRST_SWATCH = "basic:red";
const SKIN = "basic:green";

function makeItem(overrides: Partial<CatalogueItem>): CatalogueItem {
	return {
		id: "uni:test",
		slot: "eyes",
		name: "Test",
		asset: { kind: "strip", path: "eyes/uni_test.png" },
		regions: 1,
		rarity: "common",
		price: 100,
		...overrides
	};
}

const viewer: Loadout = {
	shape: "uni:round",
	skin: SKIN,
	slots: { eyes: { item: "uni:eyes_dot", colours: ["basic:green"] } }
};

const saved: Loadout = {
	shape: "uni:tall",
	skin: SKIN,
	slots: {
		eyes: { item: "uni:eyes_wide", colours: ["basic:blue"] },
		head_top: { item: "uni:hat_cap", colours: [] }
	}
};

beforeEach(() => setCatalogueForTest(avatarFixture()));
afterEach(() => setCatalogueForTest(avatarFixture()));

describe("defaultItemChoice", () => {
	it("gives region 1 the skin and the other regions the first swatch when owned", () => {
		const choice = defaultItemChoice(makeItem({ regions: 3 }), SKIN, true);

		expect(choice.colours).toEqual([SKIN, FIRST_SWATCH, FIRST_SWATCH]);
	});

	it("gives every region the first swatch when the item is not owned", () => {
		const choice = defaultItemChoice(makeItem({ regions: 2 }), SKIN, false);

		expect(choice.colours).toEqual([FIRST_SWATCH, FIRST_SWATCH]);
	});

	it("skips region 1 for a motif, because the skin already tints it", () => {
		const choice = defaultItemChoice(makeItem({ slot: "motif", regions: 3 }), SKIN, true);

		expect(choice.colours).toEqual([FIRST_SWATCH, FIRST_SWATCH]);
	});

	it("gives a no-region item an empty color list", () => {
		expect(defaultItemChoice(makeItem({ slot: "set", regions: 0 }), SKIN, true).colours).toEqual(
			[]
		);
	});

	it("uses a swatch id default instead of the skin or the first swatch", () => {
		const item = makeItem({ regions: 2, default_colors: ["basic:green", "basic:blue"] });

		expect(defaultItemChoice(item, SKIN, true).colours).toEqual(["basic:green", "basic:blue"]);
		expect(defaultItemChoice(item, SKIN, false).colours).toEqual(["basic:green", "basic:blue"]);
	});

	it("stores nothing for a hex default, so the render falls back to it", () => {
		const item = makeItem({ regions: 1, default_colors: ["#202020"] });

		expect(defaultItemChoice(item, SKIN, true).colours).toEqual([]);
	});

	it("a motif default list starts at region 2", () => {
		const item = makeItem({ slot: "motif", regions: 3, default_colors: ["basic:green"] });

		expect(defaultItemChoice(item, SKIN, true).colours).toEqual(["basic:green", FIRST_SWATCH]);
	});
});

describe("storefrontBase", () => {
	it("uses the catalogue's display body when the saved body differs", () => {
		const base = storefrontBase(saved);

		expect(base.shape).toBe("uni:round");
		expect(base.shape).not.toBe(saved.shape);
	});

	it("keeps the saved skin and every non-body slot", () => {
		const base = storefrontBase(saved);

		expect(base.skin).toBe(SKIN);
		expect(base.slots.eyes).toEqual(saved.slots.eyes);
		expect(base.slots.head_top).toEqual(saved.slots.head_top);
	});

	it("falls back to the default look when nothing is saved", () => {
		const base = storefrontBase(null);

		expect(base.shape).toBe("uni:round");
		expect(base.skin).toBe(FIRST_SWATCH);
		expect(Object.keys(base.slots).sort()).toEqual(["eyes", "mouth"]);
	});

	it("does not change the saved loadout", () => {
		const before = JSON.stringify(saved);
		storefrontBase(saved);

		expect(JSON.stringify(saved)).toBe(before);
	});
});

describe("wearItem", () => {
	it("wears an item on a given base without replacing its body", () => {
		const preview = wearItem(saved, makeItem({ slot: "mask", id: "uni:mask_bandit" }), true);

		expect(preview.shape).toBe(saved.shape);
		expect(preview.skin).toBe(saved.skin);
		expect(preview.slots.eyes).toEqual(saved.slots.eyes);
		expect(preview.slots.head_top).toEqual(saved.slots.head_top);
		expect(preview.slots.mask?.item).toBe("uni:mask_bandit");
	});

	it("swaps the given base's body for a body item", () => {
		const preview = wearItem(saved, makeItem({ slot: "shape", id: "uni:round" }), true);

		expect(preview.shape).toBe("uni:round");
		expect(preview.slots.head_top).toEqual(saved.slots.head_top);
	});
});

describe("itemPreviewLoadout", () => {
	it("wears an owned part on the viewer's shape and skin", () => {
		const preview = itemPreviewLoadout(makeItem({ slot: "head_top" }), viewer, true);

		expect(preview.shape).toBe("uni:round");
		expect(preview.skin).toBe(SKIN);
		expect(preview.slots.eyes).toEqual(viewer.slots.eyes);
		expect(preview.slots.head_top).toEqual({ item: "uni:test", colours: [SKIN] });
	});

	it("keeps the saved skin and uses the first swatch for the part when not owned", () => {
		const preview = itemPreviewLoadout(makeItem({ slot: "head_top" }), viewer, false);

		expect(preview.skin).toBe(SKIN);
		expect(preview.slots.head_top?.colours).toEqual([FIRST_SWATCH]);
	});

	it("wears an item on top of the storefront decoration", () => {
		const preview = itemPreviewLoadout(
			makeItem({ slot: "mask", id: "uni:mask_bandit" }),
			saved,
			true
		);

		expect(preview.shape).toBe("uni:round");
		expect(preview.skin).toBe(SKIN);
		expect(preview.slots.eyes).toEqual(saved.slots.eyes);
		expect(preview.slots.head_top).toEqual(saved.slots.head_top);
		expect(preview.slots.mask?.item).toBe("uni:mask_bandit");
	});

	it("previews a body item by swapping only the display body", () => {
		const base = storefrontBase(saved);
		const preview = itemPreviewLoadout(makeItem({ slot: "shape", id: "uni:tall" }), saved, true);

		expect(preview.shape).toBe("uni:tall");
		expect(preview.skin).toBe(SKIN);
		expect(preview.slots.eyes).toEqual(saved.slots.eyes);
		expect(preview.slots.head_top).toEqual(saved.slots.head_top);
		expect(base.shape).toBe("uni:round");
	});

	it("does not change the storefront base when the item becomes owned", () => {
		const item = makeItem({ slot: "head_top" });
		const base = storefrontBase(saved);
		const preview = itemPreviewLoadout(item, saved, true);

		expect(preview.shape).toBe(base.shape);
		expect(preview.skin).toBe(base.skin);
		expect(preview.slots.eyes).toEqual(base.slots.eyes);
	});

	it("does not change the viewer's loadout", () => {
		const before = JSON.stringify(viewer);
		itemPreviewLoadout(makeItem({ slot: "mask" }), viewer, true);

		expect(JSON.stringify(viewer)).toBe(before);
	});

	it("resolves to a tinted layer, not an uncolored one", () => {
		const preview = itemPreviewLoadout(
			makeItem({ id: "uni:eyes_wide", slot: "eyes" }),
			viewer,
			true
		);
		const layer = resolveLayers(preview).find((entry) => entry.slot === "eyes");

		expect(layer?.colours[0]).toEqual(hexToRgb("#4aa85a"));
	});
});
