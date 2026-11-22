/**
 * @file eventBindings.ts
 * @brief Presentation bindings: the client side of `presentations/<name>.json`
 * files of the kind `binding` (format version 1). A binding names one
 * client event id and has cases. A case has matcher tests and a block of what
 * to present: animation beats, sounds, a play log line, a glossary key.
 *
 * The server sends the bindings in `defs.presentations[]`. The client matches
 * them against the event as the server PROJECTED it for this viewer. A payload
 * field that the viewer may not see is absent, so a test on it fails. The
 * `relation` test is only for bindings: it compares the actor or the target of
 * the event with the seat of the viewer.
 *
 * TEXTS: a log line carries KEYS and parameters. The chat log looks the key up
 * in the texts of its mod (`resolveLogText`, the mod text layer) and shows
 * nothing when the key has no text, so the line cannot show a half text.
 */

import type { AnimationBeat, AnimationStep } from "$components/game/animation/types";
import type { LogLine } from "$lib/chat/playLog/logEvent";
import { escapeLogText } from "$lib/chat/playLog/logRichText";
import { stableIndex } from "$lib/chat/playLog/stableIndex";

const BINDING_KEY = "binding";
const PAYLOAD_TARGET_PREFIX = "$payload.";
const LOG_TIER = 0;

/** An event the runner still remembers: what a `caused_by` test reads of it. */
export interface CauseEvent {
	id: string;
	payload: Record<string, unknown>;
	/** The sequence of the event that caused it; absent when none is known. */
	cause?: number;
}

/** Reads one remembered event by its sequence; absent when the runner forgot it. */
export type CauseRecall = (sequence: number) => CauseEvent | undefined;

export interface ClientEvent {
	/** The wire type of a core event, or the full id of a mod event. */
	id: string;
	actor?: string;
	/** The per-seat sequence of the event; the log variant hash reads it. */
	sequence: number;
	/** The payload as the server projected it for this viewer. */
	payload: Record<string, unknown>;
	/** True for an event of the late join tail: it must not animate. */
	replayed: boolean;
	/** The server streak values of the envelope; absent when it has none. */
	context?: Readonly<Record<string, unknown>>;
	/** The sequence of the event that caused this one; absent when none is known. */
	cause?: number;
	/** The cause event, set by the runner when it still remembers it. */
	causeEvent?: CauseEvent;
}

export interface Viewer {
	/** The seat of the viewer; null for a spectator. */
	seat: string | null;
}

export interface EventEnvelope {
	id: string;
	actor?: string;
	sequence: number;
	payload: Record<string, unknown>;
	replayed?: boolean;
	context?: Readonly<Record<string, unknown>>;
	cause?: number;
}

type TestWord =
	| "equals"
	| "in"
	| "exists"
	| "has_tag"
	| "relation"
	| "gt"
	| "gte"
	| "lt"
	| "lte"
	| "caused_by"
	| "unknown";

export interface BindingTest {
	test: TestWord;
	field: string;
	value?: unknown;
	values: unknown[];
	tag: string;
	role: string;
	relation: string;
	negate: boolean;
	/** Streak id; when set, the test reads the streak value instead of a payload field. */
	streak: string;
	/** Literal key into an object streak value; empty when unused. */
	key: string;
	/** Payload field whose value is the key into an object streak value; empty when unused. */
	keyField: string;
	/** When true, the test reads the envelope actor instead of a field or streak. */
	actor: boolean;
	/** When true, the test walks the chain of causes, not only the direct one. */
	ancestor: boolean;
	/**
	 * How many chain hops an `ancestor` test may walk, the direct cause being
	 * hop 1: the default 8 reaches the event up to eight causes away.
	 */
	depth: number;
}

type ParamSource =
	| { kind: "field"; field: string; cardPart?: "kind" | "color"; fromCause?: true }
	| { kind: "value"; value: string | number }
	| { kind: "actor" }
	| { kind: "streak"; streak: string; key: string; keyField: string }
	/** A source the schema rejects (a card part outside kind and color): it yields nothing. */
	| { kind: "unusable" };

/** Reads the kind id and the face color of a compact card integer. */
export type CardResolver = (bits: number) => { kind: string; color?: string } | undefined;

const MAX_CARD_BITS = 0xffffffff;

/** The chain steps an `ancestor` test walks when it names no depth. */
const DEFAULT_CAUSE_DEPTH = 8;

/** True for an unsigned 32-bit integer: the only shape a card int can have. */
export function isCardBits(bits: number): boolean {
	return Number.isInteger(bits) && bits >= 0 && bits <= MAX_CARD_BITS;
}

/** A param source plus the value used when the source yields nothing. */
type ParamSpec = ParamSource & { defaultValue?: string | number };

export interface SoundCue {
	sound: string;
	volume?: number;
	pitch?: number;
}

export interface BindingCase {
	tests: BindingTest[];
	beats: AnimationBeat[];
	sounds: SoundCue[];
	log: { variants: string[]; params: Record<string, ParamSpec> } | null;
	glossary: string | null;
}

export interface Binding {
	id: string;
	event: string;
	select: "all" | "first";
	cases: BindingCase[];
}

export interface PresentationOutput {
	bindingId: string;
	beats: AnimationBeat[];
	sounds: SoundCue[];
	line: LogLine | null;
	glossary: string | null;
}

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function stringOr(value: unknown, fallback = ""): string {
	return typeof value === "string" ? value : fallback;
}

/** Turns an envelope into the event that the matcher reads. */
export function clientEventOf(envelope: EventEnvelope): ClientEvent {
	return {
		id: envelope.id,
		actor: envelope.actor,
		sequence: envelope.sequence,
		payload: envelope.payload,
		replayed: envelope.replayed === true,
		...(envelope.context === undefined ? {} : { context: envelope.context }),
		...(envelope.cause === undefined ? {} : { cause: envelope.cause })
	};
}

const TEST_WORDS: readonly TestWord[] = [
	"equals",
	"in",
	"exists",
	"has_tag",
	"relation",
	"gt",
	"gte",
	"lt",
	"lte",
	"caused_by"
];

function parseTest(raw: unknown): BindingTest | null {
	if (!isRecord(raw) || typeof raw["test"] !== "string") return null;
	const word = raw["test"] as TestWord;
	return {
		test: TEST_WORDS.includes(word) ? word : "unknown",
		field: stringOr(raw["field"]),
		value: raw["value"],
		values: Array.isArray(raw["values"]) ? raw["values"] : [],
		tag: stringOr(raw["tag"]),
		role: stringOr(raw["role"]),
		relation: stringOr(raw["relation"]),
		negate: raw["negate"] === true,
		streak: stringOr(raw["streak"]),
		key: stringOr(raw["key"]),
		keyField: stringOr(raw["key_field"]),
		actor: raw["actor"] === true,
		ancestor: raw["ancestor"] === true,
		depth: causeDepthOf(raw["depth"])
	};
}

/** The step count of an `ancestor` test; anything but a positive integer gives the default. */
function causeDepthOf(raw: unknown): number {
	return typeof raw === "number" && Number.isInteger(raw) && raw > 0 ? raw : DEFAULT_CAUSE_DEPTH;
}

function parseStep(raw: unknown): AnimationStep | null {
	if (!isRecord(raw) || typeof raw.op !== "string" || typeof raw.target !== "string") {
		return null;
	}
	const step: AnimationStep = { op: raw.op, target: raw.target };
	if (isRecord(raw.payload)) step.payload = raw.payload;
	if (typeof raw.atS === "number") step.atS = raw.atS;
	if (typeof raw.groupId === "string") step.groupId = raw.groupId;
	return step;
}

function parseBeats(raw: unknown): AnimationBeat[] {
	if (!Array.isArray(raw)) return [];
	const beats: AnimationBeat[] = [];
	for (const rawBeat of raw) {
		if (!Array.isArray(rawBeat)) continue;
		const steps = rawBeat.map(parseStep).filter((step): step is AnimationStep => step !== null);
		if (steps.length > 0) beats.push(steps);
	}
	return beats;
}

function parseSounds(raw: unknown): SoundCue[] {
	if (!Array.isArray(raw)) return [];
	const sounds: SoundCue[] = [];
	for (const item of raw) {
		if (!isRecord(item) || typeof item["sound"] !== "string") continue;
		const cue: SoundCue = { sound: item["sound"] };
		if (typeof item["volume"] === "number") cue.volume = item["volume"];
		if (typeof item["pitch"] === "number") cue.pitch = item["pitch"];
		sounds.push(cue);
	}
	return sounds;
}

// The source order is safe only because the validator enforces one source.
function parseParam(raw: unknown): ParamSpec | null {
	const source = parseParamSource(raw);
	if (source === null || !isRecord(raw)) return source;
	const fallback = raw["default"];
	if (typeof fallback === "string" || typeof fallback === "number") {
		return { ...source, defaultValue: fallback };
	}
	return source;
}

function parseParamSource(raw: unknown): ParamSource | null {
	if (!isRecord(raw)) return null;
	const part = raw["card_part"];
	const cardPart = part === "kind" || part === "color" ? part : undefined;
	if (part !== undefined && cardPart === undefined) return { kind: "unusable" };
	if (typeof raw["field"] === "string") {
		return {
			kind: "field",
			field: raw["field"],
			...(cardPart && { cardPart }),
			...(raw["cause"] === true && { fromCause: true as const })
		};
	}
	const literal = raw["value"];
	if (typeof literal === "string" || typeof literal === "number") {
		return { kind: "value", value: literal };
	}
	if (raw["actor"] === true) return { kind: "actor" };
	if (typeof raw["streak"] === "string") {
		return {
			kind: "streak",
			streak: raw["streak"],
			key: stringOr(raw["key"]),
			keyField: stringOr(raw["key_field"])
		};
	}
	return null;
}

function parseLog(raw: unknown): BindingCase["log"] {
	if (!isRecord(raw) || !Array.isArray(raw["variants"])) return null;
	const variants = raw["variants"].filter((key): key is string => typeof key === "string");
	if (variants.length === 0) return null;
	const params: Record<string, ParamSpec> = {};
	if (isRecord(raw["params"])) {
		for (const [name, source] of Object.entries(raw["params"])) {
			const parsed = parseParam(source);
			if (parsed) params[name] = parsed;
		}
	}
	return { variants, params };
}

function parseCase(raw: unknown): BindingCase | null {
	if (!isRecord(raw) || !isRecord(raw["present"])) return null;
	const present = raw["present"];
	const rawTests = raw["tests"];
	const tests: BindingTest[] = [];
	if (rawTests !== undefined) {
		if (!Array.isArray(rawTests)) return null;
		for (const rawTest of rawTests) {
			const test = parseTest(rawTest);
			if (test === null) return null;
			tests.push(test);
		}
	}
	return {
		tests,
		beats: parseBeats(present["beats"]),
		sounds: parseSounds(present["sounds"]),
		log: parseLog(present["log"]),
		glossary: typeof present["glossary"] === "string" ? present["glossary"] : null
	};
}

/** Reads one `defs.presentations[]` entry; null when it is no valid binding. */
export function parseBinding(raw: unknown): Binding | null {
	if (!isRecord(raw) || typeof raw.id !== "string") return null;
	const body = raw[BINDING_KEY];
	if (!isRecord(body) || typeof body["event"] !== "string") return null;
	if (!Array.isArray(body["cases"])) return null;
	const cases = body["cases"]
		.map(parseCase)
		.filter((parsed): parsed is BindingCase => parsed !== null);
	return {
		id: raw.id,
		event: body["event"],
		select: body["select"] === "first" ? "first" : "all",
		cases
	};
}

/** The bindings of the active match, by event id. */
export class BindingRegistry {
	#byEvent = new Map<string, Binding[]>();
	#causeIds = new Set<string>();
	#count = 0;

	get size(): number {
		return this.#count;
	}

	/** Replaces the bindings with those of a `defs` packet. */
	ingestDefs(payload: unknown): void {
		this.clear();
		if (!isRecord(payload) || !Array.isArray(payload.presentations)) return;
		for (const entry of payload.presentations) {
			const binding = parseBinding(entry);
			if (binding === null) continue;
			const list = this.#byEvent.get(binding.event) ?? [];
			list.push(binding);
			this.#byEvent.set(binding.event, list);
			this.#count += 1;
			for (const bindingCase of binding.cases) {
				for (const test of bindingCase.tests) {
					if (test.test === "caused_by" && typeof test.value === "string") {
						this.#causeIds.add(test.value);
					}
				}
			}
		}
	}

	/** True when a case tests `caused_by` this event id: the runner must remember it. */
	watchesCause(eventId: string): boolean {
		return this.#causeIds.has(eventId);
	}

	clear(): void {
		this.#causeIds.clear();
		this.#byEvent.clear();
		this.#count = 0;
	}

	forEvent(eventId: string): Binding[] {
		return this.#byEvent.get(eventId) ?? [];
	}

	/**
	 * @brief The qualified cue ids of every sound a binding case names, in
	 *        first-seen order and each once. A dotless sound is qualified with
	 *        its binding's mod, exactly as `presentEvent` plays it.
	 */
	soundIds(): string[] {
		const ids = new Set<string>();
		for (const bindings of this.#byEvent.values()) {
			for (const binding of bindings) {
				for (const bindingCase of binding.cases) {
					for (const cue of bindingCase.sounds) {
						ids.add(qualifySound(binding.id, cue.sound));
					}
					for (const beat of bindingCase.beats) {
						for (const step of beat) {
							if (step.op !== "emitSound") continue;
							const sound = step.payload?.sound;
							if (typeof sound === "string" && !sound.includes(PAYLOAD_TARGET_PREFIX)) {
								ids.add(qualifySound(binding.id, sound));
							}
						}
					}
				}
			}
		}
		return [...ids];
	}
}

/**
 * Reads one streak value from the context of an event. An object value (a
 * per-seat count, the last wild color) needs `key` or `keyField`. A missing
 * context, streak or key gives `undefined`.
 */
function streakValueOf(event: ClientEvent, streak: string, key: string, keyField: string): unknown {
	const value = event.context?.[streak];
	if (key === "" && keyField === "") return value;
	if (!isRecord(value)) return undefined;
	const lookup = key !== "" ? key : event.payload[keyField];
	return typeof lookup === "string" && Object.hasOwn(value, lookup) ? value[lookup] : undefined;
}

function holdsRelation(test: BindingTest, event: ClientEvent, viewer: Viewer): boolean {
	const seat =
		test.role === "actor"
			? event.actor
			: test.role === "target" && typeof event.payload.target === "string"
				? event.payload.target
				: undefined;
	if (seat === undefined) return false;
	const isSelf = viewer.seat !== null && viewer.seat === seat;
	if (test.relation === "self") return isSelf;
	if (test.relation === "other") return !isSelf;
	return false;
}

/** True when the matched cause carries the wanted tag; an empty tag wants no tag. */
function holdsCauseTag(tag: string, cause: CauseEvent): boolean {
	if (tag === "") return true;
	const tags = cause.payload.tags;
	return Array.isArray(tags) && tags.includes(tag);
}

/**
 * Walks the remembered cause chain of an event, starting at the direct cause
 * (hop 1), and gives the first remembered event with the wanted id and tag,
 * at most `depth` hops up. A hop the runner forgot stops the walk: the chain
 * is remembered no further.
 */
function walkCauseChain(
	test: BindingTest,
	event: ClientEvent,
	causeRecall?: CauseRecall
): CauseEvent | undefined {
	if (causeRecall === undefined) return undefined;
	let sequence = event.cause;
	for (let hop = 0; sequence !== undefined && hop < test.depth; hop += 1) {
		const remembered = causeRecall(sequence);
		if (remembered === undefined) return undefined;
		if (remembered.id === test.value && holdsCauseTag(test.tag, remembered)) {
			return remembered;
		}
		sequence = remembered.cause;
	}
	return undefined;
}

/** The cause one `caused_by` test matches: the direct cause, or a walked ancestor. */
function causeOfTest(
	test: BindingTest,
	event: ClientEvent,
	causeRecall?: CauseRecall
): CauseEvent | undefined {
	return test.ancestor ? walkCauseChain(test, event, causeRecall) : event.causeEvent;
}

/**
 * The cause the params of a case read: the match of its first `caused_by` test
 * that is not negated, so a negated one never feeds a param (the validator says
 * the same). A case with no such test keeps the direct cause.
 */
function causeOfCase(
	bindingCase: BindingCase,
	event: ClientEvent,
	causeRecall?: CauseRecall
): CauseEvent | undefined {
	for (const test of bindingCase.tests) {
		if (test.test !== "caused_by" || test.negate) continue;
		return causeOfTest(test, event, causeRecall);
	}
	return event.causeEvent;
}

function holdsTest(
	test: BindingTest,
	event: ClientEvent,
	viewer: Viewer,
	causeRecall?: CauseRecall
): boolean {
	const value = test.actor
		? event.actor
		: test.streak !== ""
			? streakValueOf(event, test.streak, test.key, test.keyField)
			: event.payload[test.field];
	switch (test.test) {
		case "equals":
			return value !== undefined && value === test.value;
		case "in":
			return value !== undefined && test.values.includes(value);
		case "exists":
			return value !== undefined;
		case "has_tag": {
			const tags = event.payload.tags;
			return Array.isArray(tags) && tags.includes(test.tag);
		}
		case "relation":
			return holdsRelation(test, event, viewer);
		case "caused_by": {
			const cause = causeOfTest(test, event, causeRecall);
			if (cause === undefined || cause.id !== test.value) return false;
			return holdsCauseTag(test.tag, cause);
		}
		case "gt":
			return typeof value === "number" && typeof test.value === "number" && value > test.value;
		case "gte":
			return typeof value === "number" && typeof test.value === "number" && value >= test.value;
		case "lt":
			return typeof value === "number" && typeof test.value === "number" && value < test.value;
		case "lte":
			return typeof value === "number" && typeof test.value === "number" && value <= test.value;
		default:
			return false;
	}
}

function caseApplies(
	binding: BindingCase,
	event: ClientEvent,
	viewer: Viewer,
	causeRecall?: CauseRecall
): boolean {
	return binding.tests.every((test) => {
		if (test.test === "unknown") return false;
		return holdsTest(test, event, viewer, causeRecall) !== test.negate;
	});
}

function resolvePayloadValue(value: unknown, payload: Record<string, unknown>): unknown {
	if (typeof value === "string" && value.includes(PAYLOAD_TARGET_PREFIX)) {
		return value.replace(/\$payload\.([A-Za-z0-9_]+)/g, (match, key: string) => {
			const resolved = payload[key];
			return typeof resolved === "string" || typeof resolved === "number"
				? String(resolved)
				: match;
		});
	}
	if (Array.isArray(value)) return value.map((item) => resolvePayloadValue(item, payload));
	if (value !== null && typeof value === "object") {
		const out: Record<string, unknown> = {};
		for (const [key, item] of Object.entries(value)) {
			out[key] = resolvePayloadValue(item, payload);
		}
		return out;
	}
	return value;
}

function resolveStepTarget(
	step: AnimationStep,
	event: ClientEvent,
	bindingId: string
): AnimationStep | null {
	let target = step.target;
	if (target.startsWith(PAYLOAD_TARGET_PREFIX)) {
		const value = event.payload[target.slice(PAYLOAD_TARGET_PREFIX.length)];
		if (typeof value !== "string" && typeof value !== "number") return null;
		target = String(value);
	} else if (target.includes(PAYLOAD_TARGET_PREFIX)) {
		target = String(resolvePayloadValue(target, event.payload));
	}

	let payload =
		step.payload === undefined
			? undefined
			: (resolvePayloadValue(step.payload, event.payload) as Record<string, unknown>);
	if (step.op === "emitSound" && payload !== undefined) {
		const sound = payload.sound;
		if (typeof sound === "string") {
			payload = { ...payload, sound: qualifySound(bindingId, sound) };
		}
	}
	return { ...step, target, ...(payload === undefined ? {} : { payload }) };
}

function resolveBeats(
	beats: AnimationBeat[],
	event: ClientEvent,
	bindingId: string
): AnimationBeat[] {
	const resolved: AnimationBeat[] = [];
	for (const beat of beats) {
		const steps = beat
			.map((step) => resolveStepTarget(step, event, bindingId))
			.filter((step): step is AnimationStep => step !== null);
		if (steps.length > 0) resolved.push(steps);
	}
	return resolved;
}

function paramValue(
	source: ParamSource,
	event: ClientEvent,
	cause: CauseEvent | undefined,
	resolveCard?: CardResolver
): string | number | undefined {
	if (source.kind === "value") return source.value;
	if (source.kind === "actor") {
		return event.actor === undefined ? undefined : escapeLogText(event.actor);
	}
	if (source.kind === "unusable") return undefined;
	if (source.kind === "streak") {
		const streakValue = streakValueOf(event, source.streak, source.key, source.keyField);
		if (typeof streakValue === "number") return streakValue;
		if (typeof streakValue === "string") return escapeLogText(streakValue);
		return undefined;
	}
	const payload = source.fromCause ? cause?.payload : event.payload;
	const value = payload?.[source.field];
	if (source.cardPart !== undefined) {
		if (typeof value !== "number" || !isCardBits(value)) return undefined;
		const card = resolveCard?.(value);
		const part = card?.[source.cardPart];
		return part === undefined ? undefined : escapeLogText(part);
	}
	if (typeof value === "number") return value;
	if (typeof value === "string") return escapeLogText(value);
	if (typeof value === "boolean") return String(value);
	return undefined;
}

function fallbackValue(spec: ParamSpec): string | number | undefined {
	return typeof spec.defaultValue === "string"
		? escapeLogText(spec.defaultValue)
		: spec.defaultValue;
}

function buildLine(
	log: NonNullable<BindingCase["log"]>,
	bindingId: string,
	glossary: string | null,
	event: ClientEvent,
	cause: CauseEvent | undefined,
	resolveCard?: CardResolver
): LogLine {
	const key = log.variants[stableIndex(event.sequence, bindingId, log.variants.length)]!;
	const params: Record<string, string | number> = {};
	for (const [name, source] of Object.entries(log.params)) {
		const value = paramValue(source, event, cause, resolveCard) ?? fallbackValue(source);
		if (value !== undefined) params[name] = value;
	}
	if (glossary !== null) params.glossary = glossary;
	return { kind: "log", key, params, tier: LOG_TIER };
}

/**
 * Evaluates the bindings of one client event for one viewer. Every case whose
 * tests all hold gives one output, in file order. With `select: "first"`
 * only the first matching case gives an output. An event with no binding
 * gives nothing. `causeRecall` is the runner memory: it lets a `caused_by`
 * test with `ancestor` walk the chain of causes, and `cause` read
 * the matched event instead of the direct cause.
 */
/**
 * A dotless `sound` names a cue of the binding's own mod, so it is
 * qualified with the binding namespace. A dotted id is a core id and is never
 * qualified; a `:` is impossible in a cue id and is left for the player to
 * treat as unknown.
 */
export function qualifySound(bindingId: string, sound: string): string {
	if (sound.includes(".") || sound.includes(":")) return sound;
	const separator = bindingId.indexOf(":");
	if (separator <= 0) return sound;
	return `${bindingId.slice(0, separator)}:${sound}`;
}

export function presentEvent(
	registry: BindingRegistry,
	event: ClientEvent,
	viewer: Viewer,
	resolveCard?: CardResolver,
	causeRecall?: CauseRecall
): PresentationOutput[] {
	const outputs: PresentationOutput[] = [];
	for (const binding of registry.forEvent(event.id)) {
		for (const bindingCase of binding.cases) {
			if (!caseApplies(bindingCase, event, viewer, causeRecall)) continue;
			const cause = causeOfCase(bindingCase, event, causeRecall);
			outputs.push({
				bindingId: binding.id,
				beats: resolveBeats(bindingCase.beats, event, binding.id),
				sounds: bindingCase.sounds.map((cue) => ({
					...cue,
					sound: qualifySound(binding.id, cue.sound)
				})),
				line: bindingCase.log
					? buildLine(bindingCase.log, binding.id, bindingCase.glossary, event, cause, resolveCard)
					: null,
				glossary: bindingCase.glossary
			});
			if (binding.select === "first") break;
		}
	}
	return outputs;
}

/** The bindings of the match that runs now; the `defs` packet fills it. */
export const bindingRegistry = new BindingRegistry();
