// The wardrobe's colour draft: colour picks wait here until Save. A slot's
// draft belongs to one item, so it never tints another item in that slot.

import { beforeEach, describe, expect, it } from "vitest";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import type { Loadout } from "$lib/avatar/types";
import {
	applyColourDraft,
	draftColour,
	EMPTY_COLOUR_DRAFT,
	isColourDraftDirty,
	itemDefaultColours,
	pruneColourDraft,
	resetSlotColours
} from "$lib/collection/colourDraft";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";

function saved(): Loadout {
	return {
		shape: "uni:round",
		skin: "basic:red",
		slots: {
			eyes: { item: "uni:eyes_dot", colours: ["basic:red"] },
			mouth: { item: "uni:mouth_smile", colours: ["basic:red"] },
			motif: { item: "uni:motif_patches", colours: ["basic:red", "basic:red"] }
		}
	};
}

beforeEach(() => setCatalogueForTest(avatarFixture()));

describe("draftColour", () => {
	it("drafts the skin for the shape slot", () => {
		const draft = draftColour(EMPTY_COLOUR_DRAFT, saved(), "shape", 0, "basic:green");
		expect(draft.skin).toBe("basic:green");
		expect(applyColourDraft(saved(), draft).skin).toBe("basic:green");
	});

	it("drafts one region of a worn part and keeps the others", () => {
		const draft = draftColour(EMPTY_COLOUR_DRAFT, saved(), "motif", 1, "basic:green");
		expect(applyColourDraft(saved(), draft).slots.motif?.colours).toEqual([
			"basic:red",
			"basic:green"
		]);
	});

	it("adds a second region to the same slot's draft", () => {
		let draft = draftColour(EMPTY_COLOUR_DRAFT, saved(), "motif", 0, "basic:green");
		draft = draftColour(draft, applyColourDraft(saved(), draft), "motif", 1, "basic:green");
		expect(applyColourDraft(saved(), draft).slots.motif?.colours).toEqual([
			"basic:green",
			"basic:green"
		]);
	});

	it("ignores a slot nothing is worn in", () => {
		const draft = draftColour(EMPTY_COLOUR_DRAFT, saved(), "head_top", 0, "basic:green");
		expect(draft).toEqual(EMPTY_COLOUR_DRAFT);
	});

	it("never changes the loadout it is given", () => {
		const look = saved();
		applyColourDraft(look, draftColour(EMPTY_COLOUR_DRAFT, look, "eyes", 0, "basic:green"));
		expect(look).toEqual(saved());
	});
});

describe("isColourDraftDirty", () => {
	it("is clean for an empty draft and for a draft equal to the look", () => {
		expect(isColourDraftDirty(saved(), EMPTY_COLOUR_DRAFT)).toBe(false);
		const same = draftColour(EMPTY_COLOUR_DRAFT, saved(), "eyes", 0, "basic:red");
		expect(isColourDraftDirty(saved(), same)).toBe(false);
	});

	it("is dirty for a changed skin or region", () => {
		expect(
			isColourDraftDirty(
				saved(),
				draftColour(EMPTY_COLOUR_DRAFT, saved(), "shape", 0, "basic:green")
			)
		).toBe(true);
		expect(
			isColourDraftDirty(
				saved(),
				draftColour(EMPTY_COLOUR_DRAFT, saved(), "eyes", 0, "basic:green")
			)
		).toBe(true);
	});

	it("ignores the draft of an item that is no longer worn", () => {
		const draft = draftColour(EMPTY_COLOUR_DRAFT, saved(), "eyes", 0, "basic:green");
		const swapped = saved();
		swapped.slots.eyes = { item: "uni:eyes_wide", colours: [] };
		expect(isColourDraftDirty(swapped, draft)).toBe(false);
		expect(applyColourDraft(swapped, draft).slots.eyes).toEqual({
			item: "uni:eyes_wide",
			colours: []
		});
	});
});

describe("pruneColourDraft", () => {
	it("drops the entries for items no longer worn and the entries equal to the look", () => {
		let draft = draftColour(EMPTY_COLOUR_DRAFT, saved(), "eyes", 0, "basic:green");
		draft = draftColour(draft, saved(), "mouth", 0, "basic:red");
		draft = draftColour(draft, saved(), "motif", 1, "basic:green");
		const swapped = saved();
		swapped.slots.eyes = { item: "uni:eyes_wide", colours: [] };

		const pruned = pruneColourDraft(draft, swapped);

		expect(Object.keys(pruned.slots)).toEqual(["motif"]);
		expect(pruned.skin).toBeUndefined();
	});
});

describe("item default colours", () => {
	it("gives the colours a freshly equipped item starts with", () => {
		expect(itemDefaultColours("uni:eyes_dot", "basic:green")).toEqual(["basic:green"]);
	});

	it("drafts the default colours of the worn item", () => {
		const draft = resetSlotColours(EMPTY_COLOUR_DRAFT, saved(), "eyes");
		const look = applyColourDraft(saved(), draft);
		expect(look.slots.eyes?.colours).toEqual(itemDefaultColours("uni:eyes_dot", "basic:red"));
	});

	it("has no default for an unknown item", () => {
		expect(itemDefaultColours("uni:missing", "basic:red")).toBeNull();
	});
});
