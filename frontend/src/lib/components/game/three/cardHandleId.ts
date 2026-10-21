/**
 * @file cardHandleId.ts
 * @brief Reads the packed numeric card id out of a render handle id.
 *
 * `CardRegistry` keys real cards by their packed `CompactCardV2` integer, so
 * the first card of the classic deck is `"0"`. Composite keys such as
 * `ring:alice:0` name a table slot instead of a card, and report `-1`.
 *
 * No Svelte, DOM or three.js import: the renderer tests this as plain data.
 */

/** @brief The packed numeric card id of a render handle, or -1 for a composite key. */
export function packedCardId(handleId: string): number {
	// `Number("")` is 0, so a blank handle would read as the first card.
	if (handleId.trim() === "") return -1;
	const numeric = Number(handleId);
	return Number.isSafeInteger(numeric) && numeric >= 0 ? numeric : -1;
}
