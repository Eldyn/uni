import { describe, expect, it } from "vitest";
import { lex } from "$lib/expr/lexer";
import type { TokenKind } from "$lib/expr/lexer";
import type { ParseError } from "$lib/expr/parser";

function requireError(error: ParseError | undefined): ParseError {
	expect(error).toBeDefined();
	if (error === undefined) throw new Error("expected a lexer error");
	return error;
}

describe("expr lexer", () => {
	it("selector with namespaced property", () => {
		const result = lex("@next.axe:stunned");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(4);
		expect(result.tokens[0].kind).toBe("selector");
		expect(result.tokens[0].text).toBe("next");
		expect(result.tokens[0].position).toBe(0);
		expect(result.tokens[1].kind).toBe("dot");
		expect(result.tokens[1].position).toBe(5);
		expect(result.tokens[2].kind).toBe("identifier");
		expect(result.tokens[2].text).toBe("axe:stunned");
		expect(result.tokens[2].position).toBe(6);
		expect(result.tokens[3].kind).toBe("end");
	});

	it("variable property comparison", () => {
		const result = lex("$responder.hand_size > 5");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(6);
		expect(result.tokens[0].kind).toBe("variable");
		expect(result.tokens[0].text).toBe("responder");
		expect(result.tokens[0].position).toBe(0);
		expect(result.tokens[1].kind).toBe("dot");
		expect(result.tokens[2].kind).toBe("identifier");
		expect(result.tokens[2].text).toBe("hand_size");
		expect(result.tokens[3].kind).toBe("operator");
		expect(result.tokens[3].text).toBe(">");
		expect(result.tokens[4].kind).toBe("number");
		expect(result.tokens[4].text).toBe("5");
		expect(result.tokens[5].kind).toBe("end");
	});

	it("string literal", () => {
		const result = lex("'uni:draw2'");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(2);
		expect(result.tokens[0].kind).toBe("string");
		expect(result.tokens[0].text).toBe("uni:draw2");
		expect(result.tokens[0].position).toBe(0);
		expect(result.tokens[1].kind).toBe("end");
	});

	it("float literal", () => {
		const result = lex("1.5");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(2);
		expect(result.tokens[0].kind).toBe("number");
		expect(result.tokens[0].text).toBe("1.5");
		expect(result.tokens[1].kind).toBe("end");
	});

	it("plain selector", () => {
		const result = lex("@rand_all");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(2);
		expect(result.tokens[0].kind).toBe("selector");
		expect(result.tokens[0].text).toBe("rand_all");
		expect(result.tokens[1].kind).toBe("end");
	});

	it("the ternary character is an error", () => {
		const error = requireError(lex("a ? b").error);
		expect(error.position).toBe(2);
		expect(error.message).toBe(
			"unexpected character '?'; there is no ternary operator, use if(condition, a, b)"
		);
	});

	it("an empty source is an error", () => {
		const error = requireError(lex("").error);
		expect(error.message).toBe("empty expression");
	});

	it("a bare prefix reports the start of the token", () => {
		const at = requireError(lex("@").error);
		expect(at.position).toBe(0);
		expect(at.message).toBe("unexpected character '@'");

		const dollar = requireError(lex("1 + $").error);
		expect(dollar.position).toBe(4);
		expect(dollar.message).toBe("unexpected character '$'");
	});

	it("a non-ASCII identifier is an error at its byte offset", () => {
		const result = requireError(lex("hand_síze").error);
		expect(result.position).toBe(6);
		expect(result.message).toBe("unexpected character; identifiers use lowercase ASCII snake_case");
	});

	it("an uppercase identifier is an error", () => {
		const error = requireError(lex("HandSize").error);
		expect(error.position).toBe(0);
		expect(error.message).toBe("unexpected character; identifiers use lowercase ASCII snake_case");
	});

	it("a number out of range is an error", () => {
		const error = requireError(lex("99999999999999999999").error);
		expect(error.position).toBe(0);
		expect(error.message).toBe("number out of range");
	});

	it("a float that underflows to zero is an error", () => {
		const error = requireError(lex(`0.${"0".repeat(400)}1`).error);
		expect(error.position).toBe(0);
		expect(error.message).toBe("number out of range");
	});

	it("multi-character operators", () => {
		const result = lex("== != <= >= && || += -= *=");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(10);
		const expected = ["==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*="];
		for (let index = 0; index < expected.length; index += 1) {
			expect(result.tokens[index].kind).toBe("operator");
			expect(result.tokens[index].text).toBe(expected[index]);
		}
		expect(result.tokens[result.tokens.length - 1].kind).toBe("end");
	});

	it("groups and single-character operators", () => {
		const result = lex("(-a[1>%2]==b, ., =)");
		expect(result.error).toBeUndefined();
		expect(result.tokens).toHaveLength(17);
		const kinds: TokenKind[] = [
			"left_paren",
			"operator",
			"identifier",
			"left_bracket",
			"number",
			"operator",
			"operator",
			"number",
			"right_bracket",
			"operator",
			"identifier",
			"comma",
			"dot",
			"comma",
			"operator",
			"right_paren",
			"end"
		];
		expect(result.tokens.map((token) => token.kind)).toEqual(kinds);
	});

	it("a trailing colon is an error", () => {
		const identifier = requireError(lex("a:").error);
		expect(identifier.position).toBe(1);
		expect(identifier.message).toBe("expected an identifier after ':'");

		const selector = requireError(lex("@next:").error);
		expect(selector.position).toBe(5);
		expect(selector.message).toBe("expected an identifier after ':'");
	});

	it("a colon without a following identifier is an error", () => {
		const space = requireError(lex("a: b").error);
		expect(space.position).toBe(1);
		expect(space.message).toBe("expected an identifier after ':'");

		const paren = requireError(lex("a:)").error);
		expect(paren.position).toBe(1);
		expect(paren.message).toBe("expected an identifier after ':'");
	});

	it("an unterminated string is an error", () => {
		const error = requireError(lex("'abc").error);
		expect(error.position).toBe(0);
		expect(error.message).toBe("unterminated string");
	});

	it("lone ampersand and pipe are errors", () => {
		const ampersand = requireError(lex("&").error);
		expect(ampersand.position).toBe(0);
		expect(ampersand.message).toBe("unexpected character '&'");

		const pipe = requireError(lex("|").error);
		expect(pipe.position).toBe(0);
		expect(pipe.message).toBe("unexpected character '|'");
	});

	it("integer boundary values", () => {
		const largest = lex("9223372036854775807");
		expect(largest.error).toBeUndefined();
		expect(largest.tokens).toHaveLength(2);
		expect(largest.tokens[0].kind).toBe("number");
		expect(largest.tokens[0].text).toBe("9223372036854775807");
		expect(largest.tokens[0].position).toBe(0);
		expect(largest.tokens[1].kind).toBe("end");

		const overflow = requireError(lex("9223372036854775808").error);
		expect(overflow.position).toBe(0);
		expect(overflow.message).toBe("number out of range");
	});

	it("number edge shapes", () => {
		const twoFractions = lex("1.2.3");
		expect(twoFractions.error).toBeUndefined();
		expect(twoFractions.tokens).toHaveLength(4);
		expect(twoFractions.tokens[0].kind).toBe("number");
		expect(twoFractions.tokens[0].text).toBe("1.2");
		expect(twoFractions.tokens[1].kind).toBe("dot");
		expect(twoFractions.tokens[2].kind).toBe("number");
		expect(twoFractions.tokens[2].text).toBe("3");
		expect(twoFractions.tokens[3].kind).toBe("end");

		const exponent = lex("1e5");
		expect(exponent.error).toBeUndefined();
		expect(exponent.tokens).toHaveLength(3);
		expect(exponent.tokens[0].kind).toBe("number");
		expect(exponent.tokens[0].text).toBe("1");
		expect(exponent.tokens[1].kind).toBe("identifier");
		expect(exponent.tokens[1].text).toBe("e5");
		expect(exponent.tokens[2].kind).toBe("end");

		const leadingDot = lex(".5");
		expect(leadingDot.error).toBeUndefined();
		expect(leadingDot.tokens).toHaveLength(3);
		expect(leadingDot.tokens[0].kind).toBe("dot");
		expect(leadingDot.tokens[1].kind).toBe("number");
		expect(leadingDot.tokens[1].text).toBe("5");
		expect(leadingDot.tokens[2].kind).toBe("end");

		const trailingDot = lex("5.");
		expect(trailingDot.error).toBeUndefined();
		expect(trailingDot.tokens).toHaveLength(3);
		expect(trailingDot.tokens[0].kind).toBe("number");
		expect(trailingDot.tokens[0].text).toBe("5");
		expect(trailingDot.tokens[1].kind).toBe("dot");
		expect(trailingDot.tokens[2].kind).toBe("end");
	});

	it("lone single-character operators", () => {
		for (const source of ["<", "!", "+", "*", "/"]) {
			const result = lex(source);
			expect(result.error, source).toBeUndefined();
			expect(result.tokens, source).toHaveLength(2);
			expect(result.tokens[0].kind, source).toBe("operator");
			expect(result.tokens[0].text, source).toBe(source);
			expect(result.tokens[1].kind, source).toBe("end");
		}
	});

	it("reports byte offsets, not UTF-16 offsets", () => {
		const error = requireError(lex("'é' + ?").error);
		expect(error.position).toBe(7);
		expect(error.message).toBe(
			"unexpected character '?'; there is no ternary operator, use if(condition, a, b)"
		);

		const identifier = requireError(lex("'é' + Hand").error);
		expect(identifier.position).toBe(7);
		expect(identifier.message).toBe(
			"unexpected character; identifiers use lowercase ASCII snake_case"
		);
	});

	it("keeps the text of a string literal that holds non-ASCII", () => {
		const result = lex("'héllo'");
		expect(result.error).toBeUndefined();
		expect(result.tokens[0].kind).toBe("string");
		expect(result.tokens[0].text).toBe("héllo");
	});
});
