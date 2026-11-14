// INFO: the JSON-backed EvalContext for the shared conformance corpus, a port
// of `JsonWorld` in `tests/unit/expr_test_support.hpp`. A property or variable
// is decoded with the schema type it fills, so a member set is an array of
// member names, a seat is a seat name, a card is an object with a name,
// properties and tags, and a card set is an array of those. A float may be the
// string "nan", "inf" or "-inf" because JSON has no such literals.

import {
	Type,
	boolValue,
	entitySetValue,
	entityValue,
	floatValue,
	intValue,
	memberSetValue,
	propertyTypeOf,
	stringValue,
	typeName
} from "$lib/expr/types";
import type { EntityRef, Schema, Value } from "$lib/expr/types";
import type { EvalContext } from "$lib/expr/evaluator";

const WORLD_KEYS = [
	"seats",
	"self",
	"target",
	"attacker",
	"match",
	"settings",
	"variables",
	"random"
];
const SEAT_KEYS = ["name", "properties", "tags"];

const MATCH_ENTITY: EntityRef = { kind: Type.Match, id: 0 };
const SETTINGS_ENTITY: EntityRef = { kind: Type.Settings, id: 0 };

const INT64_MIN = -(2n ** 63n);
const INT64_MAX = 2n ** 63n - 1n;

export class WorldError extends Error {}

function fail(message: string): never {
	throw new WorldError(message);
}

function isObject(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function requireObject(value: unknown, message: string): Record<string, unknown> {
	if (!isObject(value)) fail(message);
	return value;
}

function requireArray(value: unknown, message: string): unknown[] {
	if (!Array.isArray(value)) fail(message);
	return value;
}

function isInteger(value: unknown): value is number {
	return typeof value === "number" && Number.isInteger(value);
}

interface SeatData {
	name: string;
	properties: Map<string, Value>;
	tags: Set<string>;
}

interface CardData {
	name: string;
	properties: Map<string, Value>;
	tags: Set<string>;
}

export class JsonWorld implements EvalContext {
	private readonly schema: Schema;
	private errorMessage = "";
	private readonly seats: SeatData[] = [];
	private readonly seatNames = new Map<string, number>();
	private selfIndex = 0;
	private targetIndex: number | undefined;
	private attackerIndex: number | undefined;
	private readonly cards: CardData[] = [];
	private readonly cardIds = new Map<string, number>();
	private readonly matchProperties = new Map<string, Value>();
	private readonly settingsProperties = new Map<string, Value>();
	private readonly variables = new Map<string, Value>();
	private randomValues: bigint[] = [];

	constructor(schema: Schema, world: unknown) {
		this.schema = schema;
		try {
			this.load(world);
		} catch (error) {
			if (error instanceof WorldError) this.errorMessage = error.message;
			else throw error;
		}
	}

	get error(): string {
		return this.errorMessage;
	}

	resolveSelector(name: string): EntityRef[] {
		if (name === "match") return [MATCH_ENTITY];
		if (name === "settings") return [SETTINGS_ENTITY];
		if (this.seats.length === 0) return [];
		if (name === "self") return [this.seatRef(this.selfIndex)];
		if (name === "target") {
			return this.targetIndex === undefined ? [] : [this.seatRef(this.targetIndex)];
		}
		if (name === "attacker") {
			return this.attackerIndex === undefined ? [] : [this.seatRef(this.attackerIndex)];
		}
		if (name === "next") return [this.seatRef((this.selfIndex + 1) % this.seats.length)];
		if (name === "prev") {
			return [this.seatRef((this.selfIndex + this.seats.length - 1) % this.seats.length)];
		}
		if (name === "all") return this.seats.map((_seat, index) => this.seatRef(index));
		if (name === "others") {
			return this.seats
				.map((_seat, index) => this.seatRef(index))
				.filter((_seat, index) => index !== this.selfIndex);
		}
		if (name === "rand") return this.pickSeat(false);
		if (name === "rand_all") return this.pickSeat(true);
		return [];
	}

	readProperty(entity: EntityRef, key: string): Value | undefined {
		const properties = this.findProperties(entity);
		return properties?.get(key);
	}

	writeProperty(entity: EntityRef, key: string, value: Value): boolean {
		const properties = this.mutableProperties(entity);
		if (properties === undefined || !properties.has(key)) return false;
		properties.set(key, value);
		return true;
	}

	getVariable(name: string): Value | undefined {
		return this.variables.get(name);
	}

	hasTag(entity: EntityRef, tag: string): boolean {
		if (entity.kind === Type.Card && entity.id < this.cards.length) {
			return this.cards[entity.id].tags.has(tag);
		}
		return false;
	}

	random(low: bigint, high: bigint): bigint {
		return this.nextRandom(low, high);
	}

	statusMagnitude(seat: EntityRef, status: string): bigint {
		const properties = this.findProperties(seat);
		if (properties === undefined) return 0n;
		const value = properties.get(`status:${status}`);
		return value?.kind === "int" ? value.value : 0n;
	}

	// INFO: decodes a JSON value with the type the checker gave the expression;
	// the runner uses it to read the `expect.value` of a case.
	decode(type: Type, value: unknown): Value {
		switch (type) {
			case Type.Bool:
				return this.decodeBool(value);
			case Type.Int:
				return this.decodeInt(value);
			case Type.Float:
				return this.decodeFloat(value);
			case Type.String:
				return this.decodeString(value);
			case Type.MemberSet:
				return this.decodeMemberSet(value);
			case Type.Seat:
				return this.decodeSeat(value);
			case Type.SeatSet:
				return this.decodeSeatSet(value);
			case Type.Card:
				return this.decodeCard(value);
			case Type.CardSet:
				return this.decodeCardSet(value);
			default:
				return fail(`the world cannot hold a value of type ${typeName(type)}`);
		}
	}

	// INFO: decodes a JSON value without a declared type; used for a property
	// the schema does not declare.
	decodeNatural(value: unknown): Value {
		if (typeof value === "boolean") return boolValue(value);
		if (isInteger(value)) return intValue(BigInt(value));
		if (typeof value === "number") return floatValue(value);
		if (typeof value === "string") return stringValue(value);
		if (Array.isArray(value)) return this.decodeMemberSet(value);
		return fail("cannot decode the value");
	}

	private load(world: unknown): void {
		const worldObject = requireObject(world, "the world must be an object");
		for (const key of Object.keys(worldObject).sort()) {
			if (!WORLD_KEYS.includes(key)) fail(`unknown world key "${key}"`);
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "seats")) {
			this.loadSeats(worldObject.seats);
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "self")) {
			const index = worldObject.self;
			if (!isInteger(index)) fail("world.self must be a seat index");
			if (index < 0 || (this.seats.length > 0 && index >= this.seats.length)) {
				fail("world.self is out of range");
			}
			this.selfIndex = index;
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "target")) {
			const target = worldObject.target;
			if (typeof target === "string") {
				const found = this.seatNames.get(target);
				if (found === undefined) fail(`unknown seat "${target}"`);
				this.targetIndex = found;
			} else if (isInteger(target)) {
				if (target < 0 || (this.seats.length > 0 && target >= this.seats.length)) {
					fail("world.target is out of range");
				}
				this.targetIndex = target;
			} else {
				fail("world.target must be a seat name or index");
			}
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "attacker")) {
			const attacker = worldObject.attacker;
			if (typeof attacker === "string") {
				const found = this.seatNames.get(attacker);
				if (found === undefined) fail(`unknown seat "${attacker}"`);
				this.attackerIndex = found;
			} else if (isInteger(attacker)) {
				if (attacker < 0 || (this.seats.length > 0 && attacker >= this.seats.length)) {
					fail("world.attacker is out of range");
				}
				this.attackerIndex = attacker;
			} else {
				fail("world.attacker must be a seat name or index");
			}
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "match")) {
			this.decodeProperties(worldObject.match, Type.Match, this.matchProperties);
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "settings")) {
			this.decodeProperties(worldObject.settings, Type.Settings, this.settingsProperties);
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "variables")) {
			this.loadVariables(worldObject.variables);
		}
		if (Object.prototype.hasOwnProperty.call(worldObject, "random")) {
			const random = requireArray(worldObject.random, "world.random must be an array");
			for (const item of random) {
				if (!isInteger(item)) fail("world.random must hold ints");
				this.randomValues.push(BigInt(item));
			}
		}
	}

	private loadSeats(value: unknown): void {
		const seats = requireArray(value, "world.seats must be an array");
		for (const seatValue of seats) {
			const seat = requireObject(seatValue, "a seat must be an object");
			for (const key of Object.keys(seat).sort()) {
				if (!SEAT_KEYS.includes(key)) fail(`unknown seat key "${key}"`);
			}
			const data: SeatData = { name: "", properties: new Map(), tags: new Set() };
			if (Object.prototype.hasOwnProperty.call(seat, "name")) {
				if (typeof seat.name !== "string") fail("a seat name must be a string");
				data.name = seat.name;
			}
			if (Object.prototype.hasOwnProperty.call(seat, "properties")) {
				this.decodeProperties(seat.properties, Type.Seat, data.properties);
			}
			if (Object.prototype.hasOwnProperty.call(seat, "tags")) {
				this.decodeTags(seat.tags, data.tags);
			}
			this.seatNames.set(data.name, this.seats.length);
			this.seats.push(data);
		}
	}

	private loadVariables(value: unknown): void {
		const variables = requireObject(value, "world.variables must be an object");
		for (const name of Object.keys(variables).sort()) {
			const variable = this.schema.variables.get(name);
			if (variable === undefined) fail(`world variable $${name} is not in the schema`);
			this.variables.set(name, this.decode(variable.type, variables[name]));
		}
	}

	private decodeProperties(value: unknown, entity: Type, out: Map<string, Value>): void {
		const properties = requireObject(value, "properties must be an object");
		for (const key of Object.keys(properties).sort()) {
			const type = propertyTypeOf(this.schema, entity, key);
			out.set(
				key,
				type === undefined
					? this.decodeNatural(properties[key])
					: this.decode(type, properties[key])
			);
		}
	}

	private decodeTags(value: unknown, out: Set<string>): void {
		const tags = requireArray(value, "tags must be an array of strings");
		for (const item of tags) {
			if (typeof item !== "string") fail("tags must be an array of strings");
			out.add(item);
		}
	}

	private decodeBool(value: unknown): Value {
		if (typeof value !== "boolean") fail("expected a bool");
		return boolValue(value);
	}

	private decodeInt(value: unknown): Value {
		if (isInteger(value)) return intValue(BigInt(value));
		// INFO: an expected int outside +-2^53 is written as {"int": "<digits>"}
		// because JSON.parse cannot read it losslessly.
		if (isObject(value) && Object.keys(value).length === 1 && typeof value.int === "string") {
			const text = value.int;
			if (/^-?[0-9]+$/.test(text)) {
				const number = BigInt(text);
				if (number >= INT64_MIN && number <= INT64_MAX) return intValue(number);
			}
		}
		return fail('expected an int or {"int": "<decimal digits>"}');
	}

	private decodeFloat(value: unknown): Value {
		if (typeof value === "number") return floatValue(value);
		if (typeof value === "string") {
			if (value === "nan") return floatValue(Number.NaN);
			if (value === "inf") return floatValue(Number.POSITIVE_INFINITY);
			if (value === "-inf") return floatValue(Number.NEGATIVE_INFINITY);
		}
		return fail("expected a float");
	}

	private decodeString(value: unknown): Value {
		if (typeof value !== "string") fail("expected a string");
		return stringValue(value);
	}

	private decodeMemberSet(value: unknown): Value {
		const items = requireArray(value, "expected an array of member names");
		const members = new Set<string>();
		for (const item of items) {
			if (typeof item !== "string") fail("expected member names");
			members.add(item);
		}
		return memberSetValue(members);
	}

	private decodeSeat(value: unknown): Value {
		if (typeof value === "string") {
			const found = this.seatNames.get(value);
			if (found === undefined) fail(`unknown seat "${value}"`);
			return entityValue(this.seatRef(found));
		}
		if (isInteger(value)) {
			if (value < 0 || value >= this.seats.length) fail("seat index out of range");
			return entityValue(this.seatRef(value));
		}
		return fail("expected a seat name");
	}

	private decodeSeatSet(value: unknown): Value {
		const items = requireArray(value, "expected an array of seat names");
		const seats: EntityRef[] = [];
		for (const item of items) {
			const decoded = this.decodeSeat(item);
			if (decoded.kind === "entity") seats.push(decoded.value);
		}
		return entitySetValue(seats);
	}

	private decodeCard(value: unknown): Value {
		if (typeof value === "string") {
			return entityValue({ kind: Type.Card, id: this.internCard(value) });
		}
		const card = requireObject(value, "expected a card object");
		if (typeof card.name !== "string") fail("a card needs a name");
		const id = this.internCard(card.name);
		if (Object.prototype.hasOwnProperty.call(card, "properties")) {
			this.decodeProperties(card.properties, Type.Card, this.cards[id].properties);
		}
		if (Object.prototype.hasOwnProperty.call(card, "tags")) {
			this.decodeTags(card.tags, this.cards[id].tags);
		}
		return entityValue({ kind: Type.Card, id });
	}

	private decodeCardSet(value: unknown): Value {
		const items = requireArray(value, "expected an array of cards");
		const cards: EntityRef[] = [];
		for (const item of items) {
			const decoded = this.decodeCard(item);
			if (decoded.kind === "entity") cards.push(decoded.value);
		}
		return entitySetValue(cards);
	}

	private internCard(name: string): number {
		const found = this.cardIds.get(name);
		if (found !== undefined) return found;
		const id = this.cards.length;
		this.cardIds.set(name, id);
		this.cards.push({ name, properties: new Map(), tags: new Set() });
		return id;
	}

	private seatRef(index: number): EntityRef {
		return { kind: Type.Seat, id: index };
	}

	private pickSeat(includeSelf: boolean): EntityRef[] {
		const candidates: number[] = [];
		for (let index = 0; index < this.seats.length; index += 1) {
			if (includeSelf || index !== this.selfIndex) candidates.push(index);
		}
		if (candidates.length === 0) return [];
		const choice = this.nextRandom(0n, BigInt(candidates.length - 1));
		return [this.seatRef(candidates[Number(choice)])];
	}

	private nextRandom(low: bigint, high: bigint): bigint {
		if (this.randomValues.length === 0) return low;
		const value = this.randomValues.shift();
		if (value === undefined) return low;
		if (value < low || value > high) return low;
		return value;
	}

	private findProperties(entity: EntityRef): Map<string, Value> | undefined {
		if (entity.kind === Type.Seat && entity.id < this.seats.length) {
			return this.seats[entity.id].properties;
		}
		if (entity.kind === Type.Card && entity.id < this.cards.length) {
			return this.cards[entity.id].properties;
		}
		if (entity.kind === Type.Match) return this.matchProperties;
		if (entity.kind === Type.Settings) return this.settingsProperties;
		return undefined;
	}

	private mutableProperties(entity: EntityRef): Map<string, Value> | undefined {
		return this.findProperties(entity);
	}
}
