// The Get Blanks sheet: one modal that lists the server's Blanks providers as
// tiles, counts every wait down, and shows a client-only stub tile when the
// server lists none. The balance only ever comes from the server.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import { tick } from "svelte";
import GetBlanksSheet from "$components/shop/GetBlanksSheet.svelte";
import sheetSource from "../../components/shop/GetBlanksSheet.svelte?raw";
import tileSource from "../../components/shop/BlanksProviderTile.svelte?raw";
import { setBlanksAdRunner, storeBlanks } from "$lib/stores/blanks.svelte";
import { setShopBackend, storeShop } from "$lib/stores/shop.svelte";
import { shopServer } from "$lib/stores/shopServer.svelte";
import type {
	BlanksClaimResult,
	BlanksProviderState,
	BlanksStatusResult
} from "$lib/shop/shopBackend";

const NOW_SECONDS = 1_760_000_000;
const SERVER_BALANCE = 140;

const AD_STATE: BlanksProviderState = {
	id: "ad",
	reward: 25,
	cooldown_s: 300,
	daily_cap: 5,
	claims_today: 1,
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
		balance: SERVER_BALANCE + 25,
		reward: 25
	})
) {
	return {
		balance: SERVER_BALANCE,
		owned: new Set<string>(),
		buy: vi.fn(),
		blanksStatus: vi.fn(blanksStatus),
		claimBlanks: vi.fn(claimBlanks)
	};
}

async function openWith(backend: ReturnType<typeof fakeBackend>) {
	setShopBackend(backend);
	await storeBlanks.openSheet();
	const result = render(GetBlanksSheet);
	await tick();
	return result;
}

function tileFor(id: string): HTMLElement {
	const tile = document.querySelector<HTMLElement>(`[data-blanks-provider="${id}"]`);
	if (tile === null) throw new Error(`no tile for ${id}`);
	return tile;
}

describe("GetBlanksSheet", () => {
	beforeEach(() => {
		vi.useFakeTimers({ now: NOW_SECONDS * 1000, toFake: ["setInterval", "clearInterval", "Date"] });
		storeBlanks.close();
	});

	afterEach(() => {
		cleanup();
		storeBlanks.close();
		setShopBackend(shopServer);
		setBlanksAdRunner(undefined);
		vi.useRealTimers();
	});

	it("is a titled dialog in its own overlay", async () => {
		await openWith(fakeBackend(async () => statusOf([AD_STATE])));

		const dialog = screen.getByRole("dialog", { name: "Get Blanks" });
		expect(dialog).toHaveClass("get-blanks-panel");
		expect(dialog.closest(".modal-overlay")).toHaveClass("get-blanks-overlay");
	});

	it("shows a loading line while the offers load", async () => {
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
		render(GetBlanksSheet);
		await tick();

		expect(screen.getByText("Loading offers...")).toBeInTheDocument();

		release(statusOf([AD_STATE]));
		await opening;
		await tick();
		expect(screen.queryByText("Loading offers...")).not.toBeInTheDocument();
		expect(tileFor("ad")).toBeInTheDocument();
	});

	it("draws a disabled client-only stub tile when the server lists no provider", async () => {
		const backend = fakeBackend(async () => statusOf([]));
		await openWith(backend);

		const stub = tileFor("stub");
		expect(within(stub).getByText("Watch an ad")).toBeInTheDocument();
		expect(within(stub).getByText("Coming soon")).toBeInTheDocument();
		expect(within(stub).queryByText(/Earn/)).not.toBeInTheDocument();
		expect(within(stub).queryByText(/today/)).not.toBeInTheDocument();
		expect(stub.textContent).not.toMatch(/[–-]/);
		const action = within(stub).getByRole("button");
		expect(action).toBeDisabled();

		action.removeAttribute("disabled");
		await fireEvent.click(action);
		await tick();

		expect(backend.claimBlanks).not.toHaveBeenCalled();
		expect(backend.blanksStatus).toHaveBeenCalledTimes(1);
		expect(storeBlanks.running.size).toBe(0);
		expect(
			screen.getByText("No offers right now. Win matches to earn Blanks.")
		).toBeInTheDocument();
	});

	it("offers a retry when the offers fail to load", async () => {
		const backend = fakeBackend(async () => ({ ok: false, code: "network" }));
		await openWith(backend);

		expect(screen.getByText("Could not load the offers.")).toBeInTheDocument();
		expect(document.querySelector('[data-blanks-provider="stub"]')).toBeNull();

		await fireEvent.click(screen.getByRole("button", { name: "Try again" }));

		expect(backend.blanksStatus).toHaveBeenCalledTimes(2);
	});

	it("draws one tile per provider with its reward and today's count", async () => {
		const daily: BlanksProviderState = { ...AD_STATE, id: "daily", reward: 10, claims_today: 0 };
		await openWith(fakeBackend(async () => statusOf([AD_STATE, daily])));

		const adTile = tileFor("ad");
		expect(within(adTile).getByText("Watch an ad")).toBeInTheDocument();
		expect(within(adTile).getByText(/Earn 25/)).toBeInTheDocument();
		expect(within(adTile).getByText("1/5 today")).toBeInTheDocument();
		expect(within(adTile).getByRole("button")).toBeEnabled();
		expect(adTile.querySelector('.blank-icon[role="img"]')).toHaveAttribute("aria-label", "Blank");

		expect(within(tileFor("daily")).getByText("0/5 today")).toBeInTheDocument();
	});

	it("disables a cooling provider and counts its wait down every second", async () => {
		const cooling = { ...AD_STATE, next_at: NOW_SECONDS + 65 };
		await openWith(fakeBackend(async () => statusOf([cooling])));

		const tile = tileFor("ad");
		expect(within(tile).getByRole("button")).toBeDisabled();
		expect(within(tile).getByText("Ready in 1:05")).toBeInTheDocument();

		vi.advanceTimersByTime(1000);
		await tick();

		expect(within(tile).getByText("Ready in 1:04")).toBeInTheDocument();
	});

	it("reloads the counters when a wait ends", async () => {
		const cooling = { ...AD_STATE, next_at: NOW_SECONDS + 2 };
		const backend = fakeBackend(async () => statusOf([cooling]));
		await openWith(backend);

		vi.advanceTimersByTime(2000);
		await tick();

		expect(backend.blanksStatus).toHaveBeenCalledTimes(2);
	});

	it("shows the daily cap reset countdown when the cap is used up", async () => {
		const capped = { ...AD_STATE, claims_today: 5, next_at: NOW_SECONDS - 1 };
		capped.resets_at = NOW_SECONDS + 3 * 3600 + 5;
		await openWith(fakeBackend(async () => statusOf([capped])));

		const tile = tileFor("ad");
		expect(within(tile).getByRole("button")).toBeDisabled();
		expect(within(tile).getByText("Daily limit reached. Resets in 3:00:05")).toBeInTheDocument();
	});

	it("shows the run as busy, then the granted line, leaving the balance to the server", async () => {
		let finishAd: (proof: string | null) => void = () => undefined;
		setBlanksAdRunner(
			() =>
				new Promise<string | null>((resolve) => {
					finishAd = resolve;
				})
		);
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		await openWith(backend);
		const tile = tileFor("ad");

		await fireEvent.click(within(tile).getByRole("button"));
		await tick();

		expect(within(tile).getByRole("button")).toHaveAttribute("aria-busy", "true");
		expect(within(tile).getByRole("button")).toBeDisabled();
		expect(within(tile).getByText("Please wait...")).toBeInTheDocument();

		finishAd("proof-1");
		await vi.waitFor(() =>
			expect(within(tile).getByRole("status")).toHaveTextContent("You got 25 Blanks!")
		);
		expect(backend.claimBlanks).toHaveBeenCalledWith("ad", "proof-1");
		expect(storeShop.balance).toBe(SERVER_BALANCE);
	});

	it("shows a refused claim as status text on the tile", async () => {
		setBlanksAdRunner(async () => "proof-1");
		await openWith(
			fakeBackend(
				async () => statusOf([AD_STATE]),
				async () => ({ ok: false, reason: "unverified" })
			)
		);
		const tile = tileFor("ad");

		await fireEvent.click(within(tile).getByRole("button"));

		await vi.waitFor(() =>
			expect(within(tile).getByRole("status")).toHaveTextContent("The ad could not be verified.")
		);
	});

	it("says no ad is available when the run is cancelled, until the next run", async () => {
		setBlanksAdRunner(async () => null);
		const backend = fakeBackend(async () => statusOf([AD_STATE]));
		await openWith(backend);
		const tile = tileFor("ad");

		await fireEvent.click(within(tile).getByRole("button"));

		await vi.waitFor(() =>
			expect(within(tile).getByRole("status")).toHaveTextContent("No ad available right now.")
		);
		expect(backend.claimBlanks).not.toHaveBeenCalled();

		setBlanksAdRunner(() => new Promise<string | null>(() => undefined));
		await storeBlanks.load();
		await tick();
		await fireEvent.click(within(tile).getByRole("button"));
		await tick();

		expect(within(tile).getByRole("status").textContent?.trim()).toBe("");
	});

	it("keeps every line of a tile inside its bordered container", async () => {
		await openWith(fakeBackend(async () => statusOf([AD_STATE])));

		const tile = tileFor("ad");
		expect(tile).toHaveClass("pixel-bordered");
		for (const selector of [
			".blanks-tile-action",
			".blanks-tile-today",
			".blanks-tile-wait",
			".blanks-tile-status"
		]) {
			expect(tile.querySelector(selector), selector).not.toBeNull();
		}
	});

	it("closes on the close button", async () => {
		await openWith(fakeBackend(async () => statusOf([AD_STATE])));

		await fireEvent.click(screen.getByRole("button", { name: "Close" }));

		expect(storeBlanks.open).toBe(false);
	});

	it("closes on Escape", async () => {
		await openWith(fakeBackend(async () => statusOf([AD_STATE])));

		await fireEvent.keyDown(document, { key: "Escape" });

		expect(storeBlanks.open).toBe(false);
	});
});

describe("GetBlanksSheet CSS", () => {
	const sources = [sheetSource, tileSource];

	it("keeps dvh and env() out of calc(), min() and max()", () => {
		for (const source of sources) {
			expect(source).not.toMatch(/(calc|min|max)\([^;]*(dvh|env\()/);
		}
	});

	it("turns into a bottom sheet on the bottom-bar layout", () => {
		const bottomBar = sheetSource.match(
			/@media \(max-width: 767px\) and \(min-height: 600px\)\s*\{([\s\S]*?)\n\t\}/
		);
		expect(bottomBar?.[1]).toMatch(/get-blanks-overlay[\s\S]*align-items:\s*flex-end/);
	});

	it("pads the bottom sheet for the safe area with a standalone env()", () => {
		const bottomBar = sheetSource.match(
			/@media \(max-width: 767px\) and \(min-height: 600px\)\s*\{([\s\S]*?)\n\t\}/
		);
		expect(bottomBar?.[1]).toMatch(/padding-bottom:\s*env\(safe-area-inset-bottom\);/);
	});

	it("slides up only when the player allows motion", () => {
		const motionBlocks = /@media[^{]*\(prefers-reduced-motion: no-preference\)\s*\{[\s\S]*?\n\t\}/g;
		expect(sheetSource.match(motionBlocks)?.join("\n")).toMatch(/animation:/);
		const outsideMotion = sheetSource.replace(motionBlocks, "");
		expect(outsideMotion).not.toMatch(/animation:/);
	});
});
