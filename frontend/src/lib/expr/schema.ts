// INFO: the schema loader, a port of `src/match/expr/schema_json.cpp`, plus a
// duplicate-key scan of the raw JSON text. The scan exists because JSON.parse
// keeps the last value of a repeated key, so a duplicate would otherwise be
// silently lost.

import type { Diagnostic } from "./diagnostic";
import { ROOT_POINTER, appendPointerToken, suggestClosest } from "./diagnostic";
import { TYPE_NAMES, Type, createSchema, typeFromName } from "./types";
import type { Schema } from "./types";

export const MAXIMUM_SCHEMA_DEPTH = 64;

export interface DuplicateKey {
	pointer: string;
	key: string;
}

export interface SchemaScan {
	duplicates: DuplicateKey[];
	duplicatesTruncated: boolean;
	nestedTooDeep: boolean;
}

const MAXIMUM_RECORDED_DUPLICATES = 64;

const ROOT_KEYS = [
	"seat_properties",
	"card_properties",
	"match_properties",
	"settings",
	"card_slots",
	"variables"
] as const;

const VARIABLE_KEYS = ["type", "optional"] as const;

class ScanAbort extends Error {}

class JsonScanner {
	constructor(
		private readonly text: string,
		private readonly scan: SchemaScan
	) {}

	private index = 0;

	run(): void {
		try {
			this.scanValue("", 1);
		} catch (error) {
			if (!(error instanceof ScanAbort)) throw error;
		}
	}

	private scanValue(pointer: string, depth: number): void {
		this.skipWhitespace();
		const character = this.text[this.index];
		if (character === "{") this.scanObject(pointer, depth);
		else if (character === "[") this.scanArray(pointer, depth);
		else if (character === '"') this.readString();
		else this.skipPrimitive();
	}

	private scanObject(pointer: string, depth: number): void {
		if (depth > MAXIMUM_SCHEMA_DEPTH) {
			this.scan.nestedTooDeep = true;
			throw new ScanAbort();
		}
		this.index += 1;
		this.skipWhitespace();
		if (this.text[this.index] === "}") {
			this.index += 1;
			return;
		}
		const objectPointer = pointer === "" ? ROOT_POINTER : pointer;
		const keys = new Set<string>();
		while (true) {
			this.skipWhitespace();
			const key = this.readString();
			if (keys.has(key)) this.recordDuplicate(objectPointer, key);
			else keys.add(key);
			this.skipWhitespace();
			if (this.text[this.index] !== ":") throw new Error("invalid JSON");
			this.index += 1;
			this.scanValue(appendPointerToken(pointer, key), depth + 1);
			this.skipWhitespace();
			const separator = this.text[this.index];
			this.index += 1;
			if (separator === "}") return;
			if (separator !== ",") throw new Error("invalid JSON");
		}
	}

	private scanArray(pointer: string, depth: number): void {
		if (depth > MAXIMUM_SCHEMA_DEPTH) {
			this.scan.nestedTooDeep = true;
			throw new ScanAbort();
		}
		this.index += 1;
		this.skipWhitespace();
		if (this.text[this.index] === "]") {
			this.index += 1;
			return;
		}
		let nextIndex = 0;
		while (true) {
			this.scanValue(appendPointerToken(pointer, String(nextIndex)), depth + 1);
			nextIndex += 1;
			this.skipWhitespace();
			const separator = this.text[this.index];
			this.index += 1;
			if (separator === "]") return;
			if (separator !== ",") throw new Error("invalid JSON");
		}
	}

	private readString(): string {
		const start = this.index;
		if (this.text[start] !== '"') throw new Error("invalid JSON");
		this.index += 1;
		while (this.index < this.text.length) {
			const character = this.text[this.index];
			if (character === "\\") {
				this.index += 2;
				continue;
			}
			this.index += 1;
			if (character === '"') {
				return JSON.parse(this.text.slice(start, this.index)) as string;
			}
		}
		throw new Error("invalid JSON");
	}

	private skipPrimitive(): void {
		while (this.index < this.text.length) {
			const character = this.text[this.index];
			if (
				character === "," ||
				character === "]" ||
				character === "}" ||
				character === " " ||
				character === "\t" ||
				character === "\n" ||
				character === "\r"
			) {
				return;
			}
			this.index += 1;
		}
	}

	private skipWhitespace(): void {
		while (this.index < this.text.length) {
			const character = this.text[this.index];
			if (character !== " " && character !== "\t" && character !== "\n" && character !== "\r") {
				return;
			}
			this.index += 1;
		}
	}

	private recordDuplicate(pointer: string, key: string): void {
		if (this.scan.duplicates.length >= MAXIMUM_RECORDED_DUPLICATES) {
			this.scan.duplicatesTruncated = true;
			return;
		}
		this.scan.duplicates.push({ pointer, key });
	}
}

export interface ScannedJson {
	value: unknown;
	scan: SchemaScan;
}

// INFO: parses `text` as JSON and records every key repeated inside one object;
// returns undefined when the text is not valid JSON.
export function parseSchemaJson(text: string): ScannedJson | undefined {
	let value: unknown;
	try {
		value = JSON.parse(text);
	} catch {
		return undefined;
	}
	const scan: SchemaScan = {
		duplicates: [],
		duplicatesTruncated: false,
		nestedTooDeep: false
	};
	new JsonScanner(text, scan).run();
	return { value, scan };
}

export interface SchemaLoadResult {
	schema?: Schema;
	diagnostics: Diagnostic[];
}

function isJsonObject(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function sortedKeys(object: Record<string, unknown>): string[] {
	return Object.keys(object).sort();
}

function isNameSegment(segment: string): boolean {
	if (segment.length === 0) return false;
	const first = segment[0];
	if (!((first >= "a" && first <= "z") || first === "_")) return false;
	for (const character of segment) {
		const lowercase = character >= "a" && character <= "z";
		const digit = character >= "0" && character <= "9";
		if (!lowercase && !digit && character !== "_") return false;
	}
	return true;
}

// INFO: a schema name is one segment, optionally namespaced as two segments
// joined by ':', so `axe:stunned` is valid and `Hand Size` is not.
function isValidName(name: string): boolean {
	const colon = name.indexOf(":");
	if (colon === -1) return isNameSegment(name);
	if (name.indexOf(":", colon + 1) !== -1) return false;
	return isNameSegment(name.slice(0, colon)) && isNameSegment(name.slice(colon + 1));
}

function suggestClosestType(name: string): string {
	return suggestClosest(
		name,
		TYPE_NAMES.map(([text]) => text)
	);
}

class SchemaLoader {
	private readonly schema = createSchema();
	private readonly diagnostics: Diagnostic[] = [];

	constructor(
		private readonly value: unknown,
		private readonly fileLabel: string,
		private readonly scan: SchemaScan
	) {}

	load(): SchemaLoadResult {
		this.addDuplicates();
		if (!isJsonObject(this.value)) {
			this.add(ROOT_POINTER, "the schema must be an object");
			return { diagnostics: this.diagnostics };
		}
		this.checkKeys(this.value, ROOT_POINTER, ROOT_KEYS);
		this.loadProperties("seat_properties", this.schema.seatProperties);
		this.loadProperties("card_properties", this.schema.cardProperties);
		this.loadProperties("match_properties", this.schema.matchProperties);
		this.loadProperties("settings", this.schema.settings);
		this.loadCardSlots();
		this.loadVariables();
		if (this.diagnostics.length > 0) return { diagnostics: this.diagnostics };
		return { schema: this.schema, diagnostics: this.diagnostics };
	}

	private add(pointer: string, message: string, suggestion = ""): void {
		this.diagnostics.push({ file: this.fileLabel, pointer, message, suggestion });
	}

	private addDuplicates(): void {
		for (const duplicate of this.scan.duplicates) {
			this.add(duplicate.pointer, `duplicate key "${duplicate.key}"`);
		}
		if (this.scan.duplicatesTruncated) {
			this.add(ROOT_POINTER, "more duplicate keys not shown");
		}
	}

	private checkKeys(
		object: Record<string, unknown>,
		pointer: string,
		allowed: readonly string[]
	): void {
		for (const key of sortedKeys(object)) {
			if (allowed.includes(key)) continue;
			this.add(
				appendPointerToken(pointer, key),
				`unknown key "${key}"`,
				suggestClosest(key, allowed)
			);
		}
	}

	private loadProperties(key: string, out: Map<string, Type>): void {
		const found = this.value as Record<string, unknown>;
		if (!Object.prototype.hasOwnProperty.call(found, key)) return;
		const value = found[key];
		const pointer = appendPointerToken(ROOT_POINTER, key);
		if (!isJsonObject(value)) {
			this.add(pointer, "must be an object");
			return;
		}
		for (const propertyKey of sortedKeys(value)) {
			const propertyPointer = appendPointerToken(pointer, propertyKey);
			if (!isValidName(propertyKey)) {
				this.add(propertyPointer, `invalid property name "${propertyKey}"`);
				continue;
			}
			const item = value[propertyKey];
			if (typeof item !== "string") {
				this.add(propertyPointer, "must be a type name");
				continue;
			}
			const type = typeFromName(item);
			if (type === undefined) {
				this.add(propertyPointer, `unknown type "${item}"`, suggestClosestType(item));
				continue;
			}
			out.set(propertyKey, type);
		}
	}

	private loadCardSlots(): void {
		const root = this.value as Record<string, unknown>;
		if (!Object.prototype.hasOwnProperty.call(root, "card_slots")) return;
		const value = root.card_slots;
		if (!Array.isArray(value)) {
			this.add(appendPointerToken(ROOT_POINTER, "card_slots"), "must be an array of names");
			return;
		}
		for (let index = 0; index < value.length; index += 1) {
			const pointer = appendPointerToken(
				appendPointerToken(ROOT_POINTER, "card_slots"),
				String(index)
			);
			const slot = value[index];
			if (typeof slot !== "string") {
				this.add(pointer, "must be a name");
				continue;
			}
			if (!isValidName(slot)) {
				this.add(pointer, `invalid slot name "${slot}"`);
				continue;
			}
			if (this.schema.cardSlots.has(slot)) {
				this.add(pointer, `duplicate slot "${slot}"`);
				continue;
			}
			if (this.schema.cardProperties.has(slot)) {
				this.add(pointer, `slot "${slot}" collides with a card property`);
				continue;
			}
			this.schema.cardSlots.set(slot, Type.MemberSet);
		}
	}

	private loadVariables(): void {
		const root = this.value as Record<string, unknown>;
		if (!Object.prototype.hasOwnProperty.call(root, "variables")) return;
		const value = root.variables;
		if (!isJsonObject(value)) {
			this.add(appendPointerToken(ROOT_POINTER, "variables"), "must be an object");
			return;
		}
		for (const name of sortedKeys(value)) {
			const pointer = appendPointerToken(appendPointerToken(ROOT_POINTER, "variables"), name);
			if (!isValidName(name)) {
				this.add(pointer, `invalid variable name "${name}"`);
				continue;
			}
			const definition = value[name];
			if (!isJsonObject(definition)) {
				this.add(pointer, "must be an object");
				continue;
			}
			this.checkKeys(definition, pointer, VARIABLE_KEYS);
			this.loadVariable(name, definition, pointer);
		}
	}

	private loadVariable(name: string, definition: Record<string, unknown>, pointer: string): void {
		const typePointer = appendPointerToken(pointer, "type");
		const type = definition.type;
		if (typeof type !== "string") {
			this.add(typePointer, "needs a type name");
			return;
		}
		const parsed = typeFromName(type);
		if (parsed === undefined) {
			this.add(typePointer, `unknown type "${type}"`, suggestClosestType(type));
			return;
		}
		let optional = false;
		if (Object.prototype.hasOwnProperty.call(definition, "optional")) {
			const optionalValue = definition.optional;
			if (typeof optionalValue !== "boolean") {
				this.add(appendPointerToken(pointer, "optional"), "must be a bool");
				return;
			}
			optional = optionalValue;
		}
		this.schema.variables.set(name, { type: parsed, optional });
	}
}

export function loadSchema(value: unknown, fileLabel: string, scan?: SchemaScan): SchemaLoadResult {
	const effectiveScan: SchemaScan = scan ?? {
		duplicates: [],
		duplicatesTruncated: false,
		nestedTooDeep: false
	};
	return new SchemaLoader(value, fileLabel, effectiveScan).load();
}
