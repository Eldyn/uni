/**
 * @file modGlossary.svelte.ts
 * @brief The reactive face of the mod glossary listing.
 *
 * `revision` changes when a match installs a new `defs` listing or clears it.
 * A reader of `entry` tracks that revision, the mod text revision, the active
 * locale and the card-defs cache generation, so a tooltip renders again after a
 * locale change, after the texts arrive, and after a `defs` table with a new
 * cache key installs. The cache generation moves only on a cache-key change,
 * not on every `digest` change, so reinstalling the same table content does not
 * re-render the entry. An automatic card entry additionally reads the card-defs
 * table for the member words that fill its per-kind placeholders; the texts
 * store and the card-defs store are installed together, so the listing and the
 * table swap in one step.
 */

import { ModGlossary } from "$lib/glossary/modGlossary";
import { kindParams, textOrNull } from "$lib/glossary/kindText";
import { storeCardDefs } from "$stores/cardDefs.svelte";
import { storeModTexts } from "./modTexts.svelte";

const CARD_LABEL_SUFFIX = ".label";
const CARD_DESCRIPTION_SUFFIX = ".description";

export interface ResolvedModGlossaryEntry {
	id: string;
	title: string;
	description: string;
}

class StoreModGlossary {
	revision = $state(0);

	#registry = new ModGlossary();

	#catalog: unknown = undefined;
	#inMatch = false;

	#install(payload: unknown): void {
		const mods =
			typeof payload === "object" && payload !== null
				? (payload as { mods?: unknown }).mods
				: undefined;
		this.#registry.ingestMods(mods);
		this.revision += 1;
	}

	/** Installs the listing of the lobby `metadata` response, unless a match runs. */
	ingestCatalog(payload: unknown): void {
		this.#catalog = payload;
		if (!this.#inMatch) this.#install(payload);
	}

	ingestDefs(payload: unknown): void {
		this.#inMatch = true;
		this.#install(payload);
	}

	/** Ends the match listing. The catalog listing returns, when the lobby loaded one. */
	clear(): void {
		this.#inMatch = false;
		if (this.#catalog !== undefined) {
			this.#install(this.#catalog);
			return;
		}
		this.#registry.clear();
		this.revision += 1;
	}

	/** True when a mod lists the id. The texts may still load. */
	has(id: string): boolean {
		void this.revision;
		return this.#registry.get(id) !== undefined;
	}

	/** The entry with its texts; null for an unknown id or while texts load. */
	entry(id: string): ResolvedModGlossaryEntry | null {
		void this.revision;
		void storeCardDefs.cacheGeneration;
		const entry = this.#registry.get(id);
		if (entry === undefined) return null;
		/* INFO: an automatic card entry holds the per-kind keys of its kind
		 *       template, so the slot placeholders (`{color}`, `{value}`) must
		 *       be filled from the members the card was dealt. An explicit
		 *       entry names its own keys and takes no placeholders. */
		const cardEntry = entry.source === "card";
		const kind = cardEntry ? storeCardDefs.lookupByStringId(id) : undefined;
		const params = kindParams(kind);
		const resolveField = (field: string, declared: string): string | null => {
			const key = this.#registry.keyOrNull(entry, field, declared);
			if (key === null) return declared;
			const text = storeModTexts.resolve(key, params);
			/* INFO: a per-kind key with no kind template, or with one whose
			 *       slot_members miss a slot, keeps a placeholder. Fall back to
			 *       the colour-free per-card key, which stays for one release,
			 *       rather than show `{color}`. */
			if (cardEntry && text !== null && text.includes("{")) {
				const suffix = field === "label_key" ? CARD_LABEL_SUFFIX : CARD_DESCRIPTION_SUFFIX;
				return textOrNull(`${id}${suffix}`, {});
			}
			return text;
		};
		const title = resolveField("label_key", entry.labelKey);
		const description = resolveField("description_key", entry.descriptionKey);
		if (title === null || description === null) return null;
		return { id, title, description };
	}

	/** Used by tests. */
	reset(): void {
		this.#catalog = undefined;
		this.clear();
	}
}

export const storeModGlossary = new StoreModGlossary();
