// The Blanks endpoints of the server-backed shop store: GET /economy/blanks
// lists the enabled providers and POST /economy/blanks/claim grants a reward.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { ShopServer } from "$stores/shopServer.svelte";

globalThis.fetch = vi.fn();

const AD_STATE = {
	id: "ad",
	reward: 25,
	cooldown_s: 300,
	daily_cap: 5,
	claims_today: 1,
	next_at: 1_760_000_300,
	resets_at: 1_760_050_000
};

const ME_BODY = { balance: 75, owned: [], ledger: [] };

function jsonResponse(body: unknown, status = 200): Response {
	return new Response(JSON.stringify(body), { status });
}

function sentClaim(call: number): { provider: string; request_id: string; proof?: string } {
	const init = vi.mocked(fetch).mock.calls[call]?.[1] as RequestInit | undefined;
	return JSON.parse(String(init?.body)) as {
		provider: string;
		request_id: string;
		proof?: string;
	};
}

/** The claim calls only, skipping the `/economy/me` refresh. */
function claimCalls(): unknown[][] {
	return vi.mocked(fetch).mock.calls.filter(([url]) => url === "/economy/blanks/claim");
}

describe("ShopServer blanks", () => {
	let store: ShopServer;

	beforeEach(() => {
		vi.resetAllMocks();
		store = new ShopServer();
	});

	describe("blanksStatus", () => {
		it("returns the providers and the server clock from a good body", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(
				jsonResponse({ providers: [AD_STATE], now: 1_760_000_000 })
			);

			const result = await store.blanksStatus();

			expect(fetch).toHaveBeenCalledWith("/economy/blanks", {
				credentials: "include",
				headers: { "Content-Type": "application/json" }
			});
			expect(result).toEqual({ ok: true, providers: [AD_STATE], now: 1_760_000_000 });
		});

		it("returns an empty list when the server enables no provider", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ providers: [], now: 5 }));

			expect(await store.blanksStatus()).toEqual({ ok: true, providers: [], now: 5 });
		});

		it.each([
			["a missing providers array", { now: 1 }],
			["a provider without a reward", { providers: [{ id: "ad" }], now: 1 }],
			["a text clock", { providers: [], now: "noon" }]
		])("reports network for %s", async (_label, body) => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse(body));

			expect(await store.blanksStatus()).toEqual({ ok: false, code: "network" });
		});

		it("reports the server error code on a rejection", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ error: "guest" }, 403));

			expect(await store.blanksStatus()).toEqual({ ok: false, code: "guest" });
		});

		it("reports network when the request throws", async () => {
			vi.mocked(fetch).mockRejectedValueOnce(new Error("offline"));

			expect(await store.blanksStatus()).toEqual({ ok: false, code: "network" });
		});

		it("sets needsLogin on a 401", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 401 }));

			const result = await store.blanksStatus();

			expect(result.ok).toBe(false);
			expect(store.needsLogin).toBe(true);
		});
	});

	describe("claimBlanks", () => {
		it("posts the claim, adopts the server balance and refreshes the account", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ balance: 75, reward: 25, provider: "ad" }))
				.mockResolvedValueOnce(jsonResponse(ME_BODY));

			const result = await store.claimBlanks("ad", "proof-1");

			expect(result).toEqual({ ok: true, balance: 75, reward: 25 });
			expect(store.balance).toBe(75);
			expect(claimCalls()).toHaveLength(1);
			expect(vi.mocked(fetch).mock.calls[0]?.[0]).toBe("/economy/blanks/claim");
			expect(vi.mocked(fetch).mock.calls[0]?.[1]).toMatchObject({
				method: "POST",
				credentials: "include"
			});
			expect(sentClaim(0)).toEqual({
				provider: "ad",
				request_id: expect.any(String),
				proof: "proof-1"
			});
			expect(vi.mocked(fetch).mock.calls[1]?.[0]).toBe("/economy/me");
		});

		it("omits the proof when none is given", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ balance: 25, reward: 25, provider: "ad" }))
				.mockResolvedValueOnce(jsonResponse(ME_BODY));

			await store.claimBlanks("ad");

			expect(sentClaim(0).proof).toBeUndefined();
		});

		it("keeps the balance and reports network for a malformed 200 body", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse({ balance: "lots" }));

			const result = await store.claimBlanks("ad");

			expect(result).toEqual({ ok: false, reason: "network" });
			expect(store.balance).toBe(0);
			expect(fetch).toHaveBeenCalledTimes(1);
		});

		it("reuses the request id after a network failure", async () => {
			vi.mocked(fetch)
				.mockRejectedValueOnce(new Error("offline"))
				.mockResolvedValueOnce(jsonResponse({ balance: 25, reward: 25, provider: "ad" }))
				.mockResolvedValueOnce(jsonResponse(ME_BODY));

			const first = await store.claimBlanks("ad");
			await store.claimBlanks("ad");

			expect(first).toEqual({ ok: false, reason: "network" });
			expect(sentClaim(1).request_id).toBe(sentClaim(0).request_id);
		});

		it("uses a fresh request id after a success", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ balance: 25, reward: 25, provider: "ad" }))
				.mockResolvedValueOnce(jsonResponse(ME_BODY))
				.mockResolvedValueOnce(jsonResponse({ balance: 50, reward: 25, provider: "ad" }))
				.mockResolvedValueOnce(jsonResponse(ME_BODY));

			await store.claimBlanks("ad");
			await store.claimBlanks("ad");

			const [first, second] = claimCalls();
			const firstId = (
				JSON.parse(String((first?.[1] as RequestInit).body)) as { request_id: string }
			).request_id;
			const secondId = (
				JSON.parse(String((second?.[1] as RequestInit).body)) as { request_id: string }
			).request_id;
			expect(secondId).not.toBe(firstId);
		});

		it("uses a fresh request id after a definite refusal", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ error: "unverified" }, 403))
				.mockResolvedValueOnce(jsonResponse({ error: "unverified" }, 403));

			await store.claimBlanks("ad");
			await store.claimBlanks("ad");

			expect(sentClaim(1).request_id).not.toBe(sentClaim(0).request_id);
		});

		it("keeps request ids apart per provider", async () => {
			vi.mocked(fetch)
				.mockRejectedValueOnce(new Error("offline"))
				.mockRejectedValueOnce(new Error("offline"));

			await store.claimBlanks("ad");
			await store.claimBlanks("other");

			expect(sentClaim(1).request_id).not.toBe(sentClaim(0).request_id);
		});

		it("shares one request between two claims for the same provider in flight", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ balance: 25, reward: 25, provider: "ad" }))
				.mockResolvedValueOnce(jsonResponse(ME_BODY));

			const [first, second] = await Promise.all([store.claimBlanks("ad"), store.claimBlanks("ad")]);

			expect(first).toEqual(second);
			expect(claimCalls()).toHaveLength(1);
		});

		it.each([
			[403, { error: "guest" }, "guest"],
			[403, { error: "provider_disabled" }, "provider_disabled"],
			[403, { error: "unverified" }, "unverified"],
			[404, { error: "unknown_provider" }, "unknown_provider"]
		])("maps %i %j to %s", async (status, body, reason) => {
			vi.mocked(fetch).mockResolvedValueOnce(jsonResponse(body, status));

			const result = await store.claimBlanks("ad");

			expect(result).toEqual({ ok: false, reason });
			expect(store.balance).toBe(0);
			expect(fetch).toHaveBeenCalledTimes(1);
		});

		it("maps a cooldown 429 to its retry time", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(
				jsonResponse({ error: "cooldown", retry_at: 1_760_000_300 }, 429)
			);

			expect(await store.claimBlanks("ad")).toEqual({
				ok: false,
				reason: "cooldown",
				retryAt: 1_760_000_300
			});
			expect(store.balance).toBe(0);
		});

		it("maps a daily cap 429 to the reset time", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(
				jsonResponse({ error: "daily_cap", resets_at: 1_760_050_000 }, 429)
			);

			expect(await store.claimBlanks("ad")).toEqual({
				ok: false,
				reason: "daily_cap",
				retryAt: 1_760_050_000
			});
		});

		it("clears the request id after a 429", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(jsonResponse({ error: "cooldown", retry_at: 9 }, 429))
				.mockResolvedValueOnce(jsonResponse({ error: "cooldown", retry_at: 9 }, 429));

			await store.claimBlanks("ad");
			await store.claimBlanks("ad");

			expect(sentClaim(1).request_id).not.toBe(sentClaim(0).request_id);
		});

		it("reports network for an unrecognised rejection and keeps the request id", async () => {
			vi.mocked(fetch)
				.mockResolvedValueOnce(new Response(null, { status: 500 }))
				.mockResolvedValueOnce(new Response(null, { status: 500 }));

			const result = await store.claimBlanks("ad");
			await store.claimBlanks("ad");

			expect(result).toEqual({ ok: false, reason: "network" });
			expect(sentClaim(1).request_id).toBe(sentClaim(0).request_id);
		});

		it("sets needsLogin on a 401 and keeps the balance", async () => {
			vi.mocked(fetch).mockResolvedValueOnce(new Response(null, { status: 401 }));

			const result = await store.claimBlanks("ad");

			expect(result).toEqual({ ok: false, reason: "network" });
			expect(store.needsLogin).toBe(true);
			expect(store.balance).toBe(0);
		});

		it("drops pending request ids on reset", async () => {
			vi.mocked(fetch)
				.mockRejectedValueOnce(new Error("offline"))
				.mockRejectedValueOnce(new Error("offline"));

			await store.claimBlanks("ad");
			store.reset();
			await store.claimBlanks("ad");

			expect(sentClaim(1).request_id).not.toBe(sentClaim(0).request_id);
		});
	});
});
