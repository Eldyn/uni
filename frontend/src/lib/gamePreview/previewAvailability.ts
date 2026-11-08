/**
 * @file previewAvailability.ts
 * @brief Whether a game preview can run at all on this device and session.
 *
 * Reads reactive stores, so a call inside `$derived` tracks them. The lease
 * and the store borrow can still refuse a stage that passes this check.
 */

import { storeAuth } from "$stores/auth.svelte";
import { storeGame } from "$stores/game.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";

/**
 * Mirrors the refusals of `storeGame.beginPreview`, so the default mode and
 * the store agree while real match frames wait for their snapshot.
 * @returns true with WebGL, without reduced motion, outside a match and with a username.
 */
export function gamePreviewAvailable(): boolean {
	return (
		storeWebglCapability.hardwareAccelerated &&
		!storeWebglCapability.reducedMotion &&
		!storeGame.inMatch &&
		storeGame.lastSeq === null &&
		!storeGame.matchIntroPending &&
		storeAuth.username !== ""
	);
}
