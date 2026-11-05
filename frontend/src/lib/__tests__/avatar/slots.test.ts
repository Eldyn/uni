// The one slot source of truth: avatar look slots, equippable table cosmetic
// slots and catalogue-only fx slots, with a guard for each group.

import { describe, expect, it } from "vitest";
import {
	AVATAR_LOOK_SLOTS,
	COSMETIC_SLOTS,
	FX_SLOTS,
	isAvatarLookSlot,
	isCosmeticSlot,
	isFxSlot
} from "$lib/avatar/types";

describe("slot groups", () => {
	it("lists the avatar look slots in wardrobe order", () => {
		expect(AVATAR_LOOK_SLOTS).toEqual([
			"shape",
			"eyes",
			"mouth",
			"head_top",
			"mask",
			"bodywear",
			"set",
			"motif"
		]);
	});

	it("lists the equippable table cosmetic slots", () => {
		expect(COSMETIC_SLOTS).toEqual(["card_face", "card_back", "playmat", "background"]);
	});

	it("lists the catalogue-only fx slots", () => {
		expect(FX_SLOTS).toEqual(["fx_draw", "fx_win"]);
	});

	it("puts every slot in exactly one group", () => {
		const all = [...AVATAR_LOOK_SLOTS, ...COSMETIC_SLOTS, ...FX_SLOTS];
		expect(new Set(all).size).toBe(all.length);
	});
});

describe("slot guards", () => {
	it.each([
		["shape", true, false, false],
		["motif", true, false, false],
		["card_face", false, true, false],
		["background", false, true, false],
		["fx_draw", false, false, true],
		["fx_win", false, false, true],
		["unknown", false, false, false]
	] as const)("classifies %s", (slot, look, cosmetic, fx) => {
		expect(isAvatarLookSlot(slot)).toBe(look);
		expect(isCosmeticSlot(slot)).toBe(cosmetic);
		expect(isFxSlot(slot)).toBe(fx);
	});
});
