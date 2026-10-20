import { describe, expect, it } from "vitest";
import { checkExpression, checkParsedExpression } from "$lib/expr/checker";
import { formatDiagnostic } from "$lib/expr/diagnostic";
import { evaluate } from "$lib/expr/evaluator";
import { parseExpression } from "$lib/expr/parser";
import { loadSchema, parseSchemaJson } from "$lib/expr/schema";
import { Type, typeFromName } from "$lib/expr/types";
import type { Schema, Value } from "$lib/expr/types";
import { JsonWorld } from "./jsonWorld";

// The corpus and its schema live outside the Vite root, so they are read from
// disk through Node built-ins (same pattern as catalogueFile.test.ts).
const nodeModule = (name: string) => import(/* @vite-ignore */ `node:${name}`);
const { readFileSync } = await nodeModule("fs");
const { dirname, join, resolve } = await nodeModule("path");
const { fileURLToPath } = await nodeModule("url");

const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../../../..");

// INFO: the file label and pointer a corpus diagnostic is formatted with; the
// verifier's CLI uses the same pair.
const FILE = "<expression>";
const POINTER = "/";

const CASE_KEYS = ["name", "expression", "expected_type", "world", "expect"];
const EXPECT_KEYS = ["value", "error", "check_error"];
const MINIMUM_CORPUS_CASES = 190;

interface CorpusCase {
	name: string;
	expression: string;
	expected_type?: string;
	world?: unknown;
	expect: Record<string, unknown>;
}

function readScannedJson(path: string): unknown {
	const parsed = parseSchemaJson(readFileSync(path, "utf8"));
	expect(parsed, path).toBeDefined();
	if (parsed === undefined) throw new Error(`cannot parse ${path}`);
	expect(parsed.scan.duplicates, path).toEqual([]);
	expect(parsed.scan.nestedTooDeep, path).toBe(false);
	return parsed.value;
}

function loadCorpusSchema(): Schema {
	const value = readScannedJson(join(repoRoot, "tests/conformance/schema.json"));
	const result = loadSchema(value, "");
	expect(result.diagnostics).toEqual([]);
	if (result.schema === undefined) throw new Error("the corpus schema did not load");
	return result.schema;
}

const schema = loadCorpusSchema();
const corpus = readScannedJson(join(repoRoot, "tests/conformance/expressions.json")) as {
	cases: CorpusCase[];
};
const cases = corpus.cases;

function validateCase(item: CorpusCase): string {
	if (typeof item !== "object" || item === null || Array.isArray(item)) {
		return "the case must be an object";
	}
	for (const key of Object.keys(item)) {
		if (!CASE_KEYS.includes(key)) return `the case has the unknown key "${key}"`;
	}
	if (typeof item.name !== "string") return "the name must be a string";
	if (typeof item.expression !== "string") return "the expression must be a string";
	if (item.expected_type !== undefined && typeof item.expected_type !== "string") {
		return "expected_type must be a string";
	}
	if (item.world !== undefined && (typeof item.world !== "object" || item.world === null)) {
		return "world must be an object";
	}
	if (typeof item.expect !== "object" || item.expect === null) {
		return "the case needs an expect object";
	}
	for (const key of Object.keys(item.expect)) {
		if (!EXPECT_KEYS.includes(key)) return `the case has the unknown expect key "${key}"`;
	}
	const expectations = EXPECT_KEYS.filter((key) =>
		Object.prototype.hasOwnProperty.call(item.expect, key)
	);
	if (expectations.length !== 1) return "the case needs exactly one expectation";
	return "";
}

// INFO: checks the expression with the declared type and matches the verifier's
// formatted diagnostic exactly, so a check_error case also asserts any
// suggestion and cannot pass on a truncated message.
function runCheckError(source: string, expected: Type | undefined, checkError: unknown): string {
	if (typeof checkError !== "string") return "check_error must be a string";
	const result = checkExpression(source, schema, expected, FILE, POINTER);
	if (result.diagnostics.length === 0) return "expected a check error, got none";
	const message = formatDiagnostic(result.diagnostics[0]);
	const prefix = `${FILE}#${POINTER}: `;
	if (!message.startsWith(prefix)) {
		return `the diagnostic has no file and pointer prefix: ${message}`;
	}
	const text = message.slice(prefix.length);
	if (text !== checkError) return `the error "${text}" is not "${checkError}"`;
	return "";
}

// INFO: parses, checks and runs the expression, then matches the EvalError
// code. The checker's diagnostics are ignored because the case asserts the
// runtime error, but it still runs so the evaluator sees the widening hints.
function runRuntimeError(world: JsonWorld, source: string, error: unknown): string {
	if (typeof error !== "string") return "error must be a string";
	const parsed = parseExpression(source);
	if (parsed.error !== undefined) return `parse error: ${parsed.error.message}`;
	if (parsed.root === undefined) return "parse error: empty tree";
	checkParsedExpression(parsed.root, schema, undefined, FILE, POINTER, { bound: new Set() });
	const result = evaluate(parsed.root, world);
	if (!("code" in result)) return `expected the runtime error ${error}, got a value`;
	if (result.code !== error) return `expected the runtime error ${error}, got ${result.code}`;
	return "";
}

// INFO: checks the expression, runs it and compares the decoded value. The
// check and the run share one parsed tree so the checker's widening hint
// reaches the evaluator.
function runValue(
	source: string,
	expected: Type | undefined,
	world: JsonWorld,
	value: unknown
): string {
	const parsed = parseExpression(source);
	if (parsed.error !== undefined) return `parse error: ${parsed.error.message}`;
	if (parsed.root === undefined) return "parse error: empty tree";
	const checked = checkParsedExpression(parsed.root, schema, expected, FILE, POINTER, {
		bound: new Set()
	});
	if (checked.diagnostics.length > 0) {
		return `check error: ${formatDiagnostic(checked.diagnostics[0])}`;
	}
	if (checked.type === undefined) return "the checker returned no type";
	const result = evaluate(parsed.root, world);
	if ("code" in result) return `unexpected runtime error ${result.code}`;
	let wanted: Value;
	try {
		wanted = world.decode(checked.type, value);
	} catch (error) {
		return `expected value: ${(error as Error).message}`;
	}
	if (!valuesEqual(result, wanted)) return "the value does not match the expected value";
	return "";
}

function valuesEqual(left: Value, right: Value): boolean {
	if (left.kind !== right.kind) return false;
	switch (left.kind) {
		case "bool":
			return left.value === (right as typeof left).value;
		case "int":
			return left.value === (right as typeof left).value;
		case "float":
			return left.value === (right as typeof left).value;
		case "string":
			return left.value === (right as typeof left).value;
		case "member_set": {
			const other = (right as typeof left).value;
			if (left.value.size !== other.size) return false;
			for (const member of left.value) {
				if (!other.has(member)) return false;
			}
			return true;
		}
		case "entity": {
			const other = (right as typeof left).value;
			return left.value.kind === other.kind && left.value.id === other.id;
		}
		case "entity_set": {
			const other = (right as typeof left).value;
			if (left.value.length !== other.length) return false;
			return left.value.every(
				(entity, index) => entity.kind === other[index].kind && entity.id === other[index].id
			);
		}
	}
}

// INFO: runs one corpus case and returns an empty string on success, or a
// description of the mismatch.
function runCase(item: CorpusCase): string {
	const invalid = validateCase(item);
	if (invalid !== "") return invalid;
	const source = item.expression;

	let expected: Type | undefined;
	if (item.expected_type !== undefined) {
		expected = typeFromName(item.expected_type);
		if (expected === undefined) {
			return `unknown expected_type "${item.expected_type}"`;
		}
	}

	const world = new JsonWorld(schema, item.world ?? {});
	if (world.error !== "") return `world error: ${world.error}`;
	if (Object.prototype.hasOwnProperty.call(item.expect, "check_error")) {
		return runCheckError(source, expected, item.expect.check_error);
	}
	if (Object.prototype.hasOwnProperty.call(item.expect, "error")) {
		return runRuntimeError(world, source, item.expect.error);
	}
	if (Object.prototype.hasOwnProperty.call(item.expect, "value")) {
		return runValue(source, expected, world, item.expect.value);
	}
	return "the case has no expectation";
}

describe("expr conformance corpus", () => {
	it("holds at least the phase 1 minimum case count", () => {
		expect(Array.isArray(cases)).toBe(true);
		expect(cases.length).toBeGreaterThanOrEqual(MINIMUM_CORPUS_CASES);
	});

	it("rejects an unknown case key", () => {
		const item = {
			name: "a",
			expression: "1",
			expect: { value: 1 },
			extra: true
		} as unknown as CorpusCase;
		expect(validateCase(item)).not.toBe("");
	});

	it("rejects more than one expectation", () => {
		const item: CorpusCase = {
			name: "a",
			expression: "1",
			expect: { value: 1, error: "division_by_zero" }
		};
		expect(validateCase(item)).not.toBe("");
	});

	it("the world loader rejects an unknown world key", () => {
		const world = new JsonWorld(schema, { seat: 0 });
		expect(world.error).not.toBe("");
	});

	it("the world loader rejects an unknown seat key", () => {
		const world = new JsonWorld(schema, { seats: [{ nmae: "Ana" }] });
		expect(world.error).not.toBe("");
	});

	for (const item of cases) {
		it(item.name, () => {
			expect(runCase(item)).toBe("");
		});
	}
});
