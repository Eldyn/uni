import { afterEach, describe, expect, it, vi } from "vitest";
import { acquireLease, currentLeaseCount, onLeaseReleased } from "$lib/gamePreview/previewLease";

describe("previewLease", () => {
	const leases: Array<{ release(): void }> = [];

	function take(onRevoked: () => void = vi.fn()) {
		const lease = acquireLease(onRevoked);
		leases.push(lease);
		return lease;
	}

	afterEach(() => {
		for (const lease of leases.splice(0)) lease.release();
	});

	it("holds one lease at a time", () => {
		expect(currentLeaseCount()).toBe(0);
		const lease = take();
		expect(lease.active).toBe(true);
		expect(currentLeaseCount()).toBe(1);
	});

	it("revokes the current holder before handing out the next lease", () => {
		const order: string[] = [];
		const first = take(() => order.push("first revoked"));
		const second = take(() => order.push("second revoked"));
		order.push("second acquired");

		expect(order).toEqual(["first revoked", "second acquired"]);
		expect(first.active).toBe(false);
		expect(second.active).toBe(true);
		expect(currentLeaseCount()).toBe(1);
	});

	it("frees the slot on release, and a second release does nothing", () => {
		const onRevoked = vi.fn();
		const lease = take(onRevoked);
		lease.release();
		lease.release();

		expect(lease.active).toBe(false);
		expect(currentLeaseCount()).toBe(0);
		expect(onRevoked).not.toHaveBeenCalled();
	});

	it("a revoked lease's release does not free the new holder", () => {
		const first = take();
		const second = take();
		first.release();

		expect(second.active).toBe(true);
		expect(currentLeaseCount()).toBe(1);
	});

	it("tells listeners when a holder releases, not when it is revoked", () => {
		const listener = vi.fn();
		const stop = onLeaseReleased(listener);
		const first = take();
		take();
		expect(listener).not.toHaveBeenCalled();

		first.release();
		expect(listener).not.toHaveBeenCalled();

		leases[1].release();
		expect(listener).toHaveBeenCalledTimes(1);

		stop();
		take().release();
		expect(listener).toHaveBeenCalledTimes(1);
	});

	it("a holder revoked inside its own revoke callback cannot re-take the slot", () => {
		let retaken: { active: boolean } | null = null;
		take(() => {
			retaken = acquireLease(vi.fn());
		});
		const second = take();

		expect(second.active).toBe(true);
		expect(retaken!.active).toBe(false);
		expect(currentLeaseCount()).toBe(1);
	});
});
