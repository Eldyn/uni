/**
 * @file previewLease.ts
 * @brief The single slot for a live game preview canvas.
 *
 * A game preview mounts the full game scene, so only one may be alive at a
 * time. The newest stage wins: acquiring revokes the current holder first,
 * and that holder falls back to its poster. When a holder releases, the
 * stages that lost the slot hear about it and may try again.
 */

export interface Lease {
	/** False once the lease is released or revoked. */
	readonly active: boolean;
	release(): void;
}

interface Holder {
	onRevoked: () => void;
}

let current: Holder | null = null;
const releaseListeners = new Set<() => void>();

/**
 * @brief Takes the preview slot, revoking the current holder first.
 * @param onRevoked Called once if a later acquire takes the slot away.
 */
export function acquireLease(onRevoked: () => void): Lease {
	const holder: Holder = { onRevoked };
	// INFO: a loop, not an if: a revoke callback may itself acquire.
	while (current !== null) {
		const previous = current;
		current = null;
		previous.onRevoked();
	}
	current = holder;

	return {
		get active() {
			return current === holder;
		},
		release() {
			if (current !== holder) return;
			current = null;
			for (const listener of [...releaseListeners]) listener();
		}
	};
}

/**
 * @brief Listens for a holder giving the slot back (not for a revoke).
 * @returns A function that removes the listener.
 */
export function onLeaseReleased(listener: () => void): () => void {
	releaseListeners.add(listener);
	return () => {
		releaseListeners.delete(listener);
	};
}

/** @returns 0 or 1: the number of live leases. */
export function currentLeaseCount(): number {
	return current === null ? 0 : 1;
}
