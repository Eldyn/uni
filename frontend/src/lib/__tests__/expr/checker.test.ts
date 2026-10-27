import { describe, expect, it } from "vitest";
import { Type } from "$lib/expr/types";
import { checkAssignment, checkExpression } from "$lib/expr/checker";
import type { CheckResult, GuardState } from "$lib/expr/checker";
import { makeTestSchema } from "./support";

function check(source: string, expected?: Type): CheckResult {
	return checkExpression(source, makeTestSchema(), expected, "mods/a/rules/x.json", "/rule/when");
}

function checkWithGuard(source: string, bound: Set<string>, expected?: Type): CheckResult {
	const initial: GuardState = { bound };
	return checkExpression(
		source,
		makeTestSchema(),
		expected,
		"mods/a/rules/x.json",
		"/rule/when",
		initial
	);
}

function firstMessage(result: CheckResult): string {
	expect(result.diagnostics.length).toBeGreaterThan(0);
	return result.diagnostics[0].message;
}

function mentions(result: CheckResult, fragment: string): void {
	expect(firstMessage(result)).toContain(fragment);
}

const kUnboundResponder = "variable $responder may be unbound; guard it with defined($responder)";

function repeatedAddition(repetitions: number): string {
	let source = "1";
	for (let index = 0; index < repetitions; index += 1) source += " + 1";
	return source;
}

describe("expr checker", () => {
	it("arithmetic follows its operand types", () => {
		const seatProperty = check("@next.hand_size + 1");
		expect(seatProperty.diagnostics).toEqual([]);
		expect(seatProperty.type).toBe(Type.Int);

		expect(check("1 + 2.5").diagnostics).toEqual([]);
		expect(check("1 + 2.5").type).toBe(Type.Float);
		expect(check("7 / 2").diagnostics).toEqual([]);
		expect(check("7 / 2").type).toBe(Type.Int);
		expect(check("7.0 / 2").diagnostics).toEqual([]);
		expect(check("7.0 / 2").type).toBe(Type.Float);
		expect(check("10 % 3").diagnostics).toEqual([]);
		expect(check("10 % 3").type).toBe(Type.Int);
	});

	it("modulo takes two integers", () => {
		mentions(check("10.5 % 3"), "operator % needs ints");
	});

	it("an unknown property suggests the closest name", () => {
		const result = check("@next.hand_sze");
		mentions(result, 'unknown property "hand_sze" on seat');
		expect(result.diagnostics[0].suggestion).toBe("hand_size");
		expect(result.type).toBeUndefined();
	});

	it("reading a property of a seat set is an error", () => {
		mentions(
			check("@all.hand_size"),
			"selects many seats; use count(), any(), all(), sum() or a single-seat selector"
		);
	});

	it("an expected int rejects a float", () => {
		mentions(check("1.5", Type.Int), "expected int, got float (use floor(), ceil() or round())");
	});

	it("member sets compare by equality only", () => {
		const equal = check("$played.color == @match.uni:active_color");
		expect(equal.diagnostics).toEqual([]);
		expect(equal.type).toBe(Type.Bool);
		mentions(check("$played.color < @match.uni:active_color"), "operator < needs numbers");
	});

	it("an ordered comparison rejects strings", () => {
		mentions(check("'a' < 'b'"), "operator < needs numbers");
		mentions(check("'a' <= 'b'"), "operator <= needs numbers");
		mentions(check("'b' > 'a'"), "operator > needs numbers");
		mentions(check("'a' >= 1"), "operator >= needs numbers");
		mentions(check("'a' < $played.color"), "operator < needs numbers");

		const equal = check("'a' == 'b'");
		expect(equal.diagnostics).toEqual([]);
		expect(equal.type).toBe(Type.Bool);
	});

	it("an unknown variable and a bare name are errors", () => {
		mentions(check("$nope"), "unknown variable $nope");
		mentions(
			check("hand_size"),
			"bare name 'hand_size' is only valid inside [ ] or a set function condition"
		);
	});

	it("a filter over a seat set reads candidate properties", () => {
		const result = check("@all[hand_size > 3]");
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.SeatSet);
	});

	it("operators reject wrong operand types", () => {
		mentions(check("'a' + 1"), "operator + needs numbers");
		mentions(check("1 < 2 < 3"), "cannot compare bool with int");
	});

	it("division by zero is an error", () => {
		mentions(check("5 / 0"), "division by zero");
	});

	it("the node budget is 256 nodes", () => {
		mentions(check(repeatedAddition(128)), "expression has 257 nodes; the limit is 256");

		const atBudget = check(repeatedAddition(127));
		expect(atBudget.diagnostics).toEqual([]);
		expect(atBudget.type).toBe(Type.Int);
		expect(atBudget.nodeCount).toBe(255);
	});

	it("a parse error leaves the node count at zero", () => {
		expect(check("1 +").nodeCount).toBe(0);
		expect(check("").nodeCount).toBe(0);
	});

	it("an int is accepted where a float is expected", () => {
		const result = check("1", Type.Float);
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.Int);
	});

	it("an expected bool rejects an int", () => {
		mentions(check("1", Type.Bool), "expected bool, got int");
	});

	it("modulo by zero is an error", () => {
		mentions(check("5 % 0"), "division by zero");
	});

	it("equality between different types is an error", () => {
		mentions(check("1 == 'a'"), "operator == cannot compare int with string");
	});

	it("an unknown selector is reported", () => {
		mentions(check("@nope"), "unknown selector @nope");

		const nearMiss = check("@nex");
		expect(nearMiss.diagnostics[0].suggestion).toBe("next");
	});

	it("`@target` is a context seat selector", () => {
		const target = check("@target.hand_size");
		expect(target.diagnostics).toEqual([]);
		expect(target.type).toBe(Type.Int);

		const itself = check("@target", undefined);
		expect(itself.diagnostics).toEqual([]);
		expect(itself.type).toBe(Type.Seat);
	});

	it("a bare name in a filter must be a candidate property", () => {
		mentions(check("@all[nope]"), 'unknown property "nope" on seat');
	});

	it("reading a property of a member set is an error", () => {
		mentions(
			check("@match.uni:active_color.color"),
			"reading a property of a member set is not allowed; use count(), any(), all(), sum(), contains() or shares()"
		);
	});

	it("a rule has no properties", () => {
		mentions(check("$rule.turn"), "cannot read properties of a rule");
	});

	it("selectors have their documented types", () => {
		const others = check("@others");
		expect(others.diagnostics).toEqual([]);
		expect(others.type).toBe(Type.SeatSet);

		const randomSeat = check("@rand");
		expect(randomSeat.diagnostics).toEqual([]);
		expect(randomSeat.type).toBe(Type.Seat);
	});

	it("unary operators need their operand type", () => {
		mentions(check("-'a'"), "operator - needs numbers");
		mentions(check("!1"), "operator ! needs a boolean");
	});

	it("a property read needs an entity", () => {
		mentions(check("1.hand_size"), 'cannot read "hand_size" on a value of type int');
	});

	it("logical operators need booleans", () => {
		mentions(check("'a' && 1"), "operator && needs booleans");
		mentions(check("1 && 2"), "operator && needs booleans");
		mentions(check("@all && true"), "operator && needs booleans");
		mentions(check("'a' || 1"), "operator || needs booleans");
	});

	it("a filter must be a boolean condition", () => {
		mentions(check("@all[hand_size + 1]"), "filter must be a boolean condition, got int");
		mentions(check("@all['x']"), "filter must be a boolean condition, got string");
	});

	it("a guard does not narrow an earlier operand", () => {
		mentions(check("$responder.hand_size > 0 && defined($responder)"), kUnboundResponder);
	});

	it("if narrows only the branch its condition guards", () => {
		mentions(check("if(defined($responder), 0, $responder.hand_size)"), kUnboundResponder);

		const guarded = check("if(defined($responder), $responder.hand_size, 0)");
		expect(guarded.diagnostics).toEqual([]);
		expect(guarded.type).toBe(Type.Int);
	});

	it("negation and nesting follow the guard", () => {
		const negated = check("!defined($responder) || $responder.hand_size > 0");
		expect(negated.diagnostics).toEqual([]);
		expect(negated.type).toBe(Type.Bool);

		const doubled = check("!!defined($responder) && $responder.hand_size > 0");
		expect(doubled.diagnostics).toEqual([]);
		expect(doubled.type).toBe(Type.Bool);

		mentions(
			check("!(defined($responder) && true) && $responder.hand_size > 0"),
			kUnboundResponder
		);
	});

	it("a disjunction guards only its false branch", () => {
		mentions(check("defined($responder) || $responder.hand_size > 0"), kUnboundResponder);
	});

	it("default reads an optional variable without a guard", () => {
		const result = check("default($choice, @match.uni:active_color)");
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.MemberSet);
	});

	it("a guard reports the variables it binds", () => {
		const bound = check("defined($responder)");
		expect(bound.diagnostics).toEqual([]);
		expect(bound.boundWhenTrue.has("responder")).toBe(true);
		expect(bound.boundWhenFalse.size).toBe(0);

		const unbound = check("!defined($responder)");
		expect(unbound.diagnostics).toEqual([]);
		expect(unbound.boundWhenTrue.size).toBe(0);
		expect(unbound.boundWhenFalse.has("responder")).toBe(true);
	});

	it("a guard state supplies already bound variables", () => {
		const result = checkWithGuard("$responder.hand_size", new Set(["responder"]));
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.Int);
	});

	it("a guard binds an optional set variable", () => {
		const result = check("defined($choice) && count($choice) > 0");
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.Bool);
	});
});

describe("expr functions", () => {
	it("if widens its branch types", () => {
		const mixed = check("if(@next.hand_size > 2, 1, 2.5)");
		expect(mixed.diagnostics).toEqual([]);
		expect(mixed.type).toBe(Type.Float);

		mentions(check("if(1, 2, 3)"), "if needs a bool condition");
	});

	it("rounding and clamp keep the number kind", () => {
		const rounded = check("floor(2.5)");
		expect(rounded.diagnostics).toEqual([]);
		expect(rounded.type).toBe(Type.Int);

		const clamped = check("clamp(@next.hand_size, 0, 5)");
		expect(clamped.diagnostics).toEqual([]);
		expect(clamped.type).toBe(Type.Int);
	});

	it("set aggregations return their types", () => {
		const filtered = check("count(@all[hand_size > 3])");
		expect(filtered.diagnostics).toEqual([]);
		expect(filtered.type).toBe(Type.Int);

		const conditioned = check("count(@all, hand_size > 3)");
		expect(conditioned.diagnostics).toEqual([]);
		expect(conditioned.type).toBe(Type.Int);

		mentions(check("all(@all)"), "all needs a condition");

		const summed = check("sum(@all, hand_size)");
		expect(summed.diagnostics).toEqual([]);
		expect(summed.type).toBe(Type.Int);
	});

	it("member set aggregations take no condition", () => {
		const counted = check("count($played.color)");
		expect(counted.diagnostics).toEqual([]);
		expect(counted.type).toBe(Type.Int);

		const any = check("any($played.color)");
		expect(any.diagnostics).toEqual([]);
		expect(any.type).toBe(Type.Bool);

		mentions(
			check("count($played.color, true)"),
			"count needs a seat set or card set for a condition"
		);
		mentions(check("any($played.color, true)"), "any needs a seat set or card set for a condition");
		mentions(check("all($played.color, true)"), "all needs a seat set or card set for a condition");
		mentions(check("sum($played.color, 1)"), "sum needs a seat set or card set for a condition");
		mentions(check("all($played.color)"), "all needs a condition");
	});

	it("contains over a member set accepts a member set", () => {
		const subset = check("contains($played.color, @match.uni:active_color)");
		expect(subset.diagnostics).toEqual([]);
		expect(subset.type).toBe(Type.Bool);

		mentions(check("contains($played.color, 'uni:red')"), "contains needs a member_set");
	});

	it("default needs a fallback of the variable type", () => {
		mentions(check("default($responder, 1)"), "default needs a seat fallback for $responder");
	});

	it("membership and tags return bool", () => {
		const overlap = check("shares($played.color, @match.uni:active_color)");
		expect(overlap.diagnostics).toEqual([]);
		expect(overlap.type).toBe(Type.Bool);

		const tagged = check("has_tag($played, 'uni:wild')");
		expect(tagged.diagnostics).toEqual([]);
		expect(tagged.type).toBe(Type.Bool);
	});

	it("defined and default follow their arguments", () => {
		const bound = check("defined($responder)");
		expect(bound.diagnostics).toEqual([]);
		expect(bound.type).toBe(Type.Bool);

		mentions(check("defined(@next)"), "defined needs a $variable");

		const fallback = check("default($choice, @match.uni:active_color)");
		expect(fallback.diagnostics).toEqual([]);
		expect(fallback.type).toBe(Type.MemberSet);
	});

	it("status magnitude and random return int", () => {
		const magnitude = check("status_magnitude(@next, 'uni:draw_debt')");
		expect(magnitude.diagnostics).toEqual([]);
		expect(magnitude.type).toBe(Type.Int);

		const roll = check("random(1, 6)");
		expect(roll.diagnostics).toEqual([]);
		expect(roll.type).toBe(Type.Int);

		mentions(check("random(1)"), "random takes 2 arguments, got 1");
	});

	it("a literal random range needs low at most high", () => {
		const ordered = check("random(1, 6)");
		expect(ordered.diagnostics).toEqual([]);
		expect(ordered.type).toBe(Type.Int);

		const equal = check("random(3, 3)");
		expect(equal.diagnostics).toEqual([]);
		expect(equal.type).toBe(Type.Int);

		mentions(check("random(6, 1)"), "random needs low <= high");

		const computed = check("random(@next.hand_size, 6)");
		expect(computed.diagnostics).toEqual([]);
		expect(computed.type).toBe(Type.Int);
	});

	it("an unknown function is reported with a suggestion", () => {
		mentions(check("frobnicate(1)"), 'unknown function "frobnicate"');

		const nearMiss = check("rnadom(1, 2)");
		expect(nearMiss.diagnostics[0].suggestion).toBe("random");
	});

	it("function signature errors name their expectation", () => {
		mentions(check("count(1)"), "count needs a set");
		mentions(check("sum(@all, 'x')"), "sum needs a number expression");
		mentions(check("contains(@all, 1)"), "contains needs a seat for a seat_set");
		mentions(check("shares(1, 2)"), "shares needs member sets");
		mentions(check("has_tag(@next, 'x')"), "has_tag needs a card or a rule");
		mentions(check("if(true, 1, 'a')"), "if needs matching branch types");
		mentions(check("random(1.5, 2)"), "random needs ints");
		mentions(check("min(1)"), "min takes at least 2 arguments, got 1");
		mentions(check("clamp(1, 2)"), "clamp takes 3 arguments, got 2");
		mentions(check("status_magnitude(1, 'x')"), "status_magnitude needs a seat");
		mentions(check("abs('a')"), "abs needs numbers");
	});

	it("a ranged function reports the between arity", () => {
		mentions(check("count()"), "count takes between 1 and 2 arguments, got 0");
		mentions(check("count(@all, true, 1)"), "count takes between 1 and 2 arguments, got 3");
	});

	it("abs arity uses the singular argument", () => {
		mentions(check("abs(1, 2)"), "abs takes 1 argument, got 2");
	});

	it("a set function condition must be a boolean", () => {
		mentions(check("count(@all, hand_size + 1)"), "condition must be a boolean, got int");
	});

	it("membership and numeric functions accept their kinds", () => {
		const hand = check("contains(@next.hand, $played)");
		expect(hand.diagnostics).toEqual([]);
		expect(hand.type).toBe(Type.Bool);

		const seats = check("contains(@all, @next)");
		expect(seats.diagnostics).toEqual([]);
		expect(seats.type).toBe(Type.Bool);

		const colors = check(
			"contains(default($choice, @match.uni:active_color), @match.uni:active_color)"
		);
		expect(colors.diagnostics).toEqual([]);
		expect(colors.type).toBe(Type.Bool);

		const anyMatch = check("any(@all, hand_size > 3)");
		expect(anyMatch.diagnostics).toEqual([]);
		expect(anyMatch.type).toBe(Type.Bool);

		const minimum = check("min(1, 2)");
		expect(minimum.diagnostics).toEqual([]);
		expect(minimum.type).toBe(Type.Int);

		const maximum = check("max(1.5, 2)");
		expect(maximum.diagnostics).toEqual([]);
		expect(maximum.type).toBe(Type.Float);

		const absolute = check("abs(@next.hand_size)");
		expect(absolute.diagnostics).toEqual([]);
		expect(absolute.type).toBe(Type.Int);

		const ceiled = check("ceil(1.5)");
		expect(ceiled.diagnostics).toEqual([]);
		expect(ceiled.type).toBe(Type.Int);

		const rounded = check("round(@next.hand_size)");
		expect(rounded.diagnostics).toEqual([]);
		expect(rounded.type).toBe(Type.Int);
	});
});

describe("expr guards", () => {
	it("an unguarded optional variable is an error", () => {
		mentions(
			check("$responder.hand_size"),
			"variable $responder may be unbound; guard it with defined($responder)"
		);
	});

	it("a short-circuit guard binds its variable", () => {
		const conjunction = check("defined($responder) && $responder.hand_size > 0");
		expect(conjunction.diagnostics).toEqual([]);

		const disjunction = check("!defined($responder) || $responder.hand_size > 0");
		expect(disjunction.diagnostics).toEqual([]);
	});

	it("a true branch binds only within the operator that guards it", () => {
		mentions(
			check("defined($responder) || $responder.hand_size > 0"),
			"variable $responder may be unbound; guard it with defined($responder)"
		);
	});

	it("if guards its branches from its condition", () => {
		const result = check("if(defined($responder), $responder.hand_size, 0)");
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.Int);
	});

	it("default accepts an optional variable", () => {
		const result = check("default($responder, @self).hand_size");
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.Int);
	});

	it("an always defined variable needs no guard", () => {
		const result = check("$played.color");
		expect(result.diagnostics).toEqual([]);
		expect(result.type).toBe(Type.MemberSet);
	});

	it("a guarded set variable read checks but an unguarded one does not", () => {
		mentions(
			check("count($choice) > 0"),
			"variable $choice may be unbound; guard it with defined($choice)"
		);

		const guarded = check("defined($choice) && count($choice) > 0");
		expect(guarded.diagnostics).toEqual([]);
		expect(guarded.type).toBe(Type.Bool);
	});
});

describe("expr assignment checker", () => {
	function checkSet(source: string) {
		return checkAssignment(source, makeTestSchema(), "mods/a/rules/x.json", "/rule/steps/0/set");
	}

	function first(source: string): string {
		const diagnostics = checkSet(source);
		expect(diagnostics.length).toBeGreaterThan(0);
		return diagnostics[0].message;
	}

	it("a namespaced property accepts its declared type", () => {
		expect(checkSet("@next.axe:stunned = true")).toEqual([]);
	});

	it("the value must fit the property type", () => {
		expect(first("@next.axe:stunned = 1")).toBe("expected bool, got int");
	});

	it("a built-in property is read-only", () => {
		expect(first("@next.hand_size = 2")).toBe("built-in property hand_size is read-only");
	});

	it("a compound assignment rejects a float for an int", () => {
		expect(first("@match.tree:growth += 1.5")).toBe(
			"expected int, got float (use floor(), ceil() or round())"
		);
	});

	it("a compound assignment rejects a non-number property", () => {
		expect(first("@next.axe:stunned *= 1")).toBe("operator *= needs a number property");
		expect(first("@next.axe:stunned -= 1")).toBe("operator -= needs a number property");
	});

	it("an unknown property reports a suggestion", () => {
		const diagnostics = checkSet("@next.axe:stuned = true");
		expect(diagnostics[0].message).toBe('unknown property "axe:stuned" on seat');
		expect(diagnostics[0].suggestion).toBe("axe:stunned");
	});

	it("a value that reads an unguarded optional variable errors", () => {
		expect(first("@next.axe:stunned = $responder.hand_size > 0")).toBe(
			"variable $responder may be unbound; guard it with defined($responder)"
		);
	});

	it("a defined guard allows the optional variable", () => {
		expect(
			checkSet("@next.axe:stunned = if(defined($responder), $responder.hand_size > 0, false)")
		).toEqual([]);
	});

	it("an assignment over the node budget is an error", () => {
		expect(first("@match.tree:growth = " + repeatedAddition(128))).toContain("the limit is 256");
	});
});
