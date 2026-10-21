import { describe, expect, it } from "vitest";
import {
	assignmentOperatorSymbol,
	countNodes,
	debugString,
	formatParseError,
	parseAssignment,
	parseExpression
} from "$lib/expr/parser";
import type { ParseError, ParseResult } from "$lib/expr/parser";

function requireError(error: ParseError | undefined): ParseError {
	expect(error).toBeDefined();
	if (error === undefined) throw new Error("expected a parse error");
	return error;
}

function requireRoot(result: ParseResult) {
	expect(result.error).toBeUndefined();
	expect(result.root).toBeDefined();
	if (result.root === undefined) throw new Error("expected a parse tree");
	return result.root;
}

function debug(source: string): string {
	return debugString(requireRoot(parseExpression(source)));
}

function repeatedAddition(repetitions: number): string {
	let source = "1";
	for (let index = 0; index < repetitions; index += 1) source += " + 1";
	return source;
}

describe("expr parser", () => {
	it("multiplication binds tighter than addition", () => {
		expect(debug("1 + 2 * 3")).toBe("(+ 1 (* 2 3))");
	});

	it("comparison binds tighter than logical and", () => {
		expect(debug("hand_size > 3 && $x")).toBe("(&& (> hand_size 3) $x)");
	});

	it("unary not over a call", () => {
		expect(debug("!defined($r)")).toBe("(! (call defined $r))");
	});

	it("selector with filter", () => {
		expect(debug("@all[hand_size > 3]")).toBe("(select all (> hand_size 3))");
	});

	it("property access on a selector and a variable", () => {
		expect(debug("@next.hand_size")).toBe("(prop (select next) hand_size)");
		expect(debug("$played.color")).toBe("(prop $played color)");
	});

	it("function call arguments", () => {
		expect(debug("if(a, 1, 2)")).toBe("(call if a 1 2)");
		expect(debug("count(@all, hand_size > 2)")).toBe("(call count (select all) (> hand_size 2))");
	});

	it("unary negation and literals", () => {
		expect(debug("-x")).toBe("(neg x)");
		expect(debug("true")).toBe("true");
		expect(debug("'uni:draw2'")).toBe("'uni:draw2'");
	});

	it("a missing operand reports the position after the operator", () => {
		const error = requireError(parseExpression("1 +").error);
		expect(error.position).toBe(3);
		expect(error.message).toBe("expected an expression after '+'");
	});

	it("an unclosed parenthesis is an error", () => {
		expect(requireError(parseExpression("(1 + 2").error).message).toBe("missing ')'");
	});

	it("count nodes counts every node", () => {
		expect(countNodes(requireRoot(parseExpression("1 + 2 * 3")))).toBe(5);
	});

	it("deep nesting is rejected without crashing", () => {
		const error = requireError(parseExpression("(".repeat(10000)).error);
		expect(error.message).toBe("expression is nested deeper than 64 levels");
	});

	it("a long postfix chain exceeds the depth limit", () => {
		let source = "@self";
		for (let index = 0; index < 300; index += 1) source += ".hand_size";
		const error = requireError(parseExpression(source).error);
		expect(error.message).toBe("expression is nested deeper than 64 levels");
	});

	it("binary operators are left associative", () => {
		expect(debug("1 - 2 - 3")).toBe("(- (- 1 2) 3)");
		expect(debug("-a * b")).toBe("(* (neg a) b)");
		expect(debug("a == b == c")).toBe("(== (== a b) c)");
	});

	it("trailing tokens are rejected at their position", () => {
		const first = requireError(parseExpression("1 2").error);
		expect(first.position).toBe(2);
		expect(first.message.startsWith("unexpected token")).toBe(true);

		const second = requireError(parseExpression("a b").error);
		expect(second.position).toBe(2);
		expect(second.message.startsWith("unexpected token")).toBe(true);

		const third = requireError(parseExpression("1)").error);
		expect(third.position).toBe(1);
		expect(third.message.startsWith("unexpected token")).toBe(true);
	});

	it("an empty call and a missing argument", () => {
		expect(debug("f()")).toBe("(call f)");
		expect(requireError(parseExpression("f(1,)").error).message).toBe("expected an expression");
	});

	it("an unclosed selector filter is an error", () => {
		expect(requireError(parseExpression("@all[").error).message).toBe("expected an expression");
		expect(requireError(parseExpression("@all[x > 3").error).message).toBe("missing ']'");
	});

	it("the node count is capped at the parse node limit", () => {
		expect(countNodes(requireRoot(parseExpression(repeatedAddition(300))))).toBe(601);

		const rejected = requireError(parseExpression(repeatedAddition(5000)).error);
		expect(rejected.message).toBe("expression is too large to parse (more than 4096 nodes)");
	});

	it("count nodes includes filters, arguments and properties", () => {
		expect(countNodes(requireRoot(parseExpression("count(@all[hand_size > 3])")))).toBe(5);
		expect(countNodes(requireRoot(parseExpression("$played.color")))).toBe(2);
	});

	it("an out-of-range number is rejected", () => {
		expect(requireError(parseExpression("99999999999999999999").error).message).toBe(
			"number out of range"
		);
	});

	it("formats a parse error with its byte offset", () => {
		const error = requireError(parseExpression("1 +").error);
		expect(formatParseError(error)).toBe("expected an expression after '+' (at offset 3)");
	});

	it("records byte positions on the tree", () => {
		const root = requireRoot(parseExpression("1 + 2"));
		expect(root.kind).toBe("binary");
		expect(root.position).toBe(0);
		expect(root.children[0].position).toBe(0);
		expect(root.children[1].position).toBe(4);
	});
});

describe("expr assignment parser", () => {
	it("sets a namespaced property to a boolean", () => {
		const result = parseAssignment("@next.axe:stunned = true");
		expect(result.error).toBeUndefined();
		const assignment = result.assignment;
		expect(assignment).toBeDefined();
		if (assignment === undefined) return;
		expect(debugString(assignment.target)).toBe("(prop (select next) axe:stunned)");
		expect(assignment.op).toBe("set");
		expect(debugString(assignment.value)).toBe("true");
	});

	it("adds to a property", () => {
		const result = parseAssignment("@match.tree:growth += 1");
		const assignment = result.assignment;
		expect(result.error).toBeUndefined();
		expect(assignment).toBeDefined();
		if (assignment === undefined) return;
		expect(debugString(assignment.target)).toBe("(prop (select match) tree:growth)");
		expect(assignment.op).toBe("add");
		expect(debugString(assignment.value)).toBe("1");
	});

	it("subtracts from and multiplies a property", () => {
		const subtracted = parseAssignment("@match.tree:growth -= 1");
		expect(subtracted.assignment?.op).toBe("subtract");
		expect(debugString(subtracted.assignment!.value)).toBe("1");

		const multiplied = parseAssignment("@match.tree:growth *= 2");
		expect(multiplied.assignment?.op).toBe("multiply");
		expect(debugString(multiplied.assignment!.value)).toBe("2");
	});

	it("a missing value points at the end of the source", () => {
		const error = requireError(parseAssignment("@a.b =").error);
		expect(error.position).toBe(6);
		expect(error.message).toBe("expected an expression");
	});

	it("trailing tokens after a value are rejected", () => {
		const error = requireError(parseAssignment("@a.b = 1 2").error);
		expect(error.position).toBe(9);
		expect(error.message).toBe("unexpected token");
	});

	it("selector, unary and binary targets are rejected", () => {
		const selector = requireError(parseAssignment("@next = 1").error);
		expect(selector.position).toBe(0);
		expect(selector.message).toBe("an assignment target must be a property");

		const unary = requireError(parseAssignment("-a = 1").error);
		expect(unary.position).toBe(0);
		expect(unary.message).toBe("an assignment target must be a property");

		const binary = requireError(parseAssignment("@a.x + 1 = 2").error);
		expect(binary.position).toBe(0);
		expect(binary.message).toBe("an assignment target must be a property");
	});

	it("a lexer error passes through the assignment parser", () => {
		const error = requireError(parseAssignment("@a.b = 'x").error);
		expect(error.position).toBe(7);
		expect(error.message).toBe("unterminated string");
	});

	it("a variable target is rejected", () => {
		expect(requireError(parseAssignment("$x = 1").error).message).toBe(
			"cannot assign to a variable; variables are immutable"
		);
	});

	it("a non-property target is rejected", () => {
		expect(requireError(parseAssignment("1 = 2").error).message).toBe(
			"an assignment target must be a property"
		);
	});

	it("a missing assignment operator is rejected", () => {
		expect(requireError(parseAssignment("@next.hand_size").error).message).toBe(
			"expected an assignment operator (=, +=, -=, *=)"
		);
	});

	it("names the binary operator of an assignment", () => {
		expect(assignmentOperatorSymbol("set")).toBe("=");
		expect(assignmentOperatorSymbol("add")).toBe("+");
		expect(assignmentOperatorSymbol("subtract")).toBe("-");
		expect(assignmentOperatorSymbol("multiply")).toBe("*");
	});
});
