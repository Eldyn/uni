// The collection's avatar draft helpers: try-on of any item, the revert of
// every part the account does not own, the revert of every locked colour,
// and the try-on check.

import { beforeEach, describe, expect, it } from "vitest";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import type { CatalogueItem, Loadout } from "$lib/avatar/types";
import {
	hasTryOn,
	revertLockedColours,
	revertUnowned,
	tryOnLoadout
} from "$lib/collection/avatarDraft";
import { avatarFixture, fullLoadout } from "$lib/__tests__/avatar/avatarFixture";

const STARTERS = ["uni:round", "uni:eyes_dot", "uni:mouth_smile"];

function item(id: string): CatalogueItem {
	const found = avatarFixture().items.find((entry) => entry.id === id);
	if (!found) throw new Error(`no item ${id}`);
	return found;
}

function baseLoadout(): Loadout {
	return {
		shape: "uni:round",
		skin: "basic:red",
		slots: {
			eyes: { item: "uni:eyes_dot", colours: ["basic:red"] },
			mouth: { item: "uni:mouth_smile", colours: ["basic:red"] },
			head_top: { item: "uni:hat_cap", colours: ["basic:green"] }
		}
	};
}

beforeEach(() => {
	setCatalogueForTest(avatarFixture());
});

describe("tryOnLoadout", () => {
	it("wears an unowned eyes item on a copy of the draft", () => {
		const draft = baseLoadout();
		const owned = new Set([...STARTERS, "uni:hat_cap"]);

		const next = tryOnLoadout(draft, item("uni:eyes_wide"), owned);

		expect(next.slots.eyes?.item).toBe("uni:eyes_wide");
		expect(next.slots.head_top?.item).toBe("uni:hat_cap");
		expect(draft.slots.eyes?.item).toBe("uni:eyes_dot");
	});

	it("gives an unowned item the first swatch, not the skin", () => {
		const next = tryOnLoadout(baseLoadout(), item("uni:eyes_wide"), new Set(STARTERS));
		expect(next.slots.eyes?.colours).toEqual(["basic:red"]);

		const green = { ...baseLoadout(), skin: "basic:green" };
		const tried = tryOnLoadout(green, item("uni:eyes_wide"), new Set(STARTERS));
		const owned = tryOnLoadout(
			green,
			item("uni:eyes_wide"),
			new Set([...STARTERS, "uni:eyes_wide"])
		);
		expect(tried.slots.eyes?.colours).toEqual(["basic:red"]);
		expect(owned.slots.eyes?.colours).toEqual(["basic:green"]);
	});

	it("clears the part slots a tried-on set covers", () => {
		const next = tryOnLoadout(baseLoadout(), item("uni:set_suit"), new Set(STARTERS));
		expect(next.slots.set?.item).toBe("uni:set_suit");
		expect(next.slots.head_top).toBeUndefined();
	});
});

describe("revertUnowned", () => {
	it("restores the saved part for each unowned item and keeps owned ones and the shape", () => {
		const saved = fullLoadout();
		const owned = new Set([...STARTERS, "uni:hat_cap", "uni:mask_bandit", "uni:body_scarf"]);
		const draft: Loadout = {
			shape: "uni:round",
			skin: "basic:green",
			slots: {
				eyes: { item: "uni:eyes_wide", colours: ["basic:red"] },
				mouth: { item: "uni:mouth_smile", colours: ["basic:green"] },
				head_top: { item: "uni:hat_float", colours: ["basic:red"] },
				mask: { item: "uni:mask_bandit", colours: ["basic:green"] }
			}
		};

		const next = revertUnowned(draft, saved, owned);

		expect(next.shape).toBe("uni:round");
		expect(next.skin).toBe("basic:green");
		expect(next.slots.eyes).toEqual(saved.slots.eyes);
		expect(next.slots.head_top).toEqual(saved.slots.head_top);
		expect(next.slots.mouth).toEqual({ item: "uni:mouth_smile", colours: ["basic:green"] });
		expect(next.slots.mask).toEqual({ item: "uni:mask_bandit", colours: ["basic:green"] });
		expect(next.slots.bodywear).toBeUndefined();
		expect(draft.slots.eyes?.item).toBe("uni:eyes_wide");
	});

	it("empties a slot the saved look leaves empty", () => {
		const saved = baseLoadout();
		const draft = tryOnLoadout(saved, item("uni:mask_bandit"), new Set(STARTERS));
		const next = revertUnowned(draft, saved, new Set([...STARTERS, "uni:hat_cap"]));
		expect(next.slots.mask).toBeUndefined();
	});

	it("brings back the saved parts an unowned set cleared", () => {
		const saved = baseLoadout();
		const owned = new Set([...STARTERS, "uni:hat_cap"]);
		const draft = tryOnLoadout(saved, item("uni:set_suit"), owned);

		const next = revertUnowned(draft, saved, owned);

		expect(next.slots.set).toBeUndefined();
		expect(next.slots.head_top).toEqual(saved.slots.head_top);
	});

	it("returns an unowned shape to the saved shape", () => {
		const saved = baseLoadout();
		const draft = { ...baseLoadout(), shape: "uni:square" };
		expect(revertUnowned(draft, saved, new Set(STARTERS)).shape).toBe("uni:round");
	});
});

describe("hasTryOn", () => {
	it("is true only while the draft wears an unowned item", () => {
		const owned = new Set([...STARTERS, "uni:hat_cap"]);
		expect(hasTryOn(baseLoadout(), owned)).toBe(false);
		expect(hasTryOn(tryOnLoadout(baseLoadout(), item("uni:eyes_wide"), owned), owned)).toBe(true);
		expect(hasTryOn({ ...baseLoadout(), shape: "uni:square" }, owned)).toBe(true);
	});
});

describe("revertLockedColours", () => {
	const LOCKED = new Set(["uni:neon:hot", "uni:neon:volt"]);

	it("puts the saved skin and saved region colours back over locked swatches", () => {
		const draft = baseLoadout();
		draft.skin = "uni:neon:hot";
		draft.slots.eyes = { item: "uni:eyes_dot", colours: ["uni:neon:volt"] };

		const reverted = revertLockedColours(draft, baseLoadout(), LOCKED);

		expect(reverted.skin).toBe("basic:red");
		expect(reverted.slots.eyes?.colours).toEqual(["basic:red"]);
		expect(reverted.slots.head_top?.colours).toEqual(["basic:green"]);
		expect(draft.skin).toBe("uni:neon:hot");
	});

	it("falls back to an unlocked swatch for a part the saved look lacks", () => {
		const draft = baseLoadout();
		draft.slots.mask = { item: "uni:mask_bandit", colours: ["uni:neon:hot"] };

		const reverted = revertLockedColours(draft, baseLoadout(), LOCKED);

		const colour = reverted.slots.mask?.colours[0];
		expect(colour).toBeTruthy();
		expect(LOCKED.has(colour ?? "")).toBe(false);
	});

	it("leaves a look without locked swatches as it is", () => {
		expect(revertLockedColours(baseLoadout(), baseLoadout(), LOCKED)).toEqual(baseLoadout());
	});
});
