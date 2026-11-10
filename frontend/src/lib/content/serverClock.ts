let skewMs = 0;

/** Remember how far the server clock is ahead of this device. */
export function setServerTime(serverSeconds: number, deviceNowMs: number = Date.now()): void {
	skewMs = serverSeconds * 1000 - deviceNowMs;
}

/** Forget the stored skew, as before the first server answer. */
export function resetServerClock(): void {
	skewMs = 0;
}

/** The current time on the server clock, in epoch milliseconds. */
export function serverNow(): number {
	return Date.now() + skewMs;
}
