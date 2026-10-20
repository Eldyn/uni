import { describe, expect, it } from "vitest";
import { checkParsedExpression } from "$lib/expr/checker";
import { evaluate } from "$lib/expr/evaluator";
import type { EvalResult } from "$lib/expr/evaluator";
import { parseExpression } from "$lib/expr/parser";
import type { Node } from "$lib/expr/parser";
import { Type } from "$lib/expr/types";
import type { Schema, Value } from "$lib/expr/types";
import { FakeContext, intValue, makeTestSchema } from "./support";

function parse(source: string): Node {
	const parsed = parseExpression(source);
	expect(parsed.error).toBeUndefined();
	if (parsed.root === undefined) throw new Error("expected a tree");
	return parsed.root;
}

// INFO: checks and evaluates one parsed tree so the checker's widening hint on
// the tree reaches the evaluator, exactly as a real caller does.
function checkedValue(source: string, schema: Schema, context: FakeContext, expected: Type): Value {
	const root = parse(source);
	const checked = checkParsedExpression(root, schema, expected, "test", "/", {
		bound: new Set()
	});
	expect(checked.diagnostics).toEqual([]);
	const result = evaluate(root, context);
	expect("kind" in result).toBe(true);
	return result as Value;
}

describe("expr widen", () => {
	it("if widens an int branch to float", () => {
		const schema = makeTestSchema();
		const context = new FakeContext();
		const first = checkedValue("if(true, 1, 2.5) / 2", schema, context, Type.Float);
		expect(first.kind).toBe("float");
		if (first.kind === "float") expect(first.value).toBe(0.5);
		const second = checkedValue("if(false, 1, 2.5) / 2", schema, context, Type.Float);
		expect(second.kind).toBe("float");
		if (second.kind === "float") expect(second.value).toBe(1.25);
	});

	it("an int expression checked as float widens", () => {
		const schema = makeTestSchema();
		const context = new FakeContext();
		const value = checkedValue("1", schema, context, Type.Float);
		expect(value.kind).toBe("float");
		if (value.kind === "float") expect(value.value).toBe(1.0);
	});

	it("a recheck resets the widening flag", () => {
		const floatSchema = makeTestSchema();
		floatSchema.variables.set("value", { type: Type.Float, optional: false });
		const intSchema = makeTestSchema();
		intSchema.variables.set("value", { type: Type.Int, optional: false });

		const root = parse("if(true, $value, 1)");
		const checkedFloat = checkParsedExpression(root, floatSchema, undefined, "test", "/", {
			bound: new Set()
		});
		expect(checkedFloat.type).toBe(Type.Float);
		const checkedInt = checkParsedExpression(root, intSchema, undefined, "test", "/", {
			bound: new Set()
		});
		expect(checkedInt.type).toBe(Type.Int);

		const context = new FakeContext();
		context.variables.set("value", intValue(1n));
		const result: EvalResult = evaluate(root, context);
		expect("kind" in result).toBe(true);
		if ("kind" in result) expect(result.kind).toBe("int");
	});

	it("a sum of an empty float set is float zero", () => {
		const schema = makeTestSchema();
		const context = new FakeContext();
		const value = checkedValue("sum(@all[hand_size > 99], 1.5)", schema, context, Type.Float);
		expect(value.kind).toBe("float");
		if (value.kind === "float") expect(value.value).toBe(0.0);
	});

	it("default widens an int fallback to float", () => {
		const schema = makeTestSchema();
		schema.variables.set("ratio", { type: Type.Float, optional: true });
		const context = new FakeContext();
		const fallback = checkedValue("default($ratio, 1) / 2", schema, context, Type.Float);
		expect(fallback.kind).toBe("float");
		if (fallback.kind === "float") expect(fallback.value).toBe(0.5);
		context.variables.set("ratio", { kind: "float", value: 1.0 });
		const bound = checkedValue("default($ratio, 1) / 2", schema, context, Type.Float);
		expect(bound.kind).toBe("float");
		if (bound.kind === "float") expect(bound.value).toBe(0.5);
	});
});
