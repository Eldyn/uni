/**
 * @file blanks.svelte.ts
 * @brief State of the Get Blanks sheet.
 * Loads the providers the server enables, runs one on a tap and keeps the
 * outcome per provider. `isEmpty` tells the UI the server listed none, so it can
 * draw its client-only "Coming soon" stub; the stub never reaches the server.
 */

import { storeShop } from "$lib/stores/shop.svelte";
import { toProvider } from "$lib/shop/blanksProvider";
import type { BlanksFailure, BlanksProvider, BlanksProviderDeps } from "$lib/shop/blanksProvider";

/** Lifecycle of the provider list: nothing fetched, in flight, loaded, failed. */
export type BlanksStatus = "idle" | "loading" | "ready" | "error";

/** What the last run of a provider left to tell the player. */
export type BlanksMessage =
	| { kind: "granted"; reward: number }
	| { kind: "failure"; reason: BlanksFailure; retryAt?: number };

/** The ad runner providers use; undefined keeps the provider's own stub. */
let showAd: BlanksProviderDeps["showAd"];

/** Plugs in the ad network's runner, or restores the stub with `undefined`. */
export function setBlanksAdRunner(runner: BlanksProviderDeps["showAd"]): void {
	showAd = runner;
}

let open = $state(false);
let status = $state<BlanksStatus>("idle");
let providers = $state<readonly BlanksProvider[]>([]);
let running = $state<ReadonlySet<string>>(new Set());
let messages = $state<Readonly<Record<string, BlanksMessage>>>({});
let clockOffset = $state(0);

const MS_PER_SECOND = 1000;

/** Bumped by `close` so a load that finishes after it is dropped. */
let generation = 0;

async function load(): Promise<void> {
	const loadGeneration = generation;
	status = "loading";
	const result = await storeShop.blanksStatus();
	if (loadGeneration !== generation) return;

	if (!result.ok) {
		status = "error";
		return;
	}
	const deps: BlanksProviderDeps = {
		claim: (provider, proof) => storeShop.claimBlanks(provider, proof),
		showAd
	};
	// INFO: a backend without Blanks answers now 0; keep the device clock then.
	clockOffset = result.now > 0 ? result.now - Date.now() / MS_PER_SECOND : 0;
	providers = result.providers.map((state) => toProvider(state, result.now, deps));
	status = "ready";
}

function setRunning(id: string, isRunning: boolean): void {
	const next = new Set(running);
	if (isRunning) next.add(id);
	else next.delete(id);
	running = next;
}

function recordMessage(id: string, message: BlanksMessage | undefined): void {
	const { [id]: _previous, ...others } = messages;
	messages = message === undefined ? others : { ...others, [id]: message };
}

export const storeBlanks = {
	get open(): boolean {
		return open;
	},
	get status(): BlanksStatus {
		return status;
	},
	get providers(): readonly BlanksProvider[] {
		return providers;
	},
	/** True when the server answered with no provider: show the stub tile. */
	get isEmpty(): boolean {
		return status === "ready" && providers.length === 0;
	},
	get running(): ReadonlySet<string> {
		return running;
	},
	get messages(): Readonly<Record<string, BlanksMessage>> {
		return messages;
	},
	/** Seconds the server clock runs ahead of this device, from the last load. */
	get clockOffset(): number {
		return clockOffset;
	},
	/** The server's time now in Unix seconds, for countdowns. */
	serverNow(): number {
		return Date.now() / MS_PER_SECOND + clockOffset;
	},

	/** Opens the sheet and loads the providers. */
	async openSheet(): Promise<void> {
		open = true;
		await load();
	},

	/** Closes the sheet and forgets providers and messages. */
	close(): void {
		generation += 1;
		open = false;
		status = "idle";
		providers = [];
		running = new Set();
		messages = {};
	},

	load,

	/**
	 * @brief Runs one provider. A second tap while it runs, an unknown id and an
	 * unavailable provider are ignored. A cancelled run leaves no message.
	 */
	async run(id: string): Promise<void> {
		if (running.has(id)) return;
		const provider = providers.find((entry) => entry.id === id);
		if (provider === undefined || !provider.available) return;

		setRunning(id, true);
		recordMessage(id, undefined);
		try {
			const result = await provider.run();
			if (result.ok) {
				recordMessage(id, { kind: "granted", reward: result.reward });
			} else if (result.reason !== "cancelled") {
				recordMessage(id, {
					kind: "failure",
					reason: result.reason,
					...(result.retryAt === undefined ? {} : { retryAt: result.retryAt })
				});
			}
			if (open) await load();
		} finally {
			setRunning(id, false);
		}
	}
};
