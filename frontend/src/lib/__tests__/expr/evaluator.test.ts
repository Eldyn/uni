import { describe, expect, it } from "vitest";
import { evaluate } from "$lib/expr/evaluator";
import type { EvalContext, EvalError, EvalResult } from "$lib/expr/evaluator";
import { parseExpression } from "$lib/expr/parser";
import type { Node } from "$lib/expr/parser";
import { parseCondition, evaluateCondition } from "$lib/expr/condition";
import { countNodes } from "$lib/expr/parser";
import { FakeContext, entitySetValue, intValue, memberSetValue, floatValue } from "./support";
import { Type } from "$lib/expr/types";
import type { Value } from "$lib/expr/types";

function parse(source: string): Node {
	const parsed = parseExpression(source);
	expect(parsed.error, source).toBeUndefined();
	const root = parsed.root;
	if (root === undefined) throw new Error(`expected a tree for ${source}`);
	return root;
}

function valueOf(source: string, context: EvalContext): Value {
	const result = evaluate(parse(source), context);
	expect(isValue(result), source).toBe(true);
	return result as Value;
}

function errorOf(source: string, context: EvalContext): EvalError {
	const result = evaluate(parse(source), context);
	expect("code" in result, source).toBe(true);
	return result as EvalError;
}

function isValue(result: EvalResult): boolean {
	return "kind" in result;
}

function intOf(value: Value): bigint {
	expect(value.kind).toBe("int");
	return value.kind === "int" ? value.value : 0n;
}

function floatOf(value: Value): number {
	expect(value.kind).toBe("float");
	return value.kind === "float" ? value.value : 0;
}

function boolOf(value: Value): boolean {
	expect(value.kind).toBe("bool");
	return value.kind === "bool" ? value.value : false;
}

function repeatedAddition(repetitions: number): string {
	let source = "1";
	for (let index = 0; index < repetitions; index += 1) source += " + 1";
	return source;
}

describe("expr evaluator", () => {
	it("arithmetic follows precedence and int division truncates", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("1 + 2 * 3", context))).toBe(7n);
		expect(intOf(valueOf("7 / 2", context))).toBe(3n);
		expect(intOf(valueOf("-7 / 2", context))).toBe(-3n);
		expect(floatOf(valueOf("7.0 / 2", context))).toBe(3.5);
		expect(intOf(valueOf("10 % 3", context))).toBe(1n);
	});

	it("a tree over the node budget is rejected", () => {
		const context = new FakeContext();
		const root = parse(repeatedAddition(128));
		expect(countNodes(root)).toBe(257);
		const result = evaluate(root, context);
		expect("code" in result).toBe(true);
		if ("code" in result) expect(result.code).toBe("expression_too_large");
	});

	it("a tree at the node budget still evaluates", () => {
		const context = new FakeContext();
		const root = parse(repeatedAddition(127));
		expect(countNodes(root)).toBe(255);
		expect(intOf(valueOf(repeatedAddition(127), context))).toBe(128n);
	});

	it("division by zero on a zero hand", () => {
		const context = new FakeContext();
		context.hands[0] = 0n;
		expect(errorOf("@self.hand_size / @next.hand_size", context).code).toBe("division_by_zero");
	});

	it("integer overflow is reported, not wrapped", () => {
		const context = new FakeContext();
		expect(errorOf("9223372036854775807 + 1", context).code).toBe("integer_overflow");
	});

	it("float zero divisor and overflow", () => {
		const context = new FakeContext();
		expect(errorOf("0.0 / 0.0", context).code).toBe("division_by_zero");
		const huge = "1" + "0".repeat(308) + ".0";
		expect(errorOf(huge + " * 10.0", context).code).toBe("float_overflow");
	});

	it("float NaN without division", () => {
		const context = new FakeContext();
		context.variables.set("x", floatValue(Number.NaN));
		expect(errorOf("$x + 0.0", context).code).toBe("not_a_number");
		expect(errorOf("-$x", context).code).toBe("not_a_number");
		expect(errorOf("$x * 1.0", context).code).toBe("not_a_number");
	});

	it("logical operators short-circuit", () => {
		const context = new FakeContext();
		expect(boolOf(valueOf("false && $nope.x > 1", context))).toBe(false);
		expect(boolOf(valueOf("true || $nope.x", context))).toBe(true);
	});

	it("unbound variables and their guards", () => {
		const context = new FakeContext();
		expect(errorOf("$nope", context).code).toBe("unbound_variable");
		expect(boolOf(valueOf("defined($nope)", context))).toBe(false);
		expect(intOf(valueOf("default($nope, 3)", context))).toBe(3n);
	});

	it("string equality and seat property comparison", () => {
		const context = new FakeContext();
		expect(boolOf(valueOf("'a' == 'a'", context))).toBe(true);
		expect(boolOf(valueOf("@next.hand_size > 1", context))).toBe(true);
	});

	it("an unbound selector reports empty_selector", () => {
		const context = new FakeContext();
		context.unboundNext = true;
		expect(errorOf("@next.hand_size", context).code).toBe("empty_selector");
	});

	it("int min overflow cases", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("-9223372036854775807 - 1", context))).toBe(-(2n ** 63n));
		expect(errorOf("(-9223372036854775807 - 1) / -1", context).code).toBe("integer_overflow");
		expect(errorOf("(-9223372036854775807 - 1) % -1", context).code).toBe("integer_overflow");
		expect(errorOf("-(-9223372036854775807 - 1)", context).code).toBe("integer_overflow");
		expect(errorOf("10 % 0", context).code).toBe("division_by_zero");
	});

	it("type mismatch paths", () => {
		const context = new FakeContext();
		expect(errorOf("1.0 % 2", context).code).toBe("type_mismatch");
		expect(errorOf("!1", context).code).toBe("type_mismatch");
		expect(errorOf("1 && true", context).code).toBe("type_mismatch");
		expect(errorOf("1 + 'a'", context).code).toBe("type_mismatch");
		expect(errorOf("1 == 'a'", context).code).toBe("type_mismatch");
		expect(errorOf("@all.hand_size", context).code).toBe("type_mismatch");
	});

	it("a property read on a number is a type mismatch", () => {
		const context = new FakeContext();
		expect(errorOf("1.x", context).code).toBe("type_mismatch");
	});

	it("an unknown property is reported", () => {
		const context = new FakeContext();
		expect(errorOf("@self.nope", context).code).toBe("unknown_property");
	});

	it("bound variable reads and guards", () => {
		const context = new FakeContext();
		context.variables.set("x", intValue(7n));
		expect(intOf(valueOf("$x", context))).toBe(7n);
		expect(boolOf(valueOf("defined($x)", context))).toBe(true);
		expect(intOf(valueOf("default($x, 9)", context))).toBe(7n);
	});

	it("if evaluates only the taken branch", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("if(true, 1, $nope.x)", context))).toBe(1n);
		expect(intOf(valueOf("if(false, $nope.x, 2)", context))).toBe(2n);
	});

	it("string ordering is unsupported and member sets compare as sets", () => {
		const context = new FakeContext();
		expect(errorOf("'a' < 'b'", context).code).toBe("type_mismatch");
		context.variables.set("a", memberSetValue(["x", "y"]));
		context.variables.set("b", memberSetValue(["y", "x"]));
		expect(boolOf(valueOf("$a == $b", context))).toBe(true);
		expect(boolOf(valueOf("$a != $b", context))).toBe(false);
	});

	it("value names describe a seat set", () => {
		const context = new FakeContext();
		const error = errorOf("1 == @all", context);
		expect(error.code).toBe("type_mismatch");
		expect(error.message).toContain("seat set");
	});

	it("has_tag and status_magnitude name their string argument", () => {
		const context = new FakeContext();
		context.variables.set("played", { kind: "entity", value: context.playedCard });
		expect(errorOf("has_tag($played, 1)", context).message).toContain("has_tag needs a string tag");
		expect(errorOf("status_magnitude(@next, 1)", context).message).toContain(
			"status_magnitude needs a string status"
		);
	});

	it("rounding a not a number reports not_a_number", () => {
		const context = new FakeContext();
		context.variables.set("x", floatValue(Number.NaN));
		expect(errorOf("floor($x)", context).code).toBe("not_a_number");
		expect(errorOf("ceil($x)", context).code).toBe("not_a_number");
		expect(errorOf("round($x)", context).code).toBe("not_a_number");
	});

	it("a NaN operand in min, max or clamp is not a number", () => {
		const context = new FakeContext();
		context.variables.set("nan", floatValue(Number.NaN));
		expect(errorOf("min($nan, 1.0)", context).code).toBe("not_a_number");
		expect(errorOf("min(1.0, $nan)", context).code).toBe("not_a_number");
		expect(errorOf("max($nan, 1.0)", context).code).toBe("not_a_number");
		expect(errorOf("max(1.0, $nan)", context).code).toBe("not_a_number");
		expect(errorOf("clamp($nan, 1.0, 2.0)", context).code).toBe("not_a_number");
		expect(errorOf("clamp(5.0, $nan, 10.0)", context).code).toBe("not_a_number");
	});

	it("a set function condition names its bad type", () => {
		const context = new FakeContext();
		const error = errorOf("count(@all, 1 + 1)", context);
		expect(error.code).toBe("type_mismatch");
		expect(error.message).toContain("condition must be a boolean, got int");
	});

	it("logical evaluation of the right side when needed", () => {
		const context = new FakeContext();
		expect(errorOf("true && $nope", context).code).toBe("unbound_variable");
		expect(boolOf(valueOf("false && $nope", context))).toBe(false);
	});

	it("a chained comparison is a type mismatch", () => {
		const context = new FakeContext();
		expect(errorOf("1 < 2 < 3", context).code).toBe("type_mismatch");
	});

	it("negation of true", () => {
		const context = new FakeContext();
		expect(boolOf(valueOf("!true", context))).toBe(false);
	});

	it("a large int comparison is exact", () => {
		const context = new FakeContext();
		expect(boolOf(valueOf("9007199254740993 == 9007199254740992", context))).toBe(false);
		expect(boolOf(valueOf("9007199254740992 < 9007199254740993", context))).toBe(true);
	});

	it("min, max and clamp follow the checker numeric type", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("min(3, 2)", context))).toBe(2n);
		expect(intOf(valueOf("max(3, 2)", context))).toBe(3n);
		expect(intOf(valueOf("min(3, 1, 2)", context))).toBe(1n);
		expect(floatOf(valueOf("min(1, 2.0)", context))).toBe(1.0);
		expect(floatOf(valueOf("max(1, 2.0)", context))).toBe(2.0);
		expect(floatOf(valueOf("min(2.0, 1)", context))).toBe(1.0);
		expect(intOf(valueOf("clamp(2, 1, 3)", context))).toBe(2n);
		expect(intOf(valueOf("clamp(5, 1, 3)", context))).toBe(3n);
		expect(intOf(valueOf("clamp(0, 1, 3)", context))).toBe(1n);
		expect(floatOf(valueOf("clamp(5, 1, 3.0)", context))).toBe(3.0);
		expect(floatOf(valueOf("clamp(0, 1.0, 3)", context))).toBe(1.0);
	});

	it("abs, floor, ceil and round cover ints, floats and overflow", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("abs(-5)", context))).toBe(5n);
		expect(intOf(valueOf("abs(5)", context))).toBe(5n);
		expect(floatOf(valueOf("abs(-5.5)", context))).toBe(5.5);
		expect(errorOf("abs(-9223372036854775807 - 1)", context).code).toBe("integer_overflow");
		expect(intOf(valueOf("floor(2.7)", context))).toBe(2n);
		expect(intOf(valueOf("floor(-2.1)", context))).toBe(-3n);
		expect(intOf(valueOf("ceil(2.1)", context))).toBe(3n);
		expect(intOf(valueOf("ceil(-2.9)", context))).toBe(-2n);
		expect(intOf(valueOf("round(2.5)", context))).toBe(3n);
		expect(intOf(valueOf("round(-2.5)", context))).toBe(-3n);
		expect(intOf(valueOf("floor(7)", context))).toBe(7n);
	});

	it("float to int conversion bounds are checked", () => {
		const context = new FakeContext();
		expect(errorOf("floor(9223372036854775808.0)", context).code).toBe("integer_overflow");
		expect(intOf(valueOf("floor(-9223372036854775808.0)", context))).toBe(-(2n ** 63n));
		expect(intOf(valueOf("ceil(-9223372036854775809.0)", context))).toBe(-(2n ** 63n));
	});
});

function conditionOf(value: unknown, context: EvalContext): EvalResult {
	const parsed = parseCondition(value, "test", "/when");
	expect(parsed.condition).toBeDefined();
	if (parsed.condition === undefined) throw new Error("expected a parsed condition");
	return evaluateCondition(parsed.condition, context);
}

function conditionValueOf(value: unknown, context: EvalContext): Value {
	const result = conditionOf(value, context);
	expect(isValue(result)).toBe(true);
	return result as Value;
}

describe("expr sets", () => {
	it("set functions over the four seats", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("count(@all[hand_size > 3])", context))).toBe(2n);
		expect(intOf(valueOf("count(@others, hand_size == 1)", context))).toBe(0n);
		expect(boolOf(valueOf("any(@all, hand_size == 1)", context))).toBe(true);
		expect(boolOf(valueOf("all(@all, hand_size > 0)", context))).toBe(true);
		expect(intOf(valueOf("sum(@all, hand_size)", context))).toBe(12n);
	});

	it("member sets share and compare as sets", () => {
		const context = new FakeContext();
		context.variables.set("played", { kind: "entity", value: context.playedCard });
		const sharesSource = "shares($played.color, @match.uni:active_color)";
		const equalSource = "$played.color == @match.uni:active_color";
		expect(boolOf(valueOf(sharesSource, context))).toBe(true);
		expect(boolOf(valueOf(equalSource, context))).toBe(false);
		context.matchColors = new Set(["uni:red", "uni:blue"]);
		expect(boolOf(valueOf(equalSource, context))).toBe(true);
		context.matchColors = new Set(["uni:green"]);
		expect(boolOf(valueOf(sharesSource, context))).toBe(false);
	});

	it("contains and has_tag follow the context", () => {
		const context = new FakeContext();
		context.variables.set("played", { kind: "entity", value: context.playedCard });
		expect(boolOf(valueOf("contains(@self.hand, $played)", context))).toBe(true);
		expect(boolOf(valueOf("has_tag($played, 'uni:wild')", context))).toBe(true);
		expect(boolOf(valueOf("has_tag($played, 'uni:calm')", context))).toBe(false);
		context.handCards = [{ kind: Type.Card, id: 7 }];
		expect(boolOf(valueOf("contains(@self.hand, $played)", context))).toBe(false);
	});

	it("status_magnitude, random and the rand selector", () => {
		const context = new FakeContext();
		context.statusMagnitudes.set("uni:draw_debt", 3n);
		expect(intOf(valueOf("status_magnitude(@next, 'uni:draw_debt')", context))).toBe(3n);
		context.randomQueue.push(4n);
		expect(intOf(valueOf("random(1, 6)", context))).toBe(4n);
		context.randEntity = { kind: Type.Seat, id: 1 };
		const value = valueOf("@rand", context);
		expect(value.kind).toBe("entity");
		if (value.kind === "entity") expect(value.value.id).toBe(1);
	});

	it("evaluate_condition groups combine and short-circuit", () => {
		const context = new FakeContext();
		expect(
			boolOf(
				conditionValueOf({ all_of: ["defined($responder)", "$responder.hand_size > 0"] }, context)
			)
		).toBe(false);
		expect(boolOf(conditionValueOf({ none_of: ["false", "false"] }, context))).toBe(true);
		expect(boolOf(conditionValueOf({ any_of: ["false", "true"] }, context))).toBe(true);
	});

	it("runtime errors in set functions", () => {
		const context = new FakeContext();
		expect(errorOf("count(@all[hand_size > $missing])", context).code).toBe("unbound_variable");

		const empty = new FakeContext();
		empty.unboundNext = true;
		const noSeats = "@others[hand_size > 100]";
		expect(intOf(valueOf(`sum(${noSeats}, hand_size)`, empty))).toBe(0n);
		expect(boolOf(valueOf(`any(${noSeats}, hand_size > 0)`, empty))).toBe(false);
		expect(boolOf(valueOf(`all(${noSeats}, hand_size > 0)`, empty))).toBe(true);
		expect(errorOf("sum(@all, @next.hand_size)", empty).code).toBe("empty_selector");
	});

	it("a root condition leaf must evaluate to bool", () => {
		const context = new FakeContext();
		const leaf = conditionOf("1 + 1", context);
		expect("code" in leaf).toBe(true);
		if ("code" in leaf) expect(leaf.code).toBe("type_mismatch");
	});

	it("condition leaf errors are returned and groups short-circuit", () => {
		const context = new FakeContext();
		const leaf = conditionOf("$missing", context);
		expect("code" in leaf).toBe(true);
		if ("code" in leaf) expect(leaf.code).toBe("unbound_variable");

		expect(boolOf(conditionValueOf({ all_of: ["false", "$missing"] }, context))).toBe(false);
		expect(boolOf(conditionValueOf({ any_of: ["true", "$missing"] }, context))).toBe(true);
	});

	it("contains over a member set is a subset test", () => {
		const context = new FakeContext();
		context.variables.set("colors", memberSetValue(["uni:red", "uni:blue"]));
		context.variables.set("choice", memberSetValue(["uni:red"]));
		context.variables.set("empty", memberSetValue([]));
		expect(boolOf(valueOf("contains($colors, $choice)", context))).toBe(true);
		expect(boolOf(valueOf("contains($colors, $empty)", context))).toBe(true);
		context.variables.set("choice", memberSetValue(["uni:green"]));
		expect(boolOf(valueOf("contains($colors, $choice)", context))).toBe(false);
		expect(errorOf("contains($colors, 1)", context).code).toBe("type_mismatch");
	});

	it("count and any over a member set", () => {
		const context = new FakeContext();
		context.variables.set("colors", memberSetValue(["uni:red", "uni:blue"]));
		context.variables.set("empty", memberSetValue([]));
		expect(intOf(valueOf("count($colors)", context))).toBe(2n);
		expect(boolOf(valueOf("any($colors)", context))).toBe(true);
		expect(intOf(valueOf("count($empty)", context))).toBe(0n);
		expect(boolOf(valueOf("any($empty)", context))).toBe(false);
		expect(errorOf("all($colors, true)", context).code).toBe("type_mismatch");
		expect(errorOf("sum($colors, 1)", context).code).toBe("type_mismatch");
	});

	it("an empty selector as a single entity argument is reported", () => {
		const context = new FakeContext();
		context.unboundNext = true;
		expect(errorOf("status_magnitude(@next, 'uni:draw_debt')", context).code).toBe(
			"empty_selector"
		);
		expect(errorOf("has_tag(@next, 'uni:wild')", context).code).toBe("empty_selector");
		expect(errorOf("contains(@self.hand, @next)", context).code).toBe("empty_selector");
	});

	it("a filter keeps self and nested filters correct", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("count(@all[hand_size > @self.hand_size])", context))).toBe(3n);
		const nested = "count(@all[hand_size > count(@all[hand_size < 3])])";
		expect(intOf(valueOf(nested, context))).toBe(2n);
	});

	it("a filter on an empty set selector is an empty set", () => {
		const context = new FakeContext();
		expect(intOf(valueOf("count(@others[hand_size > 100])", context))).toBe(0n);
	});

	it("seat sets compare as sets, not in context order", () => {
		const context = new FakeContext();
		context.variables.set(
			"seats",
			entitySetValue([
				{ kind: Type.Seat, id: 3 },
				{ kind: Type.Seat, id: 2 },
				{ kind: Type.Seat, id: 1 },
				{ kind: Type.Seat, id: 0 }
			])
		);
		expect(boolOf(valueOf("$seats == @all", context))).toBe(true);
		context.variables.set("seats", entitySetValue([{ kind: Type.Seat, id: 3 }]));
		expect(boolOf(valueOf("$seats == @all", context))).toBe(false);
	});

	it("an unbound single selector in a comparison is empty_selector", () => {
		const context = new FakeContext();
		context.unboundNext = true;
		expect(errorOf("@next == @self", context).code).toBe("empty_selector");
	});

	it("random rejects an empty range", () => {
		const context = new FakeContext();
		context.randomQueue.push(4n);
		expect(errorOf("random(6, 1)", context).code).toBe("invalid_range");
		expect(context.randomQueue).toHaveLength(1);
	});

	it("random draws one value per call", () => {
		const context = new FakeContext();
		context.randomQueue.push(4n);
		context.randomQueue.push(2n);
		expect(intOf(valueOf("random(1, 6) + random(1, 6)", context))).toBe(6n);
	});
});
