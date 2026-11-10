/**
 * @file providerKit.ts
 * @brief Types and helpers every Blanks provider shares.
 * Kept apart from `blanksProvider.ts` so provider files import it without a
 * cycle through the factory table.
 */

import type {
	BlanksClaimFailure,
	BlanksClaimResult,
	BlanksProviderState
} from "$lib/shop/shopBackend";

/** Why a run granted nothing. `cancelled` means the player backed out. */
export type BlanksFailure = BlanksClaimFailure | "cancelled";

/** A finished run: the new balance and reward, or why nothing was granted. */
export type BlanksRunResult =
	| { ok: true; balance: number; reward: number }
	| { ok: false; reason: BlanksFailure; retryAt?: number };

/** What a provider needs from the outside world. */
export interface BlanksProviderDeps {
	/** Asks the server to grant the reward. */
	claim: (provider: string, proof?: string) => Promise<BlanksClaimResult>;
	/** Shows an ad and resolves its proof, or null when none was earned. */
	showAd?: () => Promise<string | null>;
}

/** One way to earn Blanks, ready to show as a tile and to run. */
export interface BlanksProvider {
	readonly id: string;
	/** Fallback display name; the UI maps known ids to translated text. */
	readonly label: string;
	readonly reward: number;
	/** Seconds between two claims. */
	readonly cooldown: number;
	readonly dailyCap: number;
	readonly claimsToday: number;
	/** Unix seconds when the next claim is allowed. */
	readonly nextAt: number;
	/** Unix seconds when the daily count resets. */
	readonly resetsAt: number;
	/** True when a claim would be allowed now. */
	readonly available: boolean;
	/** Earns the reward. Resolves with the outcome and never throws. */
	run(): Promise<BlanksRunResult>;
}

/** Builds a provider from the server's state for one provider id. */
export type BlanksProviderFactory = (
	state: BlanksProviderState,
	nowSeconds: number,
	deps: BlanksProviderDeps
) => BlanksProvider;

/** Whether a claim would pass the server's cooldown and daily cap checks. */
export function isClaimable(state: BlanksProviderState, nowSeconds: number): boolean {
	return nowSeconds >= state.next_at && state.claims_today < state.daily_cap;
}

/** Copies the server's counters into the provider shape, with a `run`. */
export function describeProvider(
	state: BlanksProviderState,
	nowSeconds: number,
	label: string,
	run: () => Promise<BlanksRunResult>
): BlanksProvider {
	return {
		id: state.id,
		label,
		reward: state.reward,
		cooldown: state.cooldown_s,
		dailyCap: state.daily_cap,
		claimsToday: state.claims_today,
		nextAt: state.next_at,
		resetsAt: state.resets_at,
		available: isClaimable(state, nowSeconds),
		run
	};
}

/** Claims without proof and never throws. */
export async function claimSafely(
	deps: BlanksProviderDeps,
	provider: string,
	proof?: string
): Promise<BlanksRunResult> {
	try {
		return await deps.claim(provider, proof);
	} catch {
		return { ok: false, reason: "network" };
	}
}
