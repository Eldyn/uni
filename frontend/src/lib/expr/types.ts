// INFO: the pure value model of `uni_expr`, shared by the lexer, parser,
// checker and evaluator. It mirrors `include/match/expr/types.hpp` and
// `value.hpp`; nothing here touches the DOM, Svelte or three.

export const Type = {
	Bool: "bool",
	Int: "int",
	Float: "float",
	String: "string",
	MemberSet: "member_set",
	Seat: "seat",
	SeatSet: "seat_set",
	Card: "card",
	CardSet: "card_set",
	Match: "match",
	Settings: "settings",
	Rule: "rule"
} as const;

export type Type = (typeof Type)[keyof typeof Type];

export interface VariableInfo {
	type: Type;
	optional: boolean;
}

export interface Schema {
	seatProperties: Map<string, Type>;
	cardProperties: Map<string, Type>;
	matchProperties: Map<string, Type>;
	settings: Map<string, Type>;
	cardSlots: Map<string, Type>;
	variables: Map<string, VariableInfo>;
}

export function createSchema(): Schema {
	return {
		seatProperties: new Map(),
		cardProperties: new Map(),
		matchProperties: new Map(),
		settings: new Map(),
		cardSlots: new Map(),
		variables: new Map()
	};
}

// INFO: the property table of an entity, or undefined for a value that carries
// no properties of its own (a rule, a number, a set).
export function propertiesOf(schema: Schema, entity: Type): Map<string, Type> | undefined {
	switch (entity) {
		case Type.Seat:
			return schema.seatProperties;
		case Type.Card:
			return schema.cardProperties;
		case Type.Match:
			return schema.matchProperties;
		case Type.Settings:
			return schema.settings;
		default:
			return undefined;
	}
}

// INFO: a card carries its slots next to its properties; every other entity
// only has the one map.
export function propertyTypeOf(schema: Schema, entity: Type, key: string): Type | undefined {
	const properties = propertiesOf(schema, entity);
	if (properties === undefined) return undefined;
	const property = properties.get(key);
	if (property !== undefined) return property;
	if (entity === Type.Card) return schema.cardSlots.get(key);
	return undefined;
}

// INFO: the user-facing spelling of a type, shared by every diagnostic that
// names one.
export function typeName(type: Type): string {
	return type;
}

// INFO: the type names a schema may declare; one table so the loader and its
// suggestions cannot drift apart.
export const TYPE_NAMES: ReadonlyArray<readonly [string, Type]> = [
	["bool", Type.Bool],
	["int", Type.Int],
	["float", Type.Float],
	["string", Type.String],
	["member_set", Type.MemberSet],
	["seat", Type.Seat],
	["seat_set", Type.SeatSet],
	["card", Type.Card],
	["card_set", Type.CardSet]
];

export function typeFromName(name: string): Type | undefined {
	for (const [text, type] of TYPE_NAMES) {
		if (text === name) return type;
	}
	return undefined;
}

// INFO: the static type a selector name denotes. A set selector is always a
// vector of entities; a single selector is one entity.
export function selectorType(selector: string): Type | undefined {
	if (
		selector === "self" ||
		selector === "target" ||
		selector === "attacker" ||
		selector === "next" ||
		selector === "prev" ||
		selector === "rand" ||
		selector === "rand_all"
	) {
		return Type.Seat;
	}
	if (selector === "all" || selector === "others") return Type.SeatSet;
	if (selector === "match") return Type.Match;
	if (selector === "settings") return Type.Settings;
	return undefined;
}

// INFO: a seat, card, the match or the settings, identified by its kind and a
// stable per-kind number; ordered by (kind, id).
export interface EntityRef {
	kind: Type;
	id: number;
}

export type LiteralValue = boolean | bigint | number | string;

// INFO: the value an expression evaluates to. Ints are BigInt so the whole
// int64 range is exact; entity sets keep selector order, member sets are
// unordered like the C++ std::set.
export type Value =
	| { kind: "bool"; value: boolean }
	| { kind: "int"; value: bigint }
	| { kind: "float"; value: number }
	| { kind: "string"; value: string }
	| { kind: "member_set"; value: Set<string> }
	| { kind: "entity"; value: EntityRef }
	| { kind: "entity_set"; value: EntityRef[] };

export function boolValue(value: boolean): Value {
	return { kind: "bool", value };
}

export function intValue(value: bigint): Value {
	return { kind: "int", value };
}

export function floatValue(value: number): Value {
	return { kind: "float", value };
}

export function stringValue(value: string): Value {
	return { kind: "string", value };
}

export function memberSetValue(value: Iterable<string>): Value {
	return { kind: "member_set", value: new Set(value) };
}

export function entityValue(value: EntityRef): Value {
	return { kind: "entity", value };
}

export function entitySetValue(value: readonly EntityRef[]): Value {
	return { kind: "entity_set", value: [...value] };
}
