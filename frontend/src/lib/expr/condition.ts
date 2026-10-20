// INFO: condition trees, a port of `src/match/expr/condition.cpp`: a leaf is an
// expression string, and a group holds exactly one of all_of, any_of or
// none_of with a non-empty array of conditions.

import type { Diagnostic } from "./diagnostic";
import { appendPointerToken, suggestClosest } from "./diagnostic";
import { checkParsedExpression } from "./checker";
import { MAXIMUM_EXPRESSION_NODES } from "./limits";
import { countNodes, formatParseError, parseExpression } from "./parser";
import type { Node } from "./parser";
import { evaluate, isEvalError } from "./evaluator";
import type { EvalContext, EvalResult } from "./evaluator";
import { Type, typeName } from "./types";
import type { Schema } from "./types";

export const MAXIMUM_CONDITION_DEPTH = 64;

export type ConditionKind = "expression" | "all_of" | "any_of" | "none_of";

export interface Condition {
	kind: ConditionKind;
	source: string;
	children: Condition[];
	// INFO: a leaf's parsed expression, built once by parseCondition so that
	// evaluateCondition never re-parses.
	expression?: Node;
}

export interface ConditionParseResult {
	condition?: Condition;
	diagnostics: Diagnostic[];
}

export interface ConditionCheckResult {
	diagnostics: Diagnostic[];
	boundWhenTrue: Set<string>;
}

const GROUP_KEYS: ReadonlyArray<{ key: string; kind: ConditionKind }> = [
	{ key: "all_of", kind: "all_of" },
	{ key: "any_of", kind: "any_of" },
	{ key: "none_of", kind: "none_of" }
];

function groupKeyName(kind: ConditionKind): string {
	return GROUP_KEYS.find((entry) => entry.kind === kind)?.key ?? "";
}

function isGroupKey(key: string): boolean {
	return GROUP_KEYS.some((entry) => entry.key === key);
}

function groupKeyNames(): string[] {
	return GROUP_KEYS.map((entry) => entry.key);
}

function isObject(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

// INFO: a group object holds exactly one of the three keys.
function findGroup(object: Record<string, unknown>): string | undefined {
	let found: string | undefined;
	let matches = 0;
	for (const group of GROUP_KEYS) {
		if (Object.prototype.hasOwnProperty.call(object, group.key)) {
			matches += 1;
			found = group.key;
		}
	}
	return matches === 1 ? found : undefined;
}

// INFO: the guard bindings a checked condition node guarantees.
interface Narrowed {
	whenTrue: Set<string>;
	whenFalse: Set<string>;
}

function union(left: Set<string>, right: Set<string>): Set<string> {
	const result = new Set(left);
	for (const name of right) result.add(name);
	return result;
}

function intersect(left: Set<string>, right: Set<string>): Set<string> {
	const result = new Set<string>();
	for (const name of left) {
		if (right.has(name)) result.add(name);
	}
	return result;
}

function combineGroup(kind: ConditionKind, children: Narrowed[]): Narrowed {
	const combined: Narrowed = { whenTrue: new Set(), whenFalse: new Set() };
	let first = true;
	for (const child of children) {
		if (kind === "all_of") {
			combined.whenTrue = union(combined.whenTrue, child.whenTrue);
			combined.whenFalse = first ? child.whenFalse : intersect(combined.whenFalse, child.whenFalse);
		} else if (kind === "any_of") {
			combined.whenTrue = first ? child.whenTrue : intersect(combined.whenTrue, child.whenTrue);
			combined.whenFalse = union(combined.whenFalse, child.whenFalse);
		} else {
			combined.whenTrue = union(combined.whenTrue, child.whenFalse);
			combined.whenFalse = first ? child.whenTrue : intersect(combined.whenFalse, child.whenTrue);
		}
		first = false;
	}
	return combined;
}

class ConditionParser {
	private readonly diagnostics: Diagnostic[] = [];

	constructor(private readonly file: string) {}

	parse(value: unknown, pointer: string): ConditionParseResult {
		const condition = this.parseNode(value, pointer, 1);
		return { condition, diagnostics: this.diagnostics };
	}

	private error(pointer: string, message: string, suggestion = ""): void {
		this.diagnostics.push({ file: this.file, pointer, message, suggestion });
	}

	// INFO: a group object may hold only its one group key; report every other
	// key instead of dropping it silently.
	private reportUnknownKeys(object: Record<string, unknown>, pointer: string): boolean {
		let clean = true;
		for (const key of Object.keys(object).sort()) {
			if (isGroupKey(key)) continue;
			clean = false;
			this.error(
				appendPointerToken(pointer, key),
				`unknown key "${key}"`,
				suggestClosest(key, groupKeyNames())
			);
		}
		return clean;
	}

	private parseNode(value: unknown, pointer: string, depth: number): Condition | undefined {
		if (typeof value === "string") {
			const parsed = parseExpression(value);
			if (parsed.error !== undefined || parsed.root === undefined) {
				this.error(
					pointer,
					parsed.error !== undefined
						? formatParseError(parsed.error)
						: "condition expression is empty"
				);
				return undefined;
			}
			const nodeCount = countNodes(parsed.root);
			if (nodeCount > MAXIMUM_EXPRESSION_NODES) {
				this.error(
					pointer,
					`expression has ${nodeCount} nodes; the limit is ${MAXIMUM_EXPRESSION_NODES}`
				);
				return undefined;
			}
			return {
				kind: "expression",
				source: value,
				children: [],
				expression: parsed.root
			};
		}
		if (!isObject(value)) {
			this.error(pointer, "condition leaves are expression strings");
			return undefined;
		}
		if (depth > MAXIMUM_CONDITION_DEPTH) {
			this.error(
				pointer,
				`conditions are nested too deeply (more than ${MAXIMUM_CONDITION_DEPTH} levels)`
			);
			return undefined;
		}
		const key = findGroup(value);
		if (key === undefined) {
			this.error(pointer, "a condition object holds exactly one of all_of, any_of, none_of");
			return undefined;
		}
		if (!this.reportUnknownKeys(value, pointer)) return undefined;
		const children = value[key];
		if (!Array.isArray(children)) {
			this.error(appendPointerToken(pointer, key), `${key} must be an array of conditions`);
			return undefined;
		}
		if (children.length === 0) {
			this.error(appendPointerToken(pointer, key), `${key} needs at least one condition`);
			return undefined;
		}
		const kind = GROUP_KEYS.find((entry) => entry.key === key)?.kind ?? "all_of";
		const node: Condition = { kind, source: "", children: [] };
		let ok = true;
		for (let index = 0; index < children.length; index += 1) {
			const childPointer = appendPointerToken(appendPointerToken(pointer, key), String(index));
			const child = this.parseNode(children[index], childPointer, depth + 1);
			if (child === undefined) ok = false;
			else node.children.push(child);
		}
		return ok ? node : undefined;
	}
}

class ConditionChecker {
	constructor(
		private readonly schema: Schema,
		private readonly file: string,
		private readonly diagnostics: Diagnostic[]
	) {}

	check(condition: Condition, pointer: string): Narrowed | undefined {
		return this.checkNode(condition, pointer, new Set(), 1);
	}

	private error(pointer: string, message: string): void {
		this.diagnostics.push({ file: this.file, pointer, message, suggestion: "" });
	}

	private checkNode(
		condition: Condition,
		pointer: string,
		guaranteed: Set<string>,
		depth: number
	): Narrowed | undefined {
		if (condition.kind === "expression") {
			return this.checkLeaf(condition, pointer, guaranteed);
		}
		if (depth > MAXIMUM_CONDITION_DEPTH) {
			this.error(
				pointer,
				`conditions are nested too deeply (more than ${MAXIMUM_CONDITION_DEPTH} levels)`
			);
			return undefined;
		}
		const bindsWhenTrue = condition.kind === "all_of";
		const bound = new Set(guaranteed);
		const checkedChildren: Narrowed[] = [];
		let ok = true;
		for (let index = 0; index < condition.children.length; index += 1) {
			const child = condition.children[index];
			const childPointer = appendPointerToken(
				appendPointerToken(pointer, groupKeyName(condition.kind)),
				String(index)
			);
			const checked = this.checkNode(child, childPointer, bound, depth + 1);
			if (checked === undefined) {
				ok = false;
				continue;
			}
			checkedChildren.push(checked);
			// INFO: a group child already combines its leaves with the group
			// rules, so its own whenTrue/whenFalse narrows the siblings.
			const branch = bindsWhenTrue ? checked.whenTrue : checked.whenFalse;
			for (const name of branch) bound.add(name);
		}
		if (!ok) return undefined;
		return combineGroup(condition.kind, checkedChildren);
	}

	private checkLeaf(
		condition: Condition,
		pointer: string,
		guaranteed: Set<string>
	): Narrowed | undefined {
		if (condition.expression === undefined) {
			this.error(pointer, "internal checker error");
			return undefined;
		}
		const result = checkParsedExpression(
			condition.expression,
			this.schema,
			undefined,
			this.file,
			pointer,
			{ bound: guaranteed }
		);
		if (result.diagnostics.length > 0) {
			this.diagnostics.push(...result.diagnostics);
			return undefined;
		}
		if (result.type === undefined) {
			this.error(pointer, "internal checker error");
			return undefined;
		}
		if (result.type !== Type.Bool) {
			this.error(pointer, `condition must be bool, got ${typeName(result.type)}`);
			return undefined;
		}
		return { whenTrue: result.boundWhenTrue, whenFalse: result.boundWhenFalse };
	}
}

// INFO: a group child must yield a bool; an error passes through and any other
// value is a type_mismatch.
function expectConditionBool(result: EvalResult): EvalResult {
	if (isEvalError(result)) return result;
	if (result.kind !== "bool") {
		return { code: "type_mismatch", message: "condition must be bool" };
	}
	return result;
}

export function parseCondition(
	value: unknown,
	file: string,
	pointer: string
): ConditionParseResult {
	return new ConditionParser(file).parse(value, pointer);
}

export function checkCondition(
	condition: Condition,
	schema: Schema,
	file: string,
	pointer: string
): ConditionCheckResult {
	const diagnostics: Diagnostic[] = [];
	const checker = new ConditionChecker(schema, file, diagnostics);
	const narrowed = checker.check(condition, pointer);
	return {
		diagnostics,
		boundWhenTrue: narrowed?.whenTrue ?? new Set()
	};
}

export function evaluateCondition(condition: Condition, context: EvalContext): EvalResult {
	if (condition.kind === "expression") {
		// INFO: parseCondition rejects a leaf that does not parse, so the stored
		// expression is always present.
		if (condition.expression === undefined) {
			return { code: "type_mismatch", message: "condition leaf is not parsed" };
		}
		// INFO: a root leaf must be a bool just like a group child.
		return expectConditionBool(evaluate(condition.expression, context));
	}
	if (condition.kind === "all_of") {
		for (const child of condition.children) {
			const result = expectConditionBool(evaluateCondition(child, context));
			if (isEvalError(result)) return result;
			if (result.kind === "bool" && !result.value) return { kind: "bool", value: false };
		}
		return { kind: "bool", value: true };
	}
	if (condition.kind === "any_of") {
		for (const child of condition.children) {
			const result = expectConditionBool(evaluateCondition(child, context));
			if (isEvalError(result)) return result;
			if (result.kind === "bool" && result.value) return { kind: "bool", value: true };
		}
		return { kind: "bool", value: false };
	}
	// none_of: NOT OR.
	for (const child of condition.children) {
		const result = expectConditionBool(evaluateCondition(child, context));
		if (isEvalError(result)) return result;
		if (result.kind === "bool" && result.value) return { kind: "bool", value: false };
	}
	return { kind: "bool", value: true };
}
