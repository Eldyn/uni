/**
 * @file decksFormat.ts
 * @brief Presentation helpers for the Decks screens: browse scopes, filters,
 * timestamps, share codes and share links. None of these decide access.
 */

import type { DeckRow, DeckVisibility } from "$stores/decksStore.svelte";

/** The three browse tabs. They are disjoint: own decks never repeat in the
 * friends or public lists. */
export type DeckScope = "own" | "friends" | "public";

/** The browse toolbar's filter state. */
export interface DeckFilter {
	scope: DeckScope;
	query: string;
	visibility: DeckVisibility | "all";
}

/** The eight characters the server accepts, without 0/O or 1/I/L. */
const SHARE_CODE_PATTERN = /^[23456789ABCDEFGHJKMNPQRSTUVWXYZ]{8}$/;

/** A fresh browse filter on one scope. */
export function emptyDeckFilter(scope: DeckScope = "own"): DeckFilter {
	return { scope, query: "", visibility: "all" };
}

/** True when a deck belongs to one browse tab. */
export function deckInScope(deck: DeckRow, scope: DeckScope): boolean {
	if (scope === "own") return deck.owned;
	if (scope === "friends") return !deck.owned && deck.visibility === "friends";
	return !deck.owned && deck.visibility === "public";
}

/** Applies the tab, search and visibility filters. */
export function filterDecks(decks: DeckRow[], filter: DeckFilter): DeckRow[] {
	const query = filter.query.trim().toLowerCase();
	return decks.filter((deck) => {
		if (!deckInScope(deck, filter.scope)) return false;
		if (filter.visibility !== "all" && deck.visibility !== filter.visibility) return false;
		if (query === "") return true;
		return (
			deck.name.toLowerCase().includes(query) ||
			deck.description.toLowerCase().includes(query) ||
			deck.owner.toLowerCase().includes(query)
		);
	});
}

/** A server timestamp in the viewer's locale, or a dash for "never". */
export function formatDeckTime(seconds: number, locale: string): string {
	if (!Number.isFinite(seconds) || seconds <= 0) return "—";
	return new Intl.DateTimeFormat(locale, {
		dateStyle: "medium",
		timeStyle: "short"
	}).format(new Date(seconds * 1000));
}

/** Uppercase and trim a typed code; the server's alphabet has no lowercase. */
export function normalizeDeckCode(code: string): string {
	return code.trim().toUpperCase();
}

/** True for exactly the eight characters a share code can hold. */
export function isShareCodeShape(code: string): boolean {
	return SHARE_CODE_PATTERN.test(normalizeDeckCode(code));
}

/** How many card kinds and deck settings a deck overrides. */
export function overrideCounts(deck: DeckRow): { cards: number; settings: number } {
	return {
		cards: Object.keys(deck.overrides.cards).length,
		settings: Object.keys(deck.overrides.settings).length
	};
}

/** The link that opens a code-shared deck in the Decks screen. */
export function shareLinkFor(code: string): string {
	const path = `/decks?code=${encodeURIComponent(code)}`;
	if (typeof window === "undefined") return path;
	return `${window.location.origin}${path}`;
}

/** The valid share code in a `?code=` search string, or null. */
export function sharedCodeFromSearch(search: string): string | null {
	const code = new URLSearchParams(search).get("code");
	if (code === null) return null;
	const normalized = normalizeDeckCode(code);
	return isShareCodeShape(normalized) ? normalized : null;
}
