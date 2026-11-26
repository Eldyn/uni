// The per-colour count model: id parsing, colour groups, face rows, the
// shared "N per colour" count and the starting-hand-first setting order.

import { describe, expect, it } from "vitest";
import {
	faceRows,
	groupKindsByColour,
	orderSettingDecls,
	parseCardKind,
	rowCount,
	setRowCount,
	settingBounds
} from "$lib/decks/deckColours";

const KINDS = [
	"uni:blue_1",
	"uni:red_1",
	"uni:red_draw2",
	"uni:blue_draw2",
	"uni:wild",
	"uni:wild_draw4",
	"uni:red_0",
	"bombs:bomb"
];

describe("parseCardKind", () => {
	it("reads colour and face from the generated id", () => {
		expect(parseCardKind("uni:red_1")).toEqual({
			kind: "uni:red_1",
			group: "red",
			colour: "red",
			face: "1"
		});
		expect(parseCardKind("uni:blue_draw2").face).toBe("+2");
		expect(parseCardKind("uni:wild_draw4")).toMatchObject({ group: "wild", face: "jolly_draw4" });
	});

	it("keeps an unknown id in the other group", () => {
		expect(parseCardKind("bombs:bomb")).toMatchObject({ group: "other", face: null });
		expect(parseCardKind("uni:purple_1")).toMatchObject({ group: "other", face: null });
	});
});

describe("groupKindsByColour", () => {
	it("groups in suit order and sorts by face", () => {
		const groups = groupKindsByColour(KINDS);
		expect(groups.map((entry) => entry.group)).toEqual(["red", "blue", "wild", "other"]);
		expect(groups[0].cards.map((card) => card.kind)).toEqual([
			"uni:red_0",
			"uni:red_1",
			"uni:red_draw2"
		]);
	});
});

describe("face rows", () => {
	it("builds one row per face, wilds marked as totals", () => {
		const rows = faceRows(KINDS);
		expect(rows.map((row) => row.face)).toEqual(["0", "1", "+2", "jolly", "jolly_draw4"]);
		expect(rows[1].kinds.map((card) => card.kind)).toEqual(["uni:red_1", "uni:blue_1"]);
		expect(rows[3].wild).toBe(true);
		expect(rows[1].wild).toBe(false);
	});

	it("reads a shared count and null when colours differ", () => {
		const [, ones] = faceRows(KINDS);
		expect(rowCount(ones, { "uni:red_1": 2, "uni:blue_1": 2 })).toBe(2);
		expect(rowCount(ones, { "uni:red_1": 2, "uni:blue_1": 1 })).toBeNull();
	});

	it("sets every colour of a row and clamps at zero", () => {
		const [, ones] = faceRows(KINDS);
		const next = setRowCount(ones, { "uni:red_1": 1, "uni:wild": 4 }, 3);
		expect(next).toEqual({ "uni:red_1": 3, "uni:blue_1": 3, "uni:wild": 4 });
		expect(setRowCount(ones, next, -2)["uni:red_1"]).toBe(0);
	});
});

describe("settings order", () => {
	it("puts the starting hand first", () => {
		const ordered = orderSettingDecls([
			{ key: "uni:count_zeros" },
			{ key: "uni:starting_cards" },
			{ key: "uni:count_draw_two" }
		]);
		expect(ordered.map((decl) => decl.key)).toEqual([
			"uni:starting_cards",
			"uni:count_draw_two",
			"uni:count_zeros"
		]);
	});

	it("derives slider bounds when the declaration omits them", () => {
		expect(settingBounds({ default: 7, min: 5, max: 20 })).toEqual({ min: 5, max: 20 });
		expect(settingBounds({ default: 7 })).toEqual({ min: 0, max: 14 });
	});
});
