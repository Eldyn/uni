import {
	Type,
	boolValue,
	createSchema,
	entitySetValue,
	entityValue,
	floatValue,
	intValue,
	memberSetValue,
	stringValue,
	typeName
} from "$lib/expr/types";
import type { EntityRef, Schema, Value } from "$lib/expr/types";
import type { EvalContext } from "$lib/expr/evaluator";

// INFO: the schema the expression tests share; it is small and hand written so
// a test failure points at the rule under test, not at a fixture. Mirrors
// `MakeTestSchema` in `tests/unit/expr_test_support.hpp`.
export function makeTestSchema(): Schema {
	const schema = createSchema();
	schema.seatProperties = new Map([
		["hand_size", Type.Int],
		["seat", Type.Int],
		["name", Type.String],
		["hand", Type.CardSet],
		["axe:stunned", Type.Bool]
	]);
	schema.cardProperties = new Map([["kind", Type.String]]);
	schema.cardSlots = new Map([
		["color", Type.MemberSet],
		["value", Type.MemberSet]
	]);
	schema.matchProperties = new Map([
		["turn", Type.Int],
		["top", Type.Card],
		["tree:growth", Type.Int],
		["uni:active_color", Type.MemberSet]
	]);
	schema.settings = new Map([["uni:window_ms", Type.Int]]);
	schema.variables = new Map([
		["played", { type: Type.Card, optional: false }],
		["responder", { type: Type.Seat, optional: true }],
		["choice", { type: Type.MemberSet, optional: true }],
		["rule", { type: Type.Rule, optional: false }]
	]);
	return schema;
}

// INFO: the four named seats of the FakeContext, in turn order.
export const kAna: EntityRef = { kind: Type.Seat, id: 0 };
export const kBo: EntityRef = { kind: Type.Seat, id: 1 };
export const kCy: EntityRef = { kind: Type.Seat, id: 2 };
export const kDi: EntityRef = { kind: Type.Seat, id: 3 };
export const kMatch: EntityRef = { kind: Type.Match, id: 0 };
export const kSettings: EntityRef = { kind: Type.Settings, id: 0 };

export function entityText(entity: EntityRef): string {
	if (entity.kind === Type.Seat) return `seat ${entity.id}`;
	return `${typeName(entity.kind)} ${entity.id}`;
}

export function valueText(value: Value): string {
	switch (value.kind) {
		case "bool":
			return value.value ? "true" : "false";
		case "int":
			return value.value.toString();
		case "float":
			return String(value.value);
		case "string":
			return `'${value.value}'`;
		default:
			return "value";
	}
}

// INFO: a deterministic EvalContext for the expression tests. Four named seats
// in turn order (Ana, Bo, Cy, Di); self is Di, so next is Ana and prev is Cy.
// `unboundNext` empties @next, `writeLog` records every write, and
// `randomQueue` scripts the values random pops. Di's hand holds `handCards`;
// `playedCard` carries `cardColors` and `cardTags`; the match reads
// `matchColors`; `statusMagnitudes` scripts status_magnitude; `randEntity`
// scripts what @rand resolves to.
export class FakeContext implements EvalContext {
	hands: bigint[] = [5n, 2n, 4n, 1n];
	unboundNext = false;
	writeLog: string[] = [];
	randomQueue: bigint[] = [];
	variables = new Map<string, Value>();

	playedCard: EntityRef = { kind: Type.Card, id: 0 };
	handCards: EntityRef[] = [this.playedCard];
	cardColors = new Set(["uni:red", "uni:blue"]);
	matchColors = new Set(["uni:red"]);
	cardTags = new Set(["uni:wild"]);
	statusMagnitudes = new Map<string, bigint>();
	randEntity: EntityRef = kBo;

	resolveSelector(name: string): EntityRef[] {
		if (name === "self") return [kDi];
		if (name === "next") return this.unboundNext ? [] : [kAna];
		if (name === "prev") return [kCy];
		if (name === "rand") return [this.randEntity];
		if (name === "all") return [kAna, kBo, kCy, kDi];
		if (name === "others") return [kAna, kBo, kCy];
		if (name === "match") return [kMatch];
		if (name === "settings") return [kSettings];
		return [];
	}

	readProperty(entity: EntityRef, key: string): Value | undefined {
		if (entity.kind === Type.Seat) {
			if (key === "hand_size" && entity.id < this.hands.length) {
				return intValue(this.hands[entity.id]);
			}
			if (key === "hand" && entity.id === kDi.id) return entitySetValue(this.handCards);
		}
		if (
			entity.kind === Type.Card &&
			entity.id === this.playedCard.id &&
			key === "color"
		) {
			return memberSetValue(this.cardColors);
		}
		if (entity.kind === Type.Match && key === "uni:active_color") {
			return memberSetValue(this.matchColors);
		}
		return undefined;
	}

	writeProperty(entity: EntityRef, key: string, value: Value): boolean {
		this.writeLog.push(`${key} = ${valueText(value)} on ${entityText(entity)}`);
		if (entity.kind === Type.Seat && key === "hand_size" && entity.id < this.hands.length) {
			if (value.kind === "int") this.hands[entity.id] = value.value;
		}
		return true;
	}

	getVariable(name: string): Value | undefined {
		return this.variables.get(name);
	}

	hasTag(entity: EntityRef, tag: string): boolean {
		if (entity.kind !== this.playedCard.kind || entity.id !== this.playedCard.id) return false;
		return this.cardTags.has(tag);
	}

	random(low: bigint, _high: bigint): bigint {
		return this.nextRandom(low);
	}

	statusMagnitude(_seat: EntityRef, status: string): bigint {
		return this.statusMagnitudes.get(status) ?? 0n;
	}

	private nextRandom(fallback: bigint): bigint {
		if (this.randomQueue.length === 0) return fallback;
		const value = this.randomQueue.shift();
		return value ?? fallback;
	}
}

export {
	boolValue,
	entitySetValue,
	entityValue,
	floatValue,
	intValue,
	memberSetValue,
	stringValue
};
