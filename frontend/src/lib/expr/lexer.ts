// INFO: the `uni_expr` lexer, a port of `src/match/expr/lexer.cpp`. Token
// positions are BYTE offsets into the UTF-8 encoding of the source, not UTF-16
// indices, because the verifier reports byte offsets.

import { INT64_MAX, INT64_MIN } from "./limits";

export type TokenKind =
	| "number"
	| "string"
	| "identifier"
	| "selector"
	| "variable"
	| "operator"
	| "left_paren"
	| "right_paren"
	| "left_bracket"
	| "right_bracket"
	| "comma"
	| "dot"
	| "end";

export interface Token {
	kind: TokenKind;
	text: string;
	position: number;
}

export interface ParseError {
	position: number;
	message: string;
}

export interface LexResult {
	tokens: Token[];
	error?: ParseError;
}

const SNAKE_CASE_MESSAGE = "unexpected character; identifiers use lowercase ASCII snake_case";
const COLON_MESSAGE = "expected an identifier after ':'";
const TERNARY_MESSAGE =
	"unexpected character '?'; there is no ternary operator, use if(condition, a, b)";

interface ScanResult {
	text: string;
	position: number;
	error?: ParseError;
}

function isDigit(character: string): boolean {
	return character >= "0" && character <= "9";
}

function isIdentifierStart(character: string): boolean {
	return (character >= "a" && character <= "z") || character === "_";
}

function isIdentifierChar(character: string): boolean {
	return isIdentifierStart(character) || isDigit(character);
}

function isNonAscii(character: string): boolean {
	return (character.codePointAt(0) ?? 0) >= 0x80;
}

function isUppercase(character: string): boolean {
	return character >= "A" && character <= "Z";
}

function isWhitespace(character: string): boolean {
	return character === " " || character === "\t" || character === "\n" || character === "\r";
}

function unexpectedCharacterMessage(character: string): string {
	return `unexpected character '${character}'`;
}

// INFO: byte offset of every UTF-16 index, so an error can be reported at the
// same byte the C++ lexer would point at.
function byteOffsets(source: string): number[] {
	const offsets = new Array<number>(source.length + 1);
	offsets[0] = 0;
	let bytes = 0;
	let index = 0;
	while (index < source.length) {
		const code = source.codePointAt(index) ?? 0;
		const width = code > 0xffff ? 2 : 1;
		const encodedLength = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
		if (width === 2) offsets[index + 1] = bytes + 2;
		bytes += encodedLength;
		offsets[index + width] = bytes;
		index += width;
	}
	return offsets;
}

const SINGLE_CHARACTER_TOKENS = new Map<string, TokenKind>([
	["(", "left_paren"],
	[")", "right_paren"],
	["[", "left_bracket"],
	["]", "right_bracket"],
	[",", "comma"],
	[".", "dot"]
]);

const TWO_CHARACTER_OPERATORS = new Set(["==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*="]);

const SINGLE_CHARACTER_OPERATORS = new Set(["+", "-", "*", "/", "%", "<", ">", "!", "="]);

function fitsInt64(text: string): boolean {
	try {
		const value = BigInt(text);
		return value >= INT64_MIN && value <= INT64_MAX;
	} catch {
		return false;
	}
}

class Lexer {
	private readonly offsets: number[];

	constructor(private readonly source: string) {
		this.offsets = byteOffsets(source);
	}

	run(): LexResult {
		const tokens: Token[] = [];
		let position = 0;
		while (position < this.source.length) {
			const character = this.source[position];
			if (isWhitespace(character)) {
				position += 1;
				continue;
			}

			const start = position;
			const single = SINGLE_CHARACTER_TOKENS.get(character);
			if (single !== undefined) {
				tokens.push({ kind: single, text: character, position: this.byte(start) });
				position += 1;
				continue;
			}

			let result: ScanResult | undefined;
			let tokenKind: TokenKind | undefined;
			let error: ParseError | undefined;
			if (character === "@" || character === "$") {
				const prefixed = this.lexAfterPrefix(
					start,
					character === "@" ? "selector" : "variable",
					tokens
				);
				position = prefixed.position;
				error = prefixed.error;
			} else if (character === "'") {
				result = this.lexString(start);
				tokenKind = "string";
			} else if (isDigit(character)) {
				result = this.lexNumber(start);
				tokenKind = "number";
			} else if (isIdentifierStart(character)) {
				result = this.lexIdentifier(start);
				tokenKind = "identifier";
			} else if (character === "?") {
				error = { position: this.byte(start), message: TERNARY_MESSAGE };
			} else if (isUppercase(character) || isNonAscii(character)) {
				error = { position: this.byte(start), message: SNAKE_CASE_MESSAGE };
			} else if (character === ":") {
				error = { position: this.byte(start), message: unexpectedCharacterMessage(character) };
			} else {
				const pair = this.source.slice(start, start + 2);
				if (start + 1 < this.source.length && TWO_CHARACTER_OPERATORS.has(pair)) {
					tokens.push({ kind: "operator", text: pair, position: this.byte(start) });
					position = start + 2;
					continue;
				}
				if (SINGLE_CHARACTER_OPERATORS.has(character)) {
					tokens.push({ kind: "operator", text: character, position: this.byte(start) });
					position = start + 1;
					continue;
				}
				error = { position: this.byte(start), message: unexpectedCharacterMessage(character) };
			}

			// INFO: the prefixed branch already returned its position and error.
			if (result !== undefined && tokenKind !== undefined) {
				position = result.position;
				error = result.error;
				if (error === undefined) {
					tokens.push({ kind: tokenKind, text: result.text, position: this.byte(start) });
				}
			}
			if (error !== undefined) return { tokens, error };
		}

		if (tokens.length === 0) {
			return {
				tokens,
				error: { position: this.byte(this.source.length), message: "empty expression" }
			};
		}
		tokens.push({ kind: "end", text: "", position: this.byte(this.source.length) });
		return { tokens };
	}

	private byte(index: number): number {
		return this.offsets[index];
	}

	// INFO: reads `[a-z_][a-z0-9_]*`, optionally `:` plus a second identifier
	// with no spaces; on `:` a second identifier must follow directly, otherwise
	// the error points at the colon.
	private lexIdentifier(start: number): ScanResult {
		let position = start;
		let text = this.source[position];
		position += 1;
		while (position < this.source.length && isIdentifierChar(this.source[position])) {
			text += this.source[position];
			position += 1;
		}
		if (position >= this.source.length || this.source[position] !== ":") {
			return { text, position };
		}
		const colonPosition = position;
		position += 1;
		text += ":";
		if (position >= this.source.length || !isIdentifierStart(this.source[position])) {
			return {
				text,
				position: colonPosition,
				error: { position: this.byte(colonPosition), message: COLON_MESSAGE }
			};
		}
		while (position < this.source.length && isIdentifierChar(this.source[position])) {
			text += this.source[position];
			position += 1;
		}
		if (
			position < this.source.length &&
			(isUppercase(this.source[position]) || isNonAscii(this.source[position]))
		) {
			return {
				text,
				position,
				error: { position: this.byte(position), message: SNAKE_CASE_MESSAGE }
			};
		}
		return { text, position };
	}

	// INFO: digits with an optional fraction; integers must fit int64 and floats
	// must be finite, otherwise `number out of range`.
	private lexNumber(start: number): ScanResult {
		let position = start;
		while (position < this.source.length && isDigit(this.source[position])) position += 1;
		const hasFraction =
			position + 1 < this.source.length &&
			this.source[position] === "." &&
			isDigit(this.source[position + 1]);
		if (hasFraction) {
			position += 1;
			while (position < this.source.length && isDigit(this.source[position])) position += 1;
		}
		const text = this.source.slice(start, position);
		if (hasFraction) {
			const value = Number(text);
			// INFO: a float below the smallest subnormal parses as 0; C++ from_chars
			//       reports out of range. A zero with a nonzero digit is that case.
			const underflow = value === 0 && /[1-9]/.test(text);
			if (!Number.isFinite(value) || underflow) {
				return {
					text,
					position: start,
					error: { position: this.byte(start), message: "number out of range" }
				};
			}
		} else if (!fitsInt64(text)) {
			return {
				text,
				position: start,
				error: { position: this.byte(start), message: "number out of range" }
			};
		}
		return { text, position };
	}

	// INFO: single-quoted string; the text excludes the quotes.
	private lexString(start: number): ScanResult {
		let position = start + 1;
		let text = "";
		while (position < this.source.length) {
			const character = this.source[position];
			position += 1;
			if (character === "'") return { text, position };
			text += character;
		}
		return {
			text,
			position: start,
			error: { position: this.byte(start), message: "unterminated string" }
		};
	}

	// INFO: identifier after `@` or `$`, pushed as a selector or variable token.
	private lexAfterPrefix(
		start: number,
		kind: TokenKind,
		tokens: Token[]
	): { position: number; error?: ParseError } {
		let position = start + 1;
		if (position < this.source.length && isUppercase(this.source[position])) {
			return { position, error: { position: this.byte(position), message: SNAKE_CASE_MESSAGE } };
		}
		if (position < this.source.length && isNonAscii(this.source[position])) {
			return { position, error: { position: this.byte(position), message: SNAKE_CASE_MESSAGE } };
		}
		if (position >= this.source.length || !isIdentifierStart(this.source[position])) {
			return {
				position,
				error: {
					position: this.byte(start),
					message: unexpectedCharacterMessage(this.source[start])
				}
			};
		}
		const result = this.lexIdentifier(position);
		if (result.error !== undefined) return { position: result.position, error: result.error };
		tokens.push({ kind, text: result.text, position: this.byte(start) });
		return { position: result.position };
	}
}

export function lex(source: string): LexResult {
	return new Lexer(source).run();
}
