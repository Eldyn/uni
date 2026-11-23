// The Decks browse helpers: disjoint scopes, search and visibility filters,
// share-code shape, the share link and the ?code= deep-link parser.

import { describe, expect, it } from "vitest";
import {
	deckInScope,
	emptyDeckFilter,
	filterDecks,
	formatDeckTime,
	isShareCodeShape,
	normalizeDeckCode,
	overrideCounts,
	shareLinkFor,
	sharedCodeFromSearch
} from "$lib/decks/decksFormat";
import type { DeckRow } from "$stores/decksStore.svelte";

function deck(overrides: Partial<DeckRow> = {}): DeckRow {
	return {
		deck_id: 1,
		name: "Chaos Classic",
		description: "Seven-zero stack.",
		visibility: "private",
		base_deck: "uni:classic",
		mods: ["uni"],
		overrides: { cards: { "uni:seven": 4 }, settings: {} },
		copy_of: null,
		shared: false,
		owned: true,
		owner: "eldyn",
		availability: { ok: true, missing_mods: [] },
		created_s: 1_760_000_000,
		updated_s: 1_760_000_100,
		...overrides
	};
}

const OWN = deck({ deck_id: 1, name: "Mine", owned: true, visibility: "public" });
const FRIEND = deck({
	deck_id: 2,
	name: "Friend deck",
	owned: false,
	visibility: "friends",
	owner: "amico"
});
const PUBLIC = deck({
	deck_id: 3,
	name: "Public deck",
	owned: false,
	visibility: "public",
	owner: "rival"
});

describe("deck scopes", () => {
	it("keeps own, friends and public disjoint so a deck never repeats", () => {
		expect(deckInScope(OWN, "own")).toBe(true);
		expect(deckInScope(OWN, "public")).toBe(false);
		expect(deckInScope(FRIEND, "friends")).toBe(true);
		expect(deckInScope(FRIEND, "public")).toBe(false);
		expect(deckInScope(PUBLIC, "public")).toBe(true);
		expect(deckInScope(PUBLIC, "friends")).toBe(false);
	});

	it("filters by scope, query and visibility", () => {
		const all = [OWN, FRIEND, PUBLIC];

		expect(filterDecks(all, emptyDeckFilter("own")).map((entry) => entry.name)).toEqual(["Mine"]);
		expect(filterDecks(all, emptyDeckFilter("friends")).map((entry) => entry.name)).toEqual([
			"Friend deck"
		]);
		expect(filterDecks(all, emptyDeckFilter("public")).map((entry) => entry.name)).toEqual([
			"Public deck"
		]);

		expect(filterDecks(all, { ...emptyDeckFilter("public"), query: "rival" })).toHaveLength(1);
		expect(filterDecks(all, { ...emptyDeckFilter("public"), query: "seven" })).toHaveLength(1);
		expect(filterDecks(all, { ...emptyDeckFilter("public"), visibility: "friends" })).toHaveLength(
			0
		);
	});

	it("can be reset to a fresh filter", () => {
		expect(emptyDeckFilter("friends")).toEqual({
			scope: "friends",
			query: "",
			visibility: "all"
		});
	});
});

describe("share codes", () => {
	it("accepts exactly the server's eight-character alphabet", () => {
		expect(isShareCodeShape("ABCD2345")).toBe(true);
		expect(normalizeDeckCode(" abcd2345 ")).toBe("ABCD2345");
		expect(isShareCodeShape("abcd2345")).toBe(true);
		expect(isShareCodeShape("ABCD234")).toBe(false);
		expect(isShareCodeShape("ABCDE231")).toBe(false);
		expect(isShareCodeShape("ABCD0234")).toBe(false);
		expect(isShareCodeShape("ABCDI234")).toBe(false);
		expect(isShareCodeShape("ABCDL234")).toBe(false);
	});

	it("builds a link the Decks screen can open", () => {
		expect(shareLinkFor("ABCD2345")).toBe(`${window.location.origin}/decks?code=ABCD2345`);
	});

	it("reads the code out of a link search string", () => {
		expect(sharedCodeFromSearch("?code=abcd2345")).toBe("ABCD2345");
		expect(sharedCodeFromSearch("?code=nope")).toBeNull();
		expect(sharedCodeFromSearch("")).toBeNull();
	});
});

describe("deck presentation helpers", () => {
	it("counts card and setting overrides", () => {
		expect(overrideCounts(deck())).toEqual({ cards: 1, settings: 0 });
		expect(
			overrideCounts(deck({ overrides: { cards: { a: 1, b: 2 }, settings: { c: 3 } } }))
		).toEqual({ cards: 2, settings: 1 });
	});

	it("renders a timestamp in the viewer's locale", () => {
		expect(formatDeckTime(0, "en")).toBe("—");
		expect(formatDeckTime(1_760_000_000, "en").length).toBeGreaterThan(0);
	});
});
