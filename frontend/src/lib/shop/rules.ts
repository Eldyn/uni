import { z } from "zod";
import catalogueJson from "virtual:rule-catalogue";
import { RARITIES } from "$lib/avatar/types";
import {
	GATING_ON_STARTER_MESSAGE,
	minClientSchema,
	requiresSchema
} from "$lib/avatar/catalogueSchema";

/** A namespaced id is `<namespace>:<name>`; both parts must be non-empty. */
const NAMESPACED_ID = /^[^:]+:.+$/;

export const RuleSetItemSchema = z
	.object({
		id: z.string().regex(NAMESPACED_ID, "id must be namespaced, e.g. uni:rules_party"),
		name: z.string(),
		mods: z.array(z.string()).min(1, "mods must not be empty"),
		requires_mods: z.array(z.string()).default([]),
		rarity: z.enum(RARITIES),
		price: z.number().int().nonnegative(),
		starter: z.boolean().default(false),
		hidden: z.boolean().default(false),
		unlisted: z.boolean().default(false),
		available_from: z.number().int().optional(),
		available_until: z.number().int().optional(),
		min_client: minClientSchema.optional(),
		requires: requiresSchema.optional(),
		order: z.number().int()
	})
	.refine(
		(item) => !item.starter || (item.min_client === undefined && item.requires === undefined),
		{
			message: GATING_ON_STARTER_MESSAGE,
			path: ["starter"]
		}
	);

export type RuleSetItem = z.infer<typeof RuleSetItemSchema>;

const baseRuleCatalogueSchema = z.object({
	official: z.array(z.string()),
	items: z.array(RuleSetItemSchema)
});

export type RuleCatalogue = z.infer<typeof baseRuleCatalogueSchema>;

export const RuleCatalogueSchema = baseRuleCatalogueSchema.superRefine((catalogue, ctx) => {
	const seenIds = new Set<string>();
	catalogue.items.forEach((item, index) => {
		if (seenIds.has(item.id)) {
			ctx.addIssue({
				code: "custom",
				message: `duplicate rule-set id "${item.id}"`,
				path: ["items", index, "id"]
			});
		}
		seenIds.add(item.id);
	});
});

/** Parse raw JSON into a validated rule catalogue; throws `ZodError`. */
export function parseRuleCatalogue(raw: unknown): RuleCatalogue {
	return RuleCatalogueSchema.parse(raw);
}

let cache: RuleCatalogue | undefined;

/** Parse the bundled rule catalogue once and cache it. */
export function getRuleCatalogue(): RuleCatalogue {
	if (!cache) cache = parseRuleCatalogue(catalogueJson);
	return cache;
}

/** Replace the cached rule catalogue with an already validated one. */
export function installRuleCatalogue(catalogue: RuleCatalogue): void {
	cache = catalogue;
}

/** Drop the cached rule catalogue so the bundled one is parsed again. */
export function resetRuleCatalogueCache(): void {
	cache = undefined;
}

/** Install a rule catalogue for tests and reset the cache. */
export function setRuleCatalogueForTest(catalogue: RuleCatalogue): void {
	cache = catalogue;
}

/** The rule-set item with this id, or `undefined` when it is not listed. */
export function getRuleSet(id: string): RuleSetItem | undefined {
	return getRuleCatalogue().items.find((item) => item.id === id);
}

/**
 * Whether the shop may offer the rule set at `nowMs`: it is not unlisted and
 * `nowMs` is inside its availability window. The window bounds are Unix
 * seconds, inclusive, matching the server's `RuleCatalogue::IsBuyable`.
 */
export function isRuleSetAvailable(item: RuleSetItem, nowMs: number): boolean {
	if (item.unlisted) return false;
	const nowSeconds = Math.floor(nowMs / 1000);
	if (item.available_from !== undefined && nowSeconds < item.available_from) return false;
	if (item.available_until !== undefined && nowSeconds > item.available_until) return false;
	return true;
}

/** A mod id as words for a mod without a label: `wild_skip` → `Wild Skip`. */
export function readableModId(id: string): string {
	return id
		.split("_")
		.filter((word) => word.length > 0)
		.map((word) => word[0].toUpperCase() + word.slice(1))
		.join(" ");
}

/** The rules that are free for every lobby, owned or not. */
export function officialMods(): string[] {
	return getRuleCatalogue().official;
}
