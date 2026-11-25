/** Tries a dynamic import again after a short pause, a bounded number of times. */
export async function importWithRetry<T>(
	load: () => Promise<T>,
	retries = 2,
	delayMs = 600
): Promise<T> {
	let failure: unknown;
	for (let attempt = 0; attempt <= retries; attempt += 1) {
		if (attempt > 0) await new Promise<void>((resolve) => setTimeout(resolve, delayMs));
		try {
			return await load();
		} catch (error) {
			failure = error;
		}
	}
	throw failure;
}
