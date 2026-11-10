/**
 * @file blanksWait.ts
 * @brief When a Blanks provider can run again and how the wait reads.
 */

import type { BlanksProvider } from "$lib/shop/blanksProvider";

const SECONDS_PER_MINUTE = 60;
const SECONDS_PER_HOUR = 3600;

/** Unix seconds when the provider's current wait ends: the cap reset or the cooldown. */
export function blanksWaitEnd(provider: BlanksProvider): number {
	return isCapReached(provider) ? provider.resetsAt : provider.nextAt;
}

/** True when today's claims used the whole daily cap. */
export function isCapReached(provider: BlanksProvider): boolean {
	return provider.claimsToday >= provider.dailyCap;
}

function twoDigits(value: number): string {
	return String(value).padStart(2, "0");
}

/** Formats a wait as `m:ss`, or `h:mm:ss` from one hour up; never negative. */
export function formatCountdown(seconds: number): string {
	const total = Math.max(0, Math.ceil(seconds));
	const hours = Math.floor(total / SECONDS_PER_HOUR);
	const minutes = Math.floor((total % SECONDS_PER_HOUR) / SECONDS_PER_MINUTE);
	const rest = total % SECONDS_PER_MINUTE;
	if (hours > 0) return `${hours}:${twoDigits(minutes)}:${twoDigits(rest)}`;
	return `${minutes}:${twoDigits(rest)}`;
}
