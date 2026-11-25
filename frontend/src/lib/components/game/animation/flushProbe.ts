/**
 * @file flushProbe.ts
 * @brief Named work counters for the in-match flush.
 *
 * The board must do no per-card work when a snapshot repeats itself, and only
 * the one card that moved when a single card moves. Counting those events
 * where they happen is the only way a test can see them; the counters stay
 * disabled in production, so the cost of an untouched board is one boolean
 * check per event.
 */

const counts = new Map<string, number>();
let enabled = false;
let armed = false;

export function enableFlushProbe(): void {
	enabled = true;
}

/** Whether the probe counts. A reader gates its own subscriptions on this, so
 *  a production board is never woken by a counter it does not report. */
export function flushProbeEnabled(): boolean {
	return enabled;
}

export function disableFlushProbe(): void {
	enabled = false;
	armed = false;
	counts.clear();
}

/** Clears the counts and starts counting. Tests call this once the board has
 *  mounted, so mount-time work is never counted. */
export function resetFlushProbe(): void {
	counts.clear();
	armed = true;
}

/** Counts one unit of `name` of flush work, optionally for one card id. */
export function bumpFlush(name: string, cardId?: string): void {
	if (!enabled || !armed) return;
	const key = cardId === undefined ? name : `${name}:${cardId}`;
	counts.set(key, (counts.get(key) ?? 0) + 1);
}

export function flushProbeCounts(): Record<string, number> {
	return Object.fromEntries([...counts].sort((a, b) => b[1] - a[1]));
}
