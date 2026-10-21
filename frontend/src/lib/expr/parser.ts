// INFO: the `uni_expr` Pratt parser and the AST, a port of
// `src/match/expr/parser.cpp`. Positions are byte offsets because the lexer
// reports byte offsets.

import type { LiteralValue } from "./types";
import { lex } from "./lexer";
import type { ParseError, Token } from "./lexer";

export type { ParseError } from "./lexer";

export type NodeKind =
	"literal" | "selector" | "variable" | "property" | "call" | "unary" | "binary" | "bare_name";

export interface Node {
	kind: NodeKind;
	text: string;
	literal?: LiteralValue;
	children: Node[];
	position: number;
	// INFO: set by the checker when the checked type is float but the value may
	// be an int, so the evaluator widens an int result to a double. The C++ field
	// is `widen_to_float`.
	widenToFloat: boolean;
}

export function createNode(
	kind: NodeKind,
	text: string,
	position: number,
	children: Node[] = []
): Node {
	return { kind, text, children, position, widenToFloat: false };
}

export function formatParseError(error: ParseError): string {
	return `${error.message} (at offset ${error.position})`;
}

export type AssignOp = "set" | "add" | "subtract" | "multiply";

// INFO: the binary operator an assignment applies; a compound operator is
// displayed in a diagnostic with a trailing '='. `set` returns "=".
export function assignmentOperatorSymbol(op: AssignOp): string {
	switch (op) {
		case "set":
			return "=";
		case "add":
			return "+";
		case "subtract":
			return "-";
		case "multiply":
			return "*";
	}
}

export interface Assignment {
	target: Node;
	op: AssignOp;
	value: Node;
}

export interface ParseResult {
	root?: Node;
	error?: ParseError;
}

export interface AssignmentResult {
	assignment?: Assignment;
	error?: ParseError;
}

export function debugString(node: Node): string {
	switch (node.kind) {
		case "literal":
			if (typeof node.literal === "string") return `'${node.literal}'`;
			return node.text;
		case "selector":
			if (node.children.length === 0) return `(select ${node.text})`;
			return `(select ${node.text} ${debugString(node.children[0])})`;
		case "variable":
			return `$${node.text}`;
		case "bare_name":
			return node.text;
		case "property":
			return `(prop ${debugString(node.children[0])} ${node.text})`;
		case "call": {
			let result = `(call ${node.text}`;
			for (const child of node.children) result += ` ${debugString(child)}`;
			return `${result})`;
		}
		case "unary": {
			const symbol = node.text === "-" ? "neg" : node.text;
			return `(${symbol} ${debugString(node.children[0])})`;
		}
		case "binary":
			return `(${node.text} ${debugString(node.children[0])} ${debugString(node.children[1])})`;
	}
}

// INFO: every node of one expression, used by the node budget.
export function countNodes(node: Node): number {
	let count = 1;
	for (const child of node.children) count += countNodes(child);
	return count;
}

const MAXIMUM_DEPTH = 64;
const MAXIMUM_PARSE_NODES = 4096;
const UNARY_BINDING_POWER = 7;

function nestingMessage(): string {
	return `expression is nested deeper than ${MAXIMUM_DEPTH} levels`;
}

function binaryBindingPower(symbol: string): number {
	if (symbol === "||") return 1;
	if (symbol === "&&") return 2;
	if (symbol === "==" || symbol === "!=") return 3;
	if (symbol === "<" || symbol === "<=" || symbol === ">" || symbol === ">=") return 4;
	if (symbol === "+" || symbol === "-") return 5;
	if (symbol === "*" || symbol === "/" || symbol === "%") return 6;
	return 0;
}

function assignmentOperator(token: Token): AssignOp | undefined {
	if (token.kind !== "operator") return undefined;
	if (token.text === "=") return "set";
	if (token.text === "+=") return "add";
	if (token.text === "-=") return "subtract";
	if (token.text === "*=") return "multiply";
	return undefined;
}

function startsExpression(token: Token): boolean {
	switch (token.kind) {
		case "number":
		case "string":
		case "identifier":
		case "selector":
		case "variable":
		case "left_paren":
			return true;
		case "operator":
			return token.text === "-" || token.text === "!";
		default:
			return false;
	}
}

class Parser {
	private index = 0;
	private depth = 0;
	private nodeCount = 0;
	private error: ParseError | undefined;

	constructor(private readonly tokens: Token[]) {}

	parse(): ParseResult {
		const root = this.parseBinary(0);
		if (this.error !== undefined) return { error: this.error };
		if (this.peek().kind !== "end") {
			this.setError(this.peek().position, "unexpected token");
			return { error: this.error };
		}
		return { root: root ?? undefined };
	}

	// INFO: parses `target op value`; unlike parse the input need not end after
	// the target, because the assignment operator and value follow it.
	parseAssignment(): AssignmentResult {
		const target = this.parseBinary(0);
		if (this.error !== undefined) return { error: this.error };
		if (target === undefined) return { error: this.error };
		if (target.kind === "variable") {
			return {
				error: {
					position: target.position,
					message: "cannot assign to a variable; variables are immutable"
				}
			};
		}
		if (target.kind !== "property") {
			return {
				error: { position: target.position, message: "an assignment target must be a property" }
			};
		}
		const op = assignmentOperator(this.peek());
		if (op === undefined) {
			return {
				error: {
					position: this.peek().position,
					message: "expected an assignment operator (=, +=, -=, *=)"
				}
			};
		}
		this.index += 1;
		const value = this.parseBinary(0);
		if (this.error !== undefined) return { error: this.error };
		if (value === undefined) return { error: this.error };
		if (this.peek().kind !== "end") {
			return { error: { position: this.peek().position, message: "unexpected token" } };
		}
		return { assignment: { target, op, value } };
	}

	private setError(position: number, message: string): void {
		if (this.error === undefined) this.error = { position, message };
	}

	private peek(): Token {
		return this.tokens[this.index];
	}

	// INFO: every node is built here so the count can be checked while the tree
	// grows; the error points at the token whose consumption produced the node.
	private makeNode(kind: NodeKind, text: string, position: number): Node | undefined {
		this.nodeCount += 1;
		if (this.nodeCount > MAXIMUM_PARSE_NODES) {
			this.setError(
				position,
				`expression is too large to parse (more than ${MAXIMUM_PARSE_NODES} nodes)`
			);
			return undefined;
		}
		return createNode(kind, text, position);
	}

	private makeSimpleNode(kind: NodeKind, token: Token): Node | undefined {
		return this.makeNode(kind, token.text, token.position);
	}

	private parseBinary(minimumBindingPower: number): Node | undefined {
		this.depth += 1;
		if (this.depth > MAXIMUM_DEPTH) {
			this.setError(this.peek().position, nestingMessage());
			return undefined;
		}
		let left = this.parsePrefix();
		if (left === undefined) return undefined;
		while (this.error === undefined && this.peek().kind === "operator") {
			const symbol = this.peek().text;
			const operatorPosition = this.peek().position;
			const bindingPower = binaryBindingPower(symbol);
			if (bindingPower === 0 || bindingPower <= minimumBindingPower) break;
			this.index += 1;
			if (!startsExpression(this.peek())) {
				this.setError(this.peek().position, `expected an expression after '${symbol}'`);
				return undefined;
			}
			const right = this.parseBinary(bindingPower);
			if (right === undefined) return undefined;
			const node = this.makeNode("binary", symbol, operatorPosition);
			if (node === undefined) return undefined;
			node.position = left.position;
			node.children.push(left, right);
			left = node;
		}
		this.depth -= 1;
		return left;
	}

	private parsePrefix(): Node | undefined {
		if (this.peek().kind === "operator" && (this.peek().text === "-" || this.peek().text === "!")) {
			const symbol = this.peek().text;
			const position = this.peek().position;
			this.index += 1;
			if (!startsExpression(this.peek())) {
				this.setError(this.peek().position, `expected an expression after '${symbol}'`);
				return undefined;
			}
			const operand = this.parseBinary(UNARY_BINDING_POWER);
			if (operand === undefined) return undefined;
			const node = this.makeNode("unary", symbol, position);
			if (node === undefined) return undefined;
			node.children.push(operand);
			return node;
		}
		const atom = this.parseAtom();
		if (atom === undefined) return undefined;
		return this.parsePostfix(atom);
	}

	// INFO: a postfix chain is iterative, but each link adds a nested property
	// node, so the chain is bounded like the recursive parse.
	private parsePostfix(base: Node): Node | undefined {
		let links = 0;
		while (this.error === undefined && this.peek().kind === "dot") {
			links += 1;
			if (links > MAXIMUM_DEPTH) {
				this.setError(this.peek().position, nestingMessage());
				return undefined;
			}
			this.index += 1;
			if (this.peek().kind !== "identifier") {
				this.setError(this.peek().position, "expected a property name after '.'");
				return undefined;
			}
			const key = this.peek().text;
			const keyPosition = this.peek().position;
			this.index += 1;
			const node = this.makeNode("property", key, keyPosition);
			if (node === undefined) return undefined;
			node.position = base.position;
			node.children.push(base);
			base = node;
		}
		return base;
	}

	private parseAtom(): Node | undefined {
		const token = this.peek();
		switch (token.kind) {
			case "number":
				this.index += 1;
				return this.makeNumberLiteral(token);
			case "string":
				this.index += 1;
				return this.makeStringLiteral(token);
			case "identifier":
				return this.parseIdentifier();
			case "selector":
				return this.parseSelector();
			case "variable":
				this.index += 1;
				return this.makeSimpleNode("variable", token);
			case "left_paren":
				return this.parseGroup();
			default:
				break;
		}
		this.setError(token.position, "expected an expression");
		return undefined;
	}

	// INFO: the lexer already rejects out-of-range literals; the checks here are
	// a defensive backstop so a conversion failure cannot silently become 0.
	private makeNumberLiteral(token: Token): Node | undefined {
		const node = this.makeSimpleNode("literal", token);
		if (node === undefined) return undefined;
		if (token.text.includes(".")) {
			const value = Number(token.text);
			if (!Number.isFinite(value)) {
				this.setError(token.position, "number out of range");
				return undefined;
			}
			node.literal = value;
		} else {
			const value = BigInt(token.text);
			node.literal = value;
		}
		return node;
	}

	private makeStringLiteral(token: Token): Node | undefined {
		const node = this.makeSimpleNode("literal", token);
		if (node === undefined) return undefined;
		node.literal = token.text;
		return node;
	}

	private parseIdentifier(): Node | undefined {
		const token = this.peek();
		this.index += 1;
		if (token.text === "true" || token.text === "false") {
			const node = this.makeSimpleNode("literal", token);
			if (node === undefined) return undefined;
			node.literal = token.text === "true";
			return node;
		}
		if (this.peek().kind === "left_paren") return this.parseCall(token);
		return this.makeSimpleNode("bare_name", token);
	}

	private parseCall(nameToken: Token): Node | undefined {
		this.index += 1;
		const node = this.makeSimpleNode("call", nameToken);
		if (node === undefined) return undefined;
		if (this.peek().kind === "right_paren") {
			this.index += 1;
			return node;
		}
		while (true) {
			const argument = this.parseBinary(0);
			if (argument === undefined) return undefined;
			node.children.push(argument);
			if (this.peek().kind === "comma") {
				this.index += 1;
				continue;
			}
			if (this.peek().kind === "right_paren") {
				this.index += 1;
				break;
			}
			this.setError(this.peek().position, "expected ',' or ')'");
			return undefined;
		}
		return node;
	}

	private parseSelector(): Node | undefined {
		const token = this.peek();
		this.index += 1;
		const node = this.makeSimpleNode("selector", token);
		if (node === undefined) return undefined;
		if (this.peek().kind === "left_bracket") {
			this.index += 1;
			const filter = this.parseBinary(0);
			if (filter === undefined) return undefined;
			if (this.peek().kind !== "right_bracket") {
				this.setError(this.peek().position, "missing ']'");
				return undefined;
			}
			this.index += 1;
			node.children.push(filter);
		}
		return node;
	}

	private parseGroup(): Node | undefined {
		this.index += 1;
		const inner = this.parseBinary(0);
		if (inner === undefined) return undefined;
		if (this.peek().kind !== "right_paren") {
			this.setError(this.peek().position, "missing ')'");
			return undefined;
		}
		this.index += 1;
		return inner;
	}
}

export function parseExpression(source: string): ParseResult {
	const lexed = lex(source);
	if (lexed.error !== undefined) return { error: lexed.error };
	return new Parser(lexed.tokens).parse();
}

export function parseAssignment(source: string): AssignmentResult {
	const lexed = lex(source);
	if (lexed.error !== undefined) return { error: lexed.error };
	return new Parser(lexed.tokens).parseAssignment();
}
