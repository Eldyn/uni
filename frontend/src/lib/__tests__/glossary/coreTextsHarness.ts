/**
 * @file coreTextsHarness.ts
 * @brief Test support: puts the active locale and the shipped `uni` mod texts
 * in place, the way a `defs` packet and the asset route do in a match.
 */

import { vi } from "vitest";
import { storeI18n } from "$lib/stores/i18n.svelte";
import { storeCardDefs } from "$lib/stores/cardDefs.svelte";
import { storeModTexts } from "$lib/stores/modTexts.svelte";
import { storeModGlossary } from "$lib/stores/modGlossary.svelte";
import { textsUrl } from "$lib/i18n/modTexts";
import cardCatalog from "../../../../../tests/fixtures/card_catalog/uni.json";

export const SHIPPED_LOCALES = ["de", "en", "es", "it", "ja", "ko", "ru", "uk", "zh"] as const;
export type ShippedLocale = (typeof SHIPPED_LOCALES)[number];

const UNI_MOD_ID = "uni";
const encoder = new TextEncoder();

const textsFiles = import.meta.glob<string>("../../../../../mods/uni/texts/*.json", {
	eager: true,
	query: "?raw",
	import: "default"
});
const glossaryFiles = import.meta.glob<{
	"uni:glossary_entry": {
		"uni:description": { "uni:identifier": string };
		"uni:label_key": string;
		"uni:description_key": string;
	};
}>("../../../../../mods/uni/glossary/*.json", { eager: true, import: "default" });

const cardIds = (cardCatalog as { kind_id: string }[]).map((card) =>
	card.kind_id.slice(`${UNI_MOD_ID}:`.length)
);

interface RawMemberEntry {
	identifier: string;
	attribute?: string;
	display_name?: string;
	order?: number;
	tags?: string[];
	properties?: Record<string, unknown>;
}

interface RawAttributeEntry {
	identifier: string;
	visibility?: "public" | "owner" | "strict_owner" | "hidden";
	extensible?: boolean;
	members?: RawMemberEntry[];
}

interface RawAttributeFile {
	attribute: RawAttributeEntry;
}

interface RawMemberFile {
	attribute_member: RawMemberEntry & { attribute: string };
}

interface RawKindEntry {
	identifier: string;
	tags?: string[];
	attributes?: { attribute: string }[];
	identifier_format?: string;
	label_key?: string;
	description_key?: string;
	title_format?: string;
	face?: Record<string, unknown>;
}

interface RawKindFile {
	kind: RawKindEntry;
}

const kindFiles = import.meta.glob<RawKindFile>("../../../../../mods/uni/kinds/*.json", {
	eager: true,
	import: "default"
});
const attributeFiles = import.meta.glob<RawAttributeFile | RawMemberFile>(
	"../../../../../mods/uni/attributes/**/*.json",
	{ eager: true, import: "default" }
);

function localId(fullId: string): string {
	const separator = fullId.indexOf(":");
	return separator === -1 ? fullId : fullId.slice(separator + 1);
}

function collectSchema(): {
	attributes: {
		id: string;
		visibility: "public" | "owner" | "strict_owner" | "hidden";
		extensible: boolean;
	}[];
	members: {
		id: string;
		attribute: string;
		display_name?: string;
		order: number;
		tags: string[];
		properties: Record<string, unknown>;
	}[];
} {
	const attributes: ReturnType<typeof collectSchema>["attributes"] = [];
	const members: ReturnType<typeof collectSchema>["members"] = [];
	for (const file of Object.values(attributeFiles)) {
		if ("attribute" in file) {
			const attribute = file.attribute;
			attributes.push({
				id: attribute.identifier,
				visibility: attribute.visibility ?? "public",
				extensible: attribute.extensible ?? true
			});
			for (const member of attribute.members ?? []) {
				members.push({
					id: member.identifier,
					attribute: attribute.identifier,
					display_name: member.display_name,
					order: member.order ?? 0,
					tags: member.tags ?? [],
					properties: member.properties ?? {}
				});
			}
		} else if ("attribute_member" in file) {
			const member = file.attribute_member;
			members.push({
				id: member.identifier,
				attribute: member.attribute,
				display_name: member.display_name,
				order: member.order ?? 0,
				tags: member.tags ?? [],
				properties: member.properties ?? {}
			});
		}
	}
	return { attributes, members };
}

/** Expands the kind templates over their attributes, like the C++ loader. */
function expandKinds(schema: ReturnType<typeof collectSchema>): {
	index: number;
	string_id: string;
	face: Record<string, unknown>;
	tags: string[];
	slots: { name: string; attribute: string }[];
	slot_members: Record<string, string>;
	label_key: string;
	description_key: string;
	title_format: string;
}[] {
	const kinds: ReturnType<typeof expandKinds> = [];
	for (const file of Object.values(kindFiles)) {
		const kind = file.kind;
		const attributeIds = (kind.attributes ?? []).map((entry) => entry.attribute);
		const slots = attributeIds.map((attribute): { name: string; attribute: string } => ({
			name: localId(attribute),
			attribute
		}));
		const choices = attributeIds.map((attribute) =>
			schema.members
				.filter((member) => member.attribute === attribute)
				.sort((a, b) => a.order - b.order || a.id.localeCompare(b.id))
		);
		if (choices.some((list) => list.length === 0)) continue;
		const combinations = choices.reduce<(typeof schema.members)[]>(
			(rows, list) => rows.flatMap((row) => list.map((member) => [...row, member])),
			[[]]
		);
		const namespace = kind.identifier.slice(0, kind.identifier.indexOf(":"));
		for (const combination of combinations) {
			const slotMembers: Record<string, string> = {};
			for (const [index, attribute] of attributeIds.entries()) {
				slotMembers[localId(attribute)] = combination[index]!.id;
			}
			const replace = (template: string): string =>
				template.replace(/\{([a-z0-9_]+)\}/g, (match, slot: string) => {
					const member = slotMembers[slot];
					return member === undefined ? match : localId(member);
				});
			const localKind = replace(
				kind.identifier_format ?? kind.identifier.slice(namespace.length + 1)
			);
			kinds.push({
				index: kinds.length,
				string_id: `${namespace}:${localKind}`,
				face: Object.fromEntries(
					Object.entries(kind.face ?? {}).map(([key, value]) => [
						key,
						typeof value === "string" ? replace(value) : value
					])
				),
				tags: kind.tags ?? [],
				slots,
				slot_members: slotMembers,
				label_key: kind.label_key ?? "",
				description_key: kind.description_key ?? "",
				title_format: kind.title_format ?? ""
			});
		}
	}
	return kinds;
}

export interface GlossaryListingEntry {
	id: string;
	label_key: string;
	description_key: string;
	source: "card" | "explicit";
}

async function sha256Hex(bytes: Uint8Array): Promise<string> {
	const digest = await crypto.subtle.digest("SHA-256", bytes as BufferSource);
	return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("");
}

/**
 * The glossary listing of the `uni` mod, built like BuildGlossaryEntries does.
 *
 * A generated card inherits the `label_key`/`description_key` of its kind
 * template (`catalog.cpp`), so a card entry lists the per-kind key. Only a
 * kind that declares no key falls back to the per-card `<id>.label` form.
 */
export function uniGlossaryListing(): GlossaryListingEntry[] {
	const kinds = new Map(expandKinds(collectSchema()).map((kind) => [kind.string_id, kind]));
	const byId = new Map<string, GlossaryListingEntry>();
	for (const cardId of cardIds) {
		const id = `${UNI_MOD_ID}:${cardId}`;
		const kind = kinds.get(id);
		byId.set(id, {
			id,
			label_key: kind?.label_key || `${id}.label`,
			description_key: kind?.description_key || `${id}.description`,
			source: "card"
		});
	}
	for (const file of Object.values(glossaryFiles)) {
		const entry = file["uni:glossary_entry"];
		const id = entry["uni:description"]["uni:identifier"];
		byId.set(id, {
			id,
			label_key: entry["uni:label_key"],
			description_key: entry["uni:description_key"],
			source: "explicit"
		});
	}
	return [...byId.values()];
}

export interface UniDefsMod {
	mod: {
		id: string;
		index: number;
		version: string;
		texts: { locale: string; hash: string; size: number }[];
		glossary: unknown[];
	};
	bodies: Map<string, Uint8Array>;
}

/** The `uni` entry of a `defs` packet, with the bodies that the asset route serves. */
export async function buildUniDefsMod(): Promise<UniDefsMod> {
	const bodies = new Map<string, Uint8Array>();
	const texts = [];
	for (const [path, content] of Object.entries(textsFiles)) {
		const locale = path.slice(path.lastIndexOf("/") + 1, -".json".length);
		const bytes = encoder.encode(content);
		const hash = await sha256Hex(bytes);
		bodies.set(textsUrl(UNI_MOD_ID, locale, hash), bytes);
		texts.push({ locale, hash, size: bytes.length });
	}
	return {
		mod: { id: UNI_MOD_ID, index: 0, version: "1.0.0", texts, glossary: uniGlossaryListing() },
		bodies
	};
}

export function stubTextsFetch(bodies: Map<string, Uint8Array>): void {
	vi.stubGlobal(
		"fetch",
		vi.fn(async (url: string) => {
			const body = bodies.get(url);
			return body === undefined
				? new Response("not found", { status: 404 })
				: new Response(body as BodyInit);
		})
	);
}

/** Installs the `uni` mod as a match `defs` packet does. */
export async function installUniDefs(): Promise<void> {
	const { mod, bodies } = await buildUniDefsMod();
	stubTextsFetch(bodies);
	const schema = collectSchema();
	const payload = {
		defs_digest: "harness",
		mods: [mod],
		kinds: expandKinds(schema),
		attributes: schema.attributes,
		members: schema.members,
		properties: []
	};
	storeModTexts.ingestDefs(payload);
	storeModGlossary.ingestDefs(payload);
	storeCardDefs.ingestDefs(payload);
}

/** Resolves when the texts of the active locale and `en` have been fetched. */
export async function waitForUniTexts(): Promise<void> {
	await vi.waitFor(() => {
		if (storeModTexts.resolve(`${UNI_MOD_ID}:red_5.description`, {}) === null) {
			throw new Error("uni texts still loading");
		}
	});
}

export async function prepareCoreTexts(locale: ShippedLocale): Promise<void> {
	await storeI18n.setLocale(locale);
	await installUniDefs();
	await waitForUniTexts();
}
