/**
 * @file adProvider.ts
 * @brief The rewarded-ad Blanks provider.
 * The ad network is not wired yet, so the default runner shows nothing and the
 * run ends as cancelled without calling the server.
 */

import { claimSafely, describeProvider } from "$lib/shop/providers/providerKit";
import type {
	BlanksProvider,
	BlanksProviderDeps,
	BlanksRunResult
} from "$lib/shop/providers/providerKit";
import type { BlanksProviderState } from "$lib/shop/shopBackend";

export const AD_PROVIDER_ID = "ad";

/** INFO: stub until an ad network is chosen; no ad means no proof. */
const showNoAd = async (): Promise<string | null> => null;

/**
 * @brief Builds the ad provider. A run shows the ad and claims once with the
 * proof it returns; a dismissed or failed ad claims nothing.
 */
export function createAdProvider(
	state: BlanksProviderState,
	nowSeconds: number,
	deps: BlanksProviderDeps
): BlanksProvider {
	const showAd = deps.showAd ?? showNoAd;

	const run = async (): Promise<BlanksRunResult> => {
		let proof: string | null;
		try {
			proof = await showAd();
		} catch {
			return { ok: false, reason: "cancelled" };
		}
		if (proof === null) return { ok: false, reason: "cancelled" };
		return claimSafely(deps, state.id, proof);
	};

	return describeProvider(state, nowSeconds, AD_PROVIDER_ID, run);
}
