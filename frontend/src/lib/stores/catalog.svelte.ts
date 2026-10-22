/**
 * @file catalog.svelte.ts
 * @brief Lazy-loaded static server metadata (rule catalog).
 * Fetched once per session via the dedicated `metadata_request` action so
 * every consumer (browse filters, lobby settings) reads the same data instead
 * of each response re-attaching it.
 */

import { z } from "zod";
import type { SessionStore } from "$stores/sessionStore";
import { storeToast } from "./toast.svelte";
import { storeModTexts } from "./modTexts.svelte";
import { storeModGlossary } from "./modGlossary.svelte";
import { ClientAction, ws } from "./ws.svelte";

/**
 * @interface RuleDefinition
 * @brief Describes a single game rule as provided by the server.
 */
export interface RuleDefinition {
	/** Unique identifier used in active_mods (e.g. "seven_zero"). */
	id: string;
	/** Short human-readable name for UI display. */
	label: string;
	/** One-sentence explanation of the rule's effect. */
	description: string;
	/**
	 * True when the requester may enable this rule. Official rules are owned
	 * by every requester; others only when an owned item grants them. Older
	 * servers omit the field.
	 */
	owned?: boolean;
	/**
	 * The cheapest item that grants the rule, or null for an official rule.
	 * Absent on older servers.
	 */
	item?: string | null;
}

const RuleDefinitionSchema = z.looseObject({
	id: z.string(),
	label: z.string(),
	description: z.string()
});

/**
 * @class StoreCatalog
 * @brief Singleton store holding server-provided static metadata.
 */
class StoreCatalog implements SessionStore {
	/** Rule definitions supported by this server instance. */
	rules = $state<RuleDefinition[]>([]);

	#loadPromise: Promise<void> | null = null;

	/**
	 * @brief Loads the metadata once; concurrent callers share the same request.
	 * Failed loads clear the in-flight promise so a later call can retry.
	 */
	ensureLoaded(): Promise<void> {
		if (this.rules.length > 0) return Promise.resolve();
		if (this.#loadPromise) return this.#loadPromise;

		this.#loadPromise = this.#fetch().finally(() => {
			this.#loadPromise = null;
		});
		return this.#loadPromise;
	}

	/**
	 * @brief Drops the cached metadata, so the next `ensureLoaded` refetches it.
	 * Used after a purchase, since ownership is part of the rule metadata.
	 */
	invalidate(): void {
		this.rules = [];
		this.#loadPromise = null;
	}

	/** @brief Drops the cached metadata when the session ends. */
	reset(): void {
		this.invalidate();
	}

	async #fetch(): Promise<void> {
		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.MetadataRequest);
			if (!response.ok) {
				storeToast.error(response.message);
				return;
			}

			const parsed = z.array(RuleDefinitionSchema).safeParse(response.get("available_rules"));
			if (!parsed.success) {
				console.error("[catalog] Malformed metadata payload:", parsed.error.issues);
				return;
			}
			this.rules = parsed.data;
			const textListing = { mods: response.get("mods") };
			storeModTexts.ingestCatalog(textListing);
			storeModGlossary.ingestCatalog(textListing);
		} catch (error) {
			console.error("[catalog] Metadata fetch failed:", error);
		}
	}
}

export const storeCatalog = new StoreCatalog();
