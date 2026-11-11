// Turns the server's provider state into runnable providers: availability
// from the clock and counters, and an ad provider that claims only with proof.

import { describe, expect, it, vi } from "vitest";
import { toProvider } from "$lib/shop/blanksProvider";
import { createAdProvider } from "$lib/shop/providers/adProvider";
import type { BlanksProviderState } from "$lib/shop/shopBackend";

const NOW_SECONDS = 1_760_000_000;

function state(overrides: Partial<BlanksProviderState> = {}): BlanksProviderState {
	return {
		id: "ad",
		reward: 25,
		cooldown_s: 300,
		daily_cap: 5,
		claims_today: 0,
		next_at: NOW_SECONDS - 10,
		resets_at: NOW_SECONDS + 40_000,
		...overrides
	};
}

const CLAIM_OK = { ok: true, balance: 50, reward: 25 } as const;

describe("toProvider", () => {
	it("copies the limits and rewards from the server state", () => {
		const provider = toProvider(state({ claims_today: 2 }), NOW_SECONDS);

		expect(provider).toMatchObject({
			id: "ad",
			reward: 25,
			cooldown: 300,
			dailyCap: 5,
			claimsToday: 2
		});
	});

	it("is available when the cooldown passed and the cap is not reached", () => {
		expect(toProvider(state(), NOW_SECONDS).available).toBe(true);
	});

	it("is available exactly at next_at", () => {
		expect(toProvider(state({ next_at: NOW_SECONDS }), NOW_SECONDS).available).toBe(true);
	});

	it("is unavailable during the cooldown and reports when it ends", () => {
		const provider = toProvider(state({ next_at: NOW_SECONDS + 60 }), NOW_SECONDS);

		expect(provider.available).toBe(false);
		expect(provider.nextAt).toBe(NOW_SECONDS + 60);
	});

	it("is unavailable once the daily cap is reached", () => {
		const provider = toProvider(state({ claims_today: 5 }), NOW_SECONDS);

		expect(provider.available).toBe(false);
		expect(provider.resetsAt).toBe(NOW_SECONDS + 40_000);
	});

	it("gives an unknown server id a generic provider that claims without proof", async () => {
		const claim = vi.fn().mockResolvedValue(CLAIM_OK);
		const provider = toProvider(state({ id: "mystery" }), NOW_SECONDS, { claim });

		expect(provider.id).toBe("mystery");
		expect(await provider.run()).toEqual(CLAIM_OK);
		expect(claim).toHaveBeenCalledWith("mystery", undefined);
	});

	it("builds the ad provider for the ad id", async () => {
		const showAd = vi.fn().mockResolvedValue("proof-1");
		const claim = vi.fn().mockResolvedValue(CLAIM_OK);

		await toProvider(state(), NOW_SECONDS, { claim, showAd }).run();

		expect(showAd).toHaveBeenCalledOnce();
		expect(claim).toHaveBeenCalledWith("ad", "proof-1");
	});
});

describe("adProvider", () => {
	it("returns cancelled and never claims while the default stub shows no ad", async () => {
		const claim = vi.fn();
		const provider = createAdProvider(state(), NOW_SECONDS, { claim });

		expect(await provider.run()).toEqual({ ok: false, reason: "cancelled" });
		expect(claim).not.toHaveBeenCalled();
	});

	it("returns cancelled when the ad is dismissed", async () => {
		const claim = vi.fn();
		const showAd = vi.fn().mockResolvedValue(null);

		const result = await createAdProvider(state(), NOW_SECONDS, { claim, showAd }).run();

		expect(result).toEqual({ ok: false, reason: "cancelled" });
		expect(claim).not.toHaveBeenCalled();
	});

	it("claims once with the proof the ad returns", async () => {
		const claim = vi.fn().mockResolvedValue(CLAIM_OK);
		const showAd = vi.fn().mockResolvedValue("proof-1");

		const result = await createAdProvider(state(), NOW_SECONDS, { claim, showAd }).run();

		expect(result).toEqual(CLAIM_OK);
		expect(claim).toHaveBeenCalledOnce();
		expect(claim).toHaveBeenCalledWith("ad", "proof-1");
	});

	it("passes a server refusal through", async () => {
		const refusal = { ok: false, reason: "unverified" } as const;
		const claim = vi.fn().mockResolvedValue(refusal);
		const showAd = vi.fn().mockResolvedValue("proof-1");

		expect(await createAdProvider(state(), NOW_SECONDS, { claim, showAd }).run()).toEqual(refusal);
	});

	it("never throws when the ad runner or the claim throws", async () => {
		const adFails = createAdProvider(state(), NOW_SECONDS, {
			claim: vi.fn(),
			showAd: vi.fn().mockRejectedValue(new Error("sdk"))
		});
		const claimFails = createAdProvider(state(), NOW_SECONDS, {
			claim: vi.fn().mockRejectedValue(new Error("boom")),
			showAd: vi.fn().mockResolvedValue("proof-1")
		});

		expect(await adFails.run()).toEqual({ ok: false, reason: "cancelled" });
		expect(await claimFails.run()).toEqual({ ok: false, reason: "network" });
	});
});
