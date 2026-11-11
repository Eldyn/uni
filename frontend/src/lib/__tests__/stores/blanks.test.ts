// The Get Blanks sheet store: opening loads the server's providers, running a
// provider claims through the shop store, and an empty list is exposed so the
// UI can show its client-only stub tile.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { setBlanksAdRunner, storeBlanks } from "$lib/stores/blanks.svelte";
import { setShopBackend } from "$lib/stores/shop.svelte";
import { shopServer } from "$lib/stores/shopServer.svelte";
import type {
	BlanksClaimResult,
	BlanksProviderState,
	BlanksStatusResult
} from "$lib/shop/shopBackend";

const NOW_SECONDS = 1_760_000_000;

const AD_STATE: BlanksProviderState = {
	id: "ad",
	reward: 25,
	cooldown_s: 300,
	daily_cap: 5,
	claims_today: 0,
	next_at: NOW_SECONDS - 1,
	resets_at: NOW_SECONDS + 40_000
};

function statusOf(providers: BlanksProviderState[]): BlanksStatusResult {
	return { ok: true, providers, now: NOW_SECONDS };
}

function fakeBackend(
	blanksStatus: () => Promise<BlanksStatusResult>,
	claimBlanks: () => Promise<BlanksClaimResult> = async () => ({
		ok: true,
		balance: 25,
		reward: 25
	})
) {
	return {
		balance: 0,
		owned: new Set<string>(),
		buy: vi.fn(),
		blanksStatus: vi.fn(blanksStatus),
		claimBlanks: vi.fn(claimBlanks)
	};
}

describe("storeBlanks", () => {
	beforeEach(() => {
		storeBlanks.close();
	});

	afterEach(() => {
		setShopBackend(shopServer);
		setBlanksAdRunner(undefined);
	});

	it("starts closed and empty", () => {
		expect(storeBlanks.open).toBe(false);
		expect(storeBlanks.status).toBe("idle");
		expect(storeBlanks.providers).toEqual([]);
		expect(storeBlanks.isEmpty).toBe(false);
	});

	it("opens the sheet and loads the providers", async () => {
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		setShopBackend(backend);

		await storeBlanks.openSheet();

		expect(storeBlanks.open).toBe(true);
		expect(storeBlanks.status).toBe("ready");
		expect(storeBlanks.providers.map((provider) => provider.id)).toEqual(["ad"]);
		expect(storeBlanks.providers[0]?.available).toBe(true);
		expect(storeBlanks.isEmpty).toBe(false);
	});

	it("is loading while the status request is in flight", async () => {
		let release: (value: BlanksStatusResult) => void = () => undefined;
		setShopBackend(
			fakeBackend(
				() =>
					new Promise<BlanksStatusResult>((resolve) => {
						release = resolve;
					})
			)
		);

		const opening = storeBlanks.openSheet();
		expect(storeBlanks.status).toBe("loading");
		expect(storeBlanks.isEmpty).toBe(false);

		release(statusOf([]));
		await opening;
		expect(storeBlanks.status).toBe("ready");
	});

	it("reports an empty list so the UI can show the stub tile", async () => {
		const backend = fakeBackend(async () => statusOf([]));
		setShopBackend(backend);

		await storeBlanks.openSheet();

		expect(storeBlanks.open).toBe(true);
		expect(storeBlanks.providers).toEqual([]);
		expect(storeBlanks.isEmpty).toBe(true);
		expect(backend.claimBlanks).not.toHaveBeenCalled();
	});

	it("is not empty after a failed load", async () => {
		setShopBackend(fakeBackend(async () => ({ ok: false, code: "network" })));

		await storeBlanks.openSheet();

		expect(storeBlanks.status).toBe("error");
		expect(storeBlanks.isEmpty).toBe(false);
	});

	it("runs a provider, records the granted reward and reloads the counters", async () => {
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		setShopBackend(backend);
		setBlanksAdRunner(async () => "proof-1");
		await storeBlanks.openSheet();

		await storeBlanks.run("ad");

		expect(backend.claimBlanks).toHaveBeenCalledWith("ad", "proof-1");
		expect(storeBlanks.messages["ad"]).toEqual({ kind: "granted", reward: 25 });
		expect(backend.blanksStatus).toHaveBeenCalledTimes(2);
		expect(storeBlanks.running.has("ad")).toBe(false);
	});

	it("records a server refusal with its retry time", async () => {
		const backend = fakeBackend(
			async () => statusOf([AD_STATE]),
			async () => ({ ok: false, reason: "cooldown", retryAt: NOW_SECONDS + 60 })
		);
		setShopBackend(backend);
		setBlanksAdRunner(async () => "proof-1");
		await storeBlanks.openSheet();

		await storeBlanks.run("ad");

		expect(storeBlanks.messages["ad"]).toEqual({
			kind: "failure",
			reason: "cooldown",
			retryAt: NOW_SECONDS + 60
		});
	});

	it("records a cancelled ad and clears it when the next run starts", async () => {
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		setShopBackend(backend);
		setBlanksAdRunner(async () => null);
		await storeBlanks.openSheet();

		await storeBlanks.run("ad");

		expect(storeBlanks.messages["ad"]).toEqual({ kind: "failure", reason: "cancelled" });
		expect(backend.claimBlanks).not.toHaveBeenCalled();

		const nextRun = storeBlanks.run("ad");

		expect(storeBlanks.messages["ad"]).toBeUndefined();
		await nextRun;
	});

	it("ignores a second tap while the provider runs", async () => {
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		let finishAd: (proof: string | null) => void = () => undefined;
		const showAd = vi.fn(
			() =>
				new Promise<string | null>((resolve) => {
					finishAd = resolve;
				})
		);
		setShopBackend(backend);
		setBlanksAdRunner(showAd);
		await storeBlanks.openSheet();

		const first = storeBlanks.run("ad");
		expect(storeBlanks.running.has("ad")).toBe(true);
		await storeBlanks.run("ad");
		expect(showAd).toHaveBeenCalledTimes(1);

		finishAd("proof-1");
		await first;
		expect(backend.claimBlanks).toHaveBeenCalledTimes(1);
	});

	it("does not run a provider that is not available", async () => {
		const cooling = { ...AD_STATE, next_at: NOW_SECONDS + 100 };
		const backend = fakeBackend(async () => statusOf([cooling]));
		const showAd = vi.fn().mockResolvedValue("proof-1");
		setShopBackend(backend);
		setBlanksAdRunner(showAd);
		await storeBlanks.openSheet();

		await storeBlanks.run("ad");

		expect(showAd).not.toHaveBeenCalled();
	});

	it("ignores an unknown provider id", async () => {
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		setShopBackend(backend);
		await storeBlanks.openSheet();

		await storeBlanks.run("missing");

		expect(backend.claimBlanks).not.toHaveBeenCalled();
	});

	it("resets messages and providers on close", async () => {
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		setShopBackend(backend);
		setBlanksAdRunner(async () => "proof-1");
		await storeBlanks.openSheet();
		await storeBlanks.run("ad");

		storeBlanks.close();

		expect(storeBlanks.open).toBe(false);
		expect(storeBlanks.messages).toEqual({});
		expect(storeBlanks.providers).toEqual([]);
		expect(storeBlanks.status).toBe("idle");
	});

	it("follows the server clock for countdowns", async () => {
		const deviceSeconds = NOW_SECONDS - 90;
		vi.spyOn(Date, "now").mockReturnValue(deviceSeconds * 1000);
		setShopBackend(fakeBackend(async () => statusOf([AD_STATE])));

		await storeBlanks.openSheet();

		expect(storeBlanks.clockOffset).toBe(90);
		expect(storeBlanks.serverNow()).toBe(NOW_SECONDS);
		vi.restoreAllMocks();
	});

	it("keeps the device clock when the backend has no Blanks clock", async () => {
		setShopBackend(fakeBackend(async () => ({ ok: true, providers: [], now: 0 })));

		await storeBlanks.openSheet();

		expect(storeBlanks.clockOffset).toBe(0);
	});
});
