import { describe, expect, it } from "vitest";
import { formatDiagnostic } from "$lib/expr/diagnostic";
import type { Diagnostic } from "$lib/expr/diagnostic";
import { loadSchema, parseSchemaJson } from "$lib/expr/schema";
import type { SchemaScan } from "$lib/expr/schema";

const kFile = "mods/a/schema.json";

function loadDiagnostics(value: unknown): Diagnostic[] {
	return loadSchema(value, kFile).diagnostics;
}

function parseDiagnostics(text: string): Diagnostic[] {
	const parsed = parseSchemaJson(text);
	expect(parsed).toBeDefined();
	if (parsed === undefined) return [];
	return loadSchema(parsed.value, kFile, parsed.scan).diagnostics;
}

function repeatedProperty(repetitions: number): string {
	let text = '{"seat_properties":{';
	for (let index = 0; index < repetitions; index += 1) {
		text += index === 0 ? "" : ",";
		text += '"hand_size":"int"';
	}
	return text + "}}";
}

describe("expr schema loader", () => {
	it("a file with many repeated keys caps its diagnostics", () => {
		const text = repeatedProperty(100000);
		const started = Date.now();
		const parsed = parseSchemaJson(text);
		expect(parsed).toBeDefined();
		if (parsed === undefined) return;
		expect(parsed.scan.duplicates.length).toBe(64);
		expect(parsed.scan.duplicatesTruncated).toBe(true);
		const result = loadSchema(parsed.value, kFile, parsed.scan);
		expect(result.schema).toBeUndefined();
		expect(result.diagnostics.length).toBeLessThanOrEqual(65);
		expect(Date.now() - started).toBeLessThan(2000);
	});

	it("a duplicate card slot is reported at its pointer", () => {
		const diagnostics = parseDiagnostics('{"card_slots":["color","color"]}');
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('duplicate slot "color"');
		expect(diagnostics[0].pointer).toBe("/card_slots/1");
	});

	it("a card slot that shadows a card property is reported", () => {
		const diagnostics = parseDiagnostics(
			'{"card_properties":{"color":"member_set"},"card_slots":["color"]}'
		);
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('slot "color" collides with a card property');
		expect(diagnostics[0].pointer).toBe("/card_slots/0");
	});

	it("an invalid property name is reported", () => {
		const diagnostics = parseDiagnostics('{"seat_properties":{"Hand Size":"int"}}');
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('invalid property name "Hand Size"');
		expect(diagnostics[0].pointer).toBe("/seat_properties/Hand Size");
	});

	it("an invalid variable name is reported", () => {
		const diagnostics = parseDiagnostics('{"variables":{"Hand Size":{"type":"int"}}}');
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('invalid variable name "Hand Size"');
		expect(diagnostics[0].pointer).toBe("/variables/Hand Size");
	});

	it("an invalid card slot name is reported", () => {
		const diagnostics = parseDiagnostics('{"card_slots":["Hand Size"]}');
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('invalid slot name "Hand Size"');
		expect(diagnostics[0].pointer).toBe("/card_slots/0");
	});

	it("a namespaced name is accepted", () => {
		expect(
			parseDiagnostics(
				'{"seat_properties":{"axe:stunned":"bool"},"variables":{"axe:seen":{"type":"int"}}}'
			)
		).toEqual([]);
	});

	it("an unknown root key is reported at the child pointer", () => {
		const diagnostics = parseDiagnostics('{"seat_propertes":{}}');
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('unknown key "seat_propertes"');
		expect(diagnostics[0].pointer).toBe("/seat_propertes");
		expect(diagnostics[0].suggestion).toBe("seat_properties");
	});

	it("an unknown variable key is reported at the child pointer", () => {
		const diagnostics = parseDiagnostics(
			'{"variables":{"played":{"type":"int","optional_":true}}}'
		);
		expect(diagnostics).toHaveLength(1);
		expect(diagnostics[0].message).toBe('unknown key "optional_"');
		expect(diagnostics[0].pointer).toBe("/variables/played/optional_");
		expect(diagnostics[0].suggestion).toBe("optional");
	});

	it("a pointer escapes a slash and a tilde", () => {
		const root = parseDiagnostics('{"a/b":1}');
		expect(root).toHaveLength(1);
		expect(root[0].pointer).toBe("/a~1b");

		const property = parseDiagnostics('{"seat_properties":{"a/b~c":"int"}}');
		expect(property).toHaveLength(1);
		expect(property[0].message).toBe('invalid property name "a/b~c"');
		expect(property[0].pointer).toBe("/seat_properties/a~1b~0c");
	});

	it("formats a readable loader error", () => {
		const parsed = parseSchemaJson('{"seat_properties":{"hand_sze":"unt"}}');
		expect(parsed).toBeDefined();
		if (parsed === undefined) return;
		const result = loadSchema(parsed.value, "", parsed.scan);
		expect(result.schema).toBeUndefined();
		expect(formatDiagnostic(result.diagnostics[0])).toBe(
			'#/seat_properties/hand_sze: unknown type "unt" (did you mean "int")'
		);
	});

	it("rejects text that is not JSON", () => {
		expect(parseSchemaJson("{")).toBeUndefined();
	});

	it("records nested containers past the scan depth", () => {
		let text = "1";
		for (let level = 0; level < 70; level += 1) text = `[${text}]`;
		const parsed = parseSchemaJson(text);
		expect(parsed).toBeDefined();
		if (parsed === undefined) return;
		expect(parsed.scan.nestedTooDeep).toBe(true);
	});

	it("builds the corpus schema shape", () => {
		const parsed = parseSchemaJson(
			JSON.stringify({
				seat_properties: { hand_size: "int" },
				card_properties: { kind: "string" },
				card_slots: ["color"],
				variables: { played: { type: "card", optional: false } }
			})
		);
		expect(parsed).toBeDefined();
		if (parsed === undefined) return;
		const scan: SchemaScan = parsed.scan;
		const result = loadSchema(parsed.value, kFile, scan);
		expect(result.diagnostics).toEqual([]);
		expect(result.schema).toBeDefined();
	});
});
