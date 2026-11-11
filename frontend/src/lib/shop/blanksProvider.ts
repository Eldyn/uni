/**
 * @file blanksProvider.ts
 * @brief The client view of a Blanks provider built from the server's state.
 * The server decides what a claim pays and whether it is allowed; a provider
 * only gathers what its claim needs (an ad proof, a purchase receipt) and asks.
 */

import { storeShop } from "$lib/stores/shop.svelte";
import { createAdProvider } from "$lib/shop/providers/adProvider";
import { claimSafely, describeProvider } from "$lib/shop/providers/providerKit";
import type {
	BlanksProvider,
	BlanksProviderDeps,
	BlanksProviderFactory
} from "$lib/shop/providers/providerKit";
import type { BlanksProviderState } from "$lib/shop/shopBackend";

export type {
	BlanksFailure,
	BlanksProvider,
	BlanksProviderDeps,
	BlanksProviderFactory,
	BlanksRunResult
} from "$lib/shop/providers/providerKit";

/** The provider factories by server id. */
export const PROVIDER_FACTORIES: Readonly<Record<string, BlanksProviderFactory>> = {
	ad: createAdProvider
};

const defaultDeps: BlanksProviderDeps = {
	claim: (provider, proof) => storeShop.claimBlanks(provider, proof)
};

/**
 * @brief Builds the provider for a server entry; unknown ids get a generic one
 * that claims without proof, so a new server provider shows up at once.
 */
export function toProvider(
	state: BlanksProviderState,
	nowSeconds: number,
	deps: BlanksProviderDeps = defaultDeps
): BlanksProvider {
	const factory = PROVIDER_FACTORIES[state.id];
	if (factory !== undefined) return factory(state, nowSeconds, deps);
	return describeProvider(state, nowSeconds, state.id, () => claimSafely(deps, state.id));
}
