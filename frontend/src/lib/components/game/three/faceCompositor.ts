/**
 * @file faceCompositor.ts
 * @brief Pure card-face composition from `defs` plus live card state.
 *
 * A kind's baked `face` stays the fallback. On top of it the compositor resolves
 * the slot contributions of the kind template and its bound members, evaluates
 * each contribution's `when` through the TypeScript `uni_expr` port, and keeps
 * the highest band per slot. Nothing here touches Svelte, the DOM, three.js or
 * the canvas atlas: it unit-tests as plain data and the renderer consumes the
 * plan later.
 *
 * ## Cache contract
 *
 * The composed face is cached by
 * `(kind id, sorted slot/member set, visible state hash, defs generation, tier)`.
 * The state hash covers exactly the card properties the candidate `when`
 * expressions read, so an unrelated property change is still a cache hit while
 * anything a `when` could observe forces a new key.
 *
 * `defsGeneration` must change whenever any kind, member or property definition
 * changes. Expression parse/check results are cached per generation too, so a
 * stale generation would serve a stale schema.
 */

import { checkParsedExpression } from "$lib/expr/checker";
import { evaluate, isEvalError } from "$lib/expr/evaluator";
import type { EvalContext } from "$lib/expr/evaluator";
import { formatParseError, parseExpression } from "$lib/expr/parser";
import type { Node } from "$lib/expr/parser";
import {
	Type,
	boolValue,
	createSchema,
	entityValue,
	floatValue,
	intValue,
	memberSetValue,
	stringValue
} from "$lib/expr/types";
import type { EntityRef, Schema, Value } from "$lib/expr/types";
import { resolveFace } from "./faceResolution";
import type { FacePlan, FaceSlotVariant, QualityTier } from "./faceResolution";

/** @brief Contribution precedence; a higher band beats a lower one. */
export type ContributionBand = "base" | "attribute" | "override" | "runtime";

/** @brief One surface a contribution paints. */
export interface CompositorSurface {
	mask: string;
	channel: "red" | "green" | "blue";
}

/** @brief An author-declared slot contribution. */
export interface CompositorContribution {
	sprite?: string;
	tint?: string;
	shader?: string;
	/** Server-resolved shader address and hash for `shader`. */
	shader_url?: string;
	shader_hash?: string;
	/** Expression checked against the card; false skips the contribution. */
	when?: string;
	/** Raw authored parameter rows; the shader parser clamps them. */
	parameters?: unknown;
	surfaces?: Readonly<Record<string, CompositorSurface>>;
	band?: ContributionBand;
	/** Store-normalized spelling. */
	explicitOverride?: boolean;
	/** Wire spelling, accepted so raw `defs` data composes too. */
	explicit_override?: boolean;
}

/** @brief One slot binding of a kind. */
export interface CompositorSlot {
	name: string;
	attribute: string;
	surface?: string;
}

/** @brief Declarative face of a kind, mirroring `faceResolution.ResolvedFace`. */
export interface CompositorFace {
	kind: string;
	color?: string;
	label?: string;
	art?: string;
	art_mode?: "inset" | "replace" | "overlay";
	art_fit?: "contain" | "cover" | "stretch";
	keep?: string[];
	art_version?: number;
	slots?: Record<string, FaceSlotVariant[]>;
}

/** @brief The `KindDef` fields the compositor reads. */
export interface CompositorKindDef {
	string_id: string;
	face?: CompositorFace;
	slots?: readonly CompositorSlot[];
	slot_members?: Readonly<Record<string, string>>;
	contribute?: Readonly<Record<string, CompositorContribution>> | null;
}

/** @brief The `MemberDef` fields the compositor reads. */
export interface CompositorMemberDef {
	id: string;
	attribute?: string;
	display_name?: string;
	contribute?: Readonly<Record<string, CompositorContribution>> | null;
	properties?: Readonly<Record<string, unknown>>;
}

/** @brief The `PropertyDef` fields the compositor reads. */
export interface CompositorPropertyDef {
	id: string;
	scope?: "card" | "seat" | "match";
	type: "int" | "float" | "boolean" | "string" | "member";
	default?: unknown;
	member_attribute?: string;
}

/** @brief The defs lookups composition needs, bound to one defs generation. */
export interface CompositorLookups {
	member(memberId: string): CompositorMemberDef | undefined;
	property?(propertyId: string): CompositorPropertyDef | undefined;
	/** The full property table, when available; improves schema caching. */
	properties?(): Iterable<CompositorPropertyDef>;
}

/** @brief Input of one composition. */
export interface ComposeCardFaceInput {
	/** Frozen kind id, e.g. `uni:red_5`. */
	kind: string;
	kindDef: CompositorKindDef;
	/** Live member overrides by slot; absent means the kind's dealt members. */
	members?: Readonly<Record<string, string>>;
	/** Live property values by full property id. */
	properties?: Readonly<Record<string, unknown>>;
	/** Changes whenever any defs entry changes. */
	defsGeneration: string | number;
	tier: QualityTier;
	lookups: CompositorLookups;
	/** Asset origin for the fallback plan's URL allowlist (tests pass one). */
	origin?: string;
}

/** @brief A member bound to a slot, after merging live overrides. */
export interface ComposedMember {
	slot: string;
	member: string;
	attribute?: string;
	displayName?: string;
}

/** @brief One winning contribution, ready for the renderer. */
export interface ComposedFaceLayer {
	slot: string;
	band: ContributionBand;
	/** Owner of the winning contribution: the kind id or the member id. */
	source: string;
	sprite?: string;
	tint?: string;
	shader?: string;
	/** Server-resolved address of `shader`; absent when the token did not resolve. */
	shaderUrl?: string;
	shaderHash?: string;
	when?: string;
	/** Raw authored parameter rows, carried untouched. */
	parameters: unknown;
	surfaces: Readonly<Record<string, CompositorSurface>>;
	/** Surface the kind's slot binding asks this layer to paint. */
	surface?: string;
}

/** @brief A parse, check, evaluation or conflict problem found while composing. */
export interface FaceCompositorDiagnostic {
	phase: "parse" | "check" | "eval" | "conflict";
	slot: string;
	owner: string;
	message: string;
}

/** @brief The composed face the renderer consumes. */
export interface ComposedFace {
	cacheKey: string;
	kind: string;
	defsGeneration: string;
	tier: QualityTier;
	/** The existing baked face plan; always valid on its own. */
	face: FacePlan;
	/** Winning contributions in slot order; empty means use `face` alone. */
	layers: ComposedFaceLayer[];
	/** Effective slot bindings in kind order (live overrides applied). */
	members: ComposedMember[];
	diagnostics: FaceCompositorDiagnostic[];
}

const BAND_RANK: Readonly<Record<ContributionBand, number>> = {
	base: 0,
	attribute: 1,
	override: 2,
	runtime: 3
};

const MAX_COMPOSED_CACHE = 256;
const MAX_COMPILED_CACHE = 256;
const MAX_PARSED_CACHE = 512;
const MAX_SCHEMA_CACHE = 32;

const composedCache = new Map<string, ComposedFace>();
const compiledCache = new Map<string, CompiledWhen>();
const parsedCache = new Map<string, ParsedWhen>();
const schemaCache = new Map<string, Schema>();

interface CompiledWhen {
	/** The checked AST, absent when parsing failed. */
	node?: Node;
	/** Why the source cannot be used; `messages` is non-empty in that case. */
	phase?: "parse" | "check";
	/** Non-empty when the source cannot be used; the contribution is skipped. */
	messages: string[];
}

interface ParsedWhen {
	node?: Node;
	message?: string;
}

interface BoundMember {
	slot: string;
	member: string;
	/** The slot's declared attribute, overridden by the member's own. */
	attribute?: string;
	def?: CompositorMemberDef;
}

interface Candidate {
	slot: string;
	source: string;
	contribution: CompositorContribution;
}

function setBounded<K, V>(map: Map<K, V>, key: K, value: V, maximum: number): void {
	if (!map.has(key) && map.size >= maximum) {
		const oldest = map.keys().next().value;
		if (oldest !== undefined) map.delete(oldest);
	}
	map.set(key, value);
}

/** @brief Drops every composed, parsed and checked entry. */
export function clearFaceCompositorCache(): void {
	composedCache.clear();
	compiledCache.clear();
	parsedCache.clear();
	schemaCache.clear();
}

/** @brief Number of cached composed faces (bounded). */
export function faceCompositorCacheSize(): number {
	return composedCache.size;
}

function expressionType(type: CompositorPropertyDef["type"]): Type | undefined {
	switch (type) {
		case "int":
			return Type.Int;
		case "float":
			return Type.Float;
		case "boolean":
			return Type.Bool;
		case "string":
			return Type.String;
		case "member":
			return Type.MemberSet;
	}
	return undefined;
}

function messageOf(diagnostic: { message: string; suggestion: string }): string {
	return diagnostic.suggestion === ""
		? diagnostic.message
		: `${diagnostic.message} (did you mean "${diagnostic.suggestion}")`;
}

function isExplicitOverride(contribution: CompositorContribution): boolean {
	return contribution.explicitOverride === true || contribution.explicit_override === true;
}

function bandOf(contribution: CompositorContribution): ContributionBand {
	return contribution.band ?? "base";
}

/** Reads the slot-specific contribution, else the `all` fallback. */
function contributionFor(
	contributions: Readonly<Record<string, CompositorContribution>> | null | undefined,
	slot: string
): CompositorContribution | undefined {
	if (!contributions) return undefined;
	const specific = contributions[slot];
	if (specific !== undefined) return specific;
	return contributions.all;
}

/** Effective slot bindings: live overrides win over the kind's dealt members. */
function bindMembers(
	kindDef: CompositorKindDef,
	overrides: Readonly<Record<string, string>> | undefined,
	lookups: CompositorLookups
): BoundMember[] {
	const bound: BoundMember[] = [];
	for (const slot of kindDef.slots ?? []) {
		const member = overrides?.[slot.name] ?? kindDef.slot_members?.[slot.name];
		if (member === undefined || member === "") continue;
		const def = lookups.member(member);
		bound.push({
			slot: slot.name,
			member,
			attribute: def?.attribute ?? slot.attribute,
			def
		});
	}
	return bound;
}

/** The members a card contributes from, deduped in slot order. */
function contributingMembers(bound: readonly BoundMember[]): BoundMember[] {
	const seen = new Set<string>();
	const members: BoundMember[] = [];
	for (const binding of bound) {
		if (seen.has(binding.member)) continue;
		seen.add(binding.member);
		if (binding.def) members.push(binding);
	}
	return members;
}

function candidatesFor(
	kindId: string,
	kindDef: CompositorKindDef,
	members: readonly BoundMember[]
): Candidate[] {
	const slotNames = (kindDef.slots ?? []).map((slot) => slot.name);
	const candidates: Candidate[] = [];
	for (const slot of slotNames) {
		const fromKind = contributionFor(kindDef.contribute, slot);
		if (fromKind) candidates.push({ slot, source: kindId, contribution: fromKind });
		for (const member of members) {
			const fromMember = contributionFor(member.def?.contribute, slot);
			if (fromMember) {
				candidates.push({ slot, source: member.member, contribution: fromMember });
			}
		}
	}
	return candidates;
}

function parseWhen(generation: string, source: string): ParsedWhen {
	const key = `${generation}\u0000${source}`;
	const cached = parsedCache.get(key);
	if (cached) return cached;
	const parsed = parseExpression(source);
	const result: ParsedWhen =
		parsed.error !== undefined
			? { message: formatParseError(parsed.error) }
			: { node: parsed.root };
	setBounded(parsedCache, key, result, MAX_PARSED_CACHE);
	return result;
}

/**
 * Collects the card properties a checked `when` reads.
 *
 * Only `$card.<name>` reads matter: slot reads resolve from the member set,
 * which is already part of the key, and card properties are the only state the
 * hash has to see.
 */
function collectCardReads(node: Node, slots: ReadonlySet<string>, into: Set<string>): void {
	if (
		node.kind === "property" &&
		node.children[0]?.kind === "variable" &&
		node.children[0].text === "card" &&
		!slots.has(node.text)
	) {
		into.add(node.text);
	}
	for (const child of node.children) collectCardReads(child, slots, into);
}

function schemaFor(
	generation: string,
	kindDef: CompositorKindDef,
	extraProperties: readonly string[],
	lookups: CompositorLookups
): Schema {
	const signature = `${generation}\u0000${kindDef.string_id}\u0000${[...extraProperties]
		.sort()
		.join("|")}`;
	const cached = schemaCache.get(signature);
	if (cached) return cached;

	const schema = createSchema();
	schema.variables.set("card", { type: Type.Card, optional: false });
	for (const slot of kindDef.slots ?? []) {
		if (slot.name !== "") schema.cardSlots.set(slot.name, Type.MemberSet);
	}
	const addProperty = (def: CompositorPropertyDef): void => {
		if (def.scope !== undefined && def.scope !== "card") return;
		const type = expressionType(def.type);
		if (type !== undefined) schema.cardProperties.set(def.id, type);
	};
	for (const def of lookups.properties?.() ?? []) addProperty(def);
	for (const id of extraProperties) {
		const def = lookups.property?.(id);
		if (def) addProperty(def);
	}

	setBounded(schemaCache, signature, schema, MAX_SCHEMA_CACHE);
	return schema;
}

function compileWhen(
	generation: string,
	kindDef: CompositorKindDef,
	extraProperties: readonly string[],
	source: string,
	lookups: CompositorLookups
): CompiledWhen {
	const signature = `${[...extraProperties].sort().join("|")}`;
	const key = `${generation}\u0000${kindDef.string_id}\u0000${signature}\u0000${source}`;
	const cached = compiledCache.get(key);
	if (cached) return cached;

	const parsed = parseWhen(generation, source);
	if (parsed.node === undefined) {
		const result: CompiledWhen = {
			phase: "parse",
			messages: [parsed.message ?? "invalid expression"]
		};
		setBounded(compiledCache, key, result, MAX_COMPILED_CACHE);
		return result;
	}
	const schema = schemaFor(generation, kindDef, extraProperties, lookups);
	const checked = checkParsedExpression(parsed.node, schema, Type.Bool, "defs", "/when", {
		bound: new Set()
	});
	const messages = checked.diagnostics.map(messageOf);
	const result: CompiledWhen =
		messages.length === 0 ? { node: parsed.node, messages } : { phase: "check", messages };
	setBounded(compiledCache, key, result, MAX_COMPILED_CACHE);
	return result;
}

function toInt(raw: unknown): bigint | undefined {
	if (typeof raw === "bigint") return raw;
	if (typeof raw === "number" && Number.isFinite(raw)) return BigInt(Math.trunc(raw));
	if (typeof raw === "string" && /^-?\d+$/.test(raw)) return BigInt(raw);
	return undefined;
}

function toMemberSet(raw: unknown): Value {
	if (typeof raw === "string") return memberSetValue([raw]);
	if (Array.isArray(raw)) return memberSetValue(raw.filter((item) => typeof item === "string"));
	return memberSetValue([]);
}

/** Converts one live or default property value to the evaluator's typed value. */
function propertyValue(def: CompositorPropertyDef, raw: unknown): Value | undefined {
	switch (def.type) {
		case "int": {
			const value = toInt(raw);
			return value === undefined ? undefined : intValue(value);
		}
		case "float":
			return typeof raw === "number" && Number.isFinite(raw) ? floatValue(raw) : undefined;
		case "boolean":
			return typeof raw === "boolean" ? boolValue(raw) : undefined;
		case "string":
			return typeof raw === "string" ? stringValue(raw) : undefined;
		case "member":
			return toMemberSet(raw);
	}
	return undefined;
}

/** A deterministic token for one typed value, safe to hash. */
function valueToken(value: Value | undefined): unknown {
	if (value === undefined) return null;
	switch (value.kind) {
		case "int":
			return ["int", value.value.toString()];
		case "float":
			return ["float", Object.is(value.value, -0) ? "-0" : String(value.value)];
		case "bool":
			return ["bool", value.value];
		case "string":
			return ["string", value.value];
		case "member_set":
			return ["member_set", [...value.value].sort()];
		case "entity":
			return ["entity", value.value.kind, value.value.id];
		case "entity_set":
			return ["entity_set", value.value.map((entity) => [entity.kind, entity.id] as const)];
	}
	return null;
}

/** FNV-1a over UTF-16 code units, as 16 lowercase hex digits. */
function hashText(text: string): string {
	let hash = 0xcbf29ce484222325n;
	for (let index = 0; index < text.length; index += 1) {
		hash ^= BigInt(text.charCodeAt(index));
		hash = (hash * 0x100000001b3n) & 0xffffffffffffffffn;
	}
	return hash.toString(16).padStart(16, "0");
}

function stateHash(
	properties: Readonly<Record<string, unknown>>,
	reads: ReadonlySet<string>,
	lookups: CompositorLookups
): string {
	const entries = [...reads].sort().map((key) => {
		const def = lookups.property?.(key);
		const raw = Object.prototype.hasOwnProperty.call(properties, key)
			? properties[key]
			: def?.default;
		return [key, valueToken(def ? propertyValue(def, raw) : undefined)] as const;
	});
	return hashText(JSON.stringify(entries));
}

function memberKey(bound: readonly BoundMember[]): string {
	const pairs = bound
		.map((binding) => [binding.slot, binding.member] as const)
		.sort((left, right) => (left[0] < right[0] ? -1 : left[0] > right[0] ? 1 : 0));
	return JSON.stringify(pairs);
}

function cardContext(
	bound: readonly BoundMember[],
	properties: Readonly<Record<string, unknown>>,
	lookups: CompositorLookups
): EvalContext {
	const card: EntityRef = { kind: Type.Card, id: 0 };
	const readCard = (key: string): Value | undefined => {
		const binding = bound.find((entry) => entry.slot === key);
		if (binding) return memberSetValue([binding.member]);
		const def = lookups.property?.(key);
		if (!def) return undefined;
		const raw = Object.prototype.hasOwnProperty.call(properties, key)
			? properties[key]
			: def.default;
		return propertyValue(def, raw);
	};
	return {
		resolveSelector: () => [],
		readProperty: (entity, key) =>
			entity.kind === Type.Card && entity.id === card.id ? readCard(key) : undefined,
		writeProperty: () => false,
		getVariable: (name) => (name === "card" ? entityValue(card) : undefined),
		hasTag: () => false,
		random: (_low, high) => high,
		statusMagnitude: () => 0n
	};
}

/** True when the contribution's `when` is absent, valid and true. */
function whenApplies(
	candidate: Candidate,
	compiled: CompiledWhen | undefined,
	context: EvalContext,
	diagnostics: FaceCompositorDiagnostic[]
): boolean {
	if (candidate.contribution.when === undefined) return true;
	if (compiled === undefined || compiled.node === undefined || compiled.messages.length > 0) {
		for (const message of compiled?.messages ?? ["the when expression was not checked"]) {
			diagnostics.push({
				phase: compiled?.phase ?? "parse",
				slot: candidate.slot,
				owner: candidate.source,
				message
			});
		}
		return false;
	}
	const result = evaluate(compiled.node, context);
	if (isEvalError(result)) {
		diagnostics.push({
			phase: "eval",
			slot: candidate.slot,
			owner: candidate.source,
			message: result.message
		});
		return false;
	}
	if (result.kind !== "bool") {
		diagnostics.push({
			phase: "eval",
			slot: candidate.slot,
			owner: candidate.source,
			message: `when must be bool, got ${result.kind}`
		});
		return false;
	}
	return result.value;
}

/**
 * Picks the winner of one slot: the highest band, and inside a band the single
 * explicit member. A tied band with no unique explicit member yields no
 * winner, mirroring the server's conflict rule.
 */
function selectWinner(
	candidates: readonly Candidate[],
	slot: string,
	diagnostics: FaceCompositorDiagnostic[]
): Candidate | undefined {
	if (candidates.length === 0) return undefined;
	if (candidates.length === 1) return candidates[0];

	let band = bandOf(candidates[0].contribution);
	for (const candidate of candidates) {
		if (BAND_RANK[bandOf(candidate.contribution)] > BAND_RANK[band]) {
			band = bandOf(candidate.contribution);
		}
	}
	const group = candidates.filter((candidate) => bandOf(candidate.contribution) === band);
	if (group.length === 1) return group[0];

	const explicit = group.filter((candidate) => isExplicitOverride(candidate.contribution));
	if (explicit.length === 1) return explicit[0];

	const owners = (explicit.length > 1 ? explicit : group).map((entry) => entry.source).join(", ");
	const message =
		explicit.length > 1
			? `slot "${slot}" has ${explicit.length} explicit contributions in band "${band}" (${owners})`
			: `slot "${slot}" has ${group.length} contributions in band "${band}" (${owners}); set explicit on one`;
	diagnostics.push({
		phase: "conflict",
		slot,
		owner: group[0].source,
		message
	});
	return undefined;
}

function layerFor(candidate: Candidate, surface: string | undefined): ComposedFaceLayer {
	const contribution = candidate.contribution;
	const surfaces: Record<string, CompositorSurface> = {};
	for (const [name, entry] of Object.entries(contribution.surfaces ?? {})) {
		surfaces[name] = { mask: entry.mask, channel: entry.channel };
	}
	const layer: ComposedFaceLayer = {
		slot: candidate.slot,
		band: bandOf(contribution),
		source: candidate.source,
		sprite: contribution.sprite,
		tint: contribution.tint,
		shader: contribution.shader,
		when: contribution.when,
		parameters: contribution.parameters ?? [],
		surfaces,
		surface
	};
	if (contribution.shader_url !== undefined) layer.shaderUrl = contribution.shader_url;
	if (contribution.shader_hash !== undefined) layer.shaderHash = contribution.shader_hash;
	return layer;
}

/**
 * @brief Composes one card face from `defs` plus its live state.
 *
 * Pure: no clock, no randomness and no global state beyond a bounded cache. A
 * failed `when` never throws; it is skipped and reported in `diagnostics`.
 */
export function composeCardFace(input: ComposeCardFaceInput): ComposedFace {
	const generation = String(input.defsGeneration);
	const kindId = input.kind;
	const kindDef = input.kindDef;
	const tier = input.tier;
	const bound = bindMembers(kindDef, input.members, input.lookups);
	const members = contributingMembers(bound);
	const slots = kindDef.slots ?? [];
	const slotNames = new Set(slots.map((slot) => slot.name));
	const candidates = candidatesFor(kindId, kindDef, members);

	// INFO: the schema needs every property the candidate `when`s name, so parse
	// first, then check each source once per defs generation.
	const extraProperties = new Set<string>();
	for (const candidate of candidates) {
		if (candidate.contribution.when === undefined) continue;
		const parsed = parseWhen(generation, candidate.contribution.when);
		if (parsed.node) collectCardReads(parsed.node, slotNames, extraProperties);
	}
	const extra = [...extraProperties].sort();
	const compiled = new Map<string, CompiledWhen>();
	for (const candidate of candidates) {
		const source = candidate.contribution.when;
		if (source === undefined || compiled.has(source)) continue;
		compiled.set(source, compileWhen(generation, kindDef, extra, source, input.lookups));
	}

	const reads = new Set<string>();
	for (const entry of compiled.values()) {
		if (entry.node) collectCardReads(entry.node, slotNames, reads);
	}
	const cacheKey = `face:${JSON.stringify([
		kindId,
		memberKey(bound),
		stateHash(input.properties ?? {}, reads, input.lookups),
		generation,
		tier
	])}`;
	const cached = composedCache.get(cacheKey);
	if (cached) return cached;

	const face = resolveFace(kindDef.face, tier, input.origin);
	const diagnostics: FaceCompositorDiagnostic[] = [];
	const context = cardContext(bound, input.properties ?? {}, input.lookups);
	const layers: ComposedFaceLayer[] = [];

	for (const slot of slots) {
		const slotCandidates = candidates.filter(
			(candidate) =>
				candidate.slot === slot.name &&
				whenApplies(
					candidate,
					compiled.get(candidate.contribution.when ?? ""),
					context,
					diagnostics
				)
		);
		const winner = selectWinner(slotCandidates, slot.name, diagnostics);
		if (winner) layers.push(layerFor(winner, slot.surface));
	}

	const composed: ComposedFace = {
		cacheKey,
		kind: kindId,
		defsGeneration: generation,
		tier,
		face,
		layers,
		members: bound.map((binding) => {
			const entry: ComposedMember = { slot: binding.slot, member: binding.member };
			if (binding.attribute !== undefined) entry.attribute = binding.attribute;
			if (binding.def?.display_name !== undefined) entry.displayName = binding.def.display_name;
			return entry;
		}),
		diagnostics
	};
	setBounded(composedCache, cacheKey, composed, MAX_COMPOSED_CACHE);
	return composed;
}
