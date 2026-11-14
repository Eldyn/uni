// INFO: the `uni_expr` type checker, a port of `src/match/expr/checker.cpp`.
// Diagnostics keep the verifier's exact wording, insertions and 256-node
// budget; the checker records the int-to-float widening hint on the tree.

import type { Diagnostic } from "./diagnostic";
import { suggestClosest } from "./diagnostic";
import {
	assignmentOperatorSymbol,
	countNodes,
	formatParseError,
	parseAssignment,
	parseExpression
} from "./parser";
import type { Assignment, Node } from "./parser";
import { Type, propertiesOf, propertyTypeOf, selectorType, typeName } from "./types";
import type { Schema, VariableInfo } from "./types";

import { MAXIMUM_EXPRESSION_NODES } from "./limits";

export { MAXIMUM_EXPRESSION_NODES };

// INFO: the variables a guard has already bound. A leaf in a condition tree is
// checked with the bindings its earlier siblings guarantee.
export interface GuardState {
	bound: Set<string>;
}

export interface CheckResult {
	type?: Type;
	diagnostics: Diagnostic[];
	nodeCount: number;
	boundWhenTrue: Set<string>;
	boundWhenFalse: Set<string>;
}

// INFO: inside `[ ]` and inside the condition argument of a set function a bare
// name is a property of the candidate.
type Scope = "root" | "candidate";

interface Narrowed {
	type: Type;
	whenTrue: Set<string>;
	whenFalse: Set<string>;
}

interface FunctionInfo {
	name: string;
	minimumArguments: number;
	maximumArguments?: number;
	check: (
		checker: Checker,
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	) => Narrowed | undefined;
}

function isNumber(type: Type): boolean {
	return type === Type.Int || type === Type.Float;
}

function isSet(type: Type): boolean {
	return type === Type.SeatSet || type === Type.CardSet || type === Type.MemberSet;
}

function entityOf(type: Type): Type {
	if (type === Type.SeatSet) return Type.Seat;
	if (type === Type.CardSet) return Type.Card;
	return type;
}

// INFO: a member set holds itself; the other sets hold their entity.
function memberOf(setType: Type): Type {
	return setType === Type.MemberSet ? Type.MemberSet : entityOf(setType);
}

function setReadMessage(setType: Type): string {
	if (setType === Type.SeatSet) {
		return "selects many seats; use count(), any(), all(), sum() or a single-seat selector";
	}
	if (setType === Type.CardSet) {
		return "selects many cards; use count(), any(), all(), sum() or a single-card selector";
	}
	return "reading a property of a member set is not allowed; use count(), any(), all(), sum(), contains() or shares()";
}

const SELECTOR_NAMES = [
	"self",
	"target",
	"attacker",
	"next",
	"prev",
	"rand_all",
	"rand",
	"all",
	"others",
	"match",
	"settings"
];

function propertyNames(schema: Schema, entity: Type): string[] {
	const properties = propertiesOf(schema, entity);
	if (properties === undefined) return [];
	const names = [...properties.keys()].sort();
	if (entity === Type.Card) names.push(...[...schema.cardSlots.keys()].sort());
	return names;
}

function variableNames(schema: Schema): string[] {
	return [...schema.variables.keys()].sort();
}

function literalType(node: Node): Type {
	if (typeof node.literal === "boolean") return Type.Bool;
	if (typeof node.literal === "bigint") return Type.Int;
	if (typeof node.literal === "number") return Type.Float;
	return Type.String;
}

function isZeroLiteral(node: Node): boolean {
	if (node.kind !== "literal") return false;
	if (typeof node.literal === "bigint") return node.literal === 0n;
	if (typeof node.literal === "number") return node.literal === 0;
	return false;
}

function widen(left: Type, right: Type): Type {
	return left === Type.Float || right === Type.Float ? Type.Float : Type.Int;
}

// INFO: there is no implicit float to int; an int widens to a float.
function accepts(expected: Type, actual: Type): boolean {
	if (expected === actual) return true;
	return expected === Type.Float && isNumber(actual);
}

function expectedMessage(expected: Type, actual: Type): string {
	if (expected === Type.Int && actual === Type.Float) {
		return "expected int, got float (use floor(), ceil() or round())";
	}
	return `expected ${typeName(expected)}, got ${typeName(actual)}`;
}

function intersect(left: Set<string>, right: Set<string>): Set<string> {
	const common = new Set<string>();
	for (const name of left) {
		if (right.has(name)) common.add(name);
	}
	return common;
}

// INFO: a node that does not narrow anything keeps the guard it was given.
function plain(type: Type | undefined, bound: Set<string>): Narrowed | undefined {
	if (type === undefined) return undefined;
	return { type, whenTrue: bound, whenFalse: bound };
}

const FUNCTIONS: readonly FunctionInfo[] = [
	{
		name: "if",
		minimumArguments: 3,
		maximumArguments: 3,
		check: (c, n, s, t, b) => c.checkIf(n, s, t, b)
	},
	{
		name: "min",
		minimumArguments: 2,
		check: (c, n, s, t, b) => c.checkNumericArguments(n, s, t, b)
	},
	{
		name: "max",
		minimumArguments: 2,
		check: (c, n, s, t, b) => c.checkNumericArguments(n, s, t, b)
	},
	{
		name: "clamp",
		minimumArguments: 3,
		maximumArguments: 3,
		check: (c, n, s, t, b) => c.checkNumericArguments(n, s, t, b)
	},
	{
		name: "abs",
		minimumArguments: 1,
		maximumArguments: 1,
		check: (c, n, s, t, b) => c.checkNumericArguments(n, s, t, b)
	},
	{
		name: "floor",
		minimumArguments: 1,
		maximumArguments: 1,
		check: (c, n, s, t, b) => c.checkRounding(n, s, t, b)
	},
	{
		name: "ceil",
		minimumArguments: 1,
		maximumArguments: 1,
		check: (c, n, s, t, b) => c.checkRounding(n, s, t, b)
	},
	{
		name: "round",
		minimumArguments: 1,
		maximumArguments: 1,
		check: (c, n, s, t, b) => c.checkRounding(n, s, t, b)
	},
	{
		name: "count",
		minimumArguments: 1,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkCount(n, s, t, b)
	},
	{
		name: "any",
		minimumArguments: 1,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkAny(n, s, t, b)
	},
	{
		name: "all",
		minimumArguments: 1,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkAll(n, s, t, b)
	},
	{
		name: "sum",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkSum(n, s, t, b)
	},
	{
		name: "contains",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkContains(n, s, t, b)
	},
	{
		name: "shares",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkShares(n, s, t, b)
	},
	{
		name: "has_tag",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkHasTag(n, s, t, b)
	},
	{
		name: "defined",
		minimumArguments: 1,
		maximumArguments: 1,
		check: (c, n, s, t, b) => c.checkDefined(n, s, t, b)
	},
	{
		name: "default",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkDefault(n, s, t, b)
	},
	{
		name: "status_magnitude",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkStatusMagnitude(n, s, t, b)
	},
	{
		name: "random",
		minimumArguments: 2,
		maximumArguments: 2,
		check: (c, n, s, t, b) => c.checkRandom(n, s, t, b)
	}
];

function findFunction(name: string): FunctionInfo | undefined {
	return FUNCTIONS.find((entry) => entry.name === name);
}

function arityMessage(info: FunctionInfo, arity: number): string {
	const minimum = info.minimumArguments;
	if (info.maximumArguments === undefined) {
		return `${info.name} takes at least ${minimum} arguments, got ${arity}`;
	}
	const maximum = info.maximumArguments;
	if (minimum === maximum) {
		const noun = minimum === 1 ? " argument, got " : " arguments, got ";
		return `${info.name} takes ${minimum}${noun}${arity}`;
	}
	return `${info.name} takes between ${minimum} and ${maximum} arguments, got ${arity}`;
}

class Checker {
	private readonly boundWhenTrue: Set<string> = new Set();
	private readonly boundWhenFalse: Set<string> = new Set();
	private readonly diagnostics: Diagnostic[] = [];

	constructor(
		private readonly schema: Schema,
		private readonly expected: Type | undefined,
		private readonly file: string,
		private readonly pointer: string,
		private readonly initial: GuardState
	) {}

	checkRoot(node: Node): Type | undefined {
		const checked = this.check(node, "root", Type.Seat, this.initial.bound);
		if (checked === undefined) return undefined;
		this.boundWhenTrue.clear();
		this.boundWhenFalse.clear();
		for (const name of checked.whenTrue) this.boundWhenTrue.add(name);
		for (const name of checked.whenFalse) this.boundWhenFalse.add(name);
		if (this.expected === undefined) return checked.type;
		if (!accepts(this.expected, checked.type)) {
			this.error(expectedMessage(this.expected, checked.type));
			return undefined;
		}
		// INFO: the slot is float, so an int result widens at run time.
		if (this.expected === Type.Float && checked.type === Type.Int) {
			node.widenToFloat = true;
		}
		return checked.type;
	}

	checkAssignment(assignment: Assignment): Diagnostic[] {
		const property = this.checkAssignmentTarget(assignment.target);
		if (property === undefined) return this.takeDiagnostics();
		if (assignment.op !== "set" && !isNumber(property)) {
			this.error(`operator ${assignmentOperatorSymbol(assignment.op)}= needs a number property`);
			return this.takeDiagnostics();
		}
		const value = this.check(assignment.value, "root", Type.Seat, this.initial.bound);
		if (value === undefined) return this.takeDiagnostics();
		if (!accepts(property, value.type)) {
			this.error(expectedMessage(property, value.type));
		} else {
			// INFO: a float property receives an int value as a double, even when
			// the context has no current value to widen from.
			assignment.value.widenToFloat = property === Type.Float && value.type === Type.Int;
		}
		return this.takeDiagnostics();
	}

	takeDiagnostics(): Diagnostic[] {
		return this.diagnostics;
	}

	boundTrue(): Set<string> {
		return this.boundWhenTrue;
	}

	boundFalse(): Set<string> {
		return this.boundWhenFalse;
	}

	private error(message: string, suggestion = ""): void {
		this.diagnostics.push({ file: this.file, pointer: this.pointer, message, suggestion });
	}

	// INFO: a set-valued selector is writable, so the target's base may be a
	// set; every member changes. A property without a namespace is built-in and
	// read-only.
	private checkAssignmentTarget(target: Node): Type | undefined {
		const base = this.check(target.children[0], "root", Type.Seat, this.initial.bound);
		if (base === undefined) return undefined;
		let entity = base.type;
		if (isSet(entity)) entity = entityOf(entity);
		if (propertiesOf(this.schema, entity) === undefined) {
			this.error(`cannot assign to a property of a value of type ${typeName(base.type)}`);
			return undefined;
		}
		const type = propertyTypeOf(this.schema, entity, target.text);
		if (type === undefined) {
			this.error(
				`unknown property "${target.text}" on ${typeName(entity)}`,
				suggestClosest(target.text, propertyNames(this.schema, entity))
			);
			return undefined;
		}
		if (!target.text.includes(":")) {
			this.error(`built-in property ${target.text} is read-only`);
			return undefined;
		}
		return type;
	}

	private check(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		switch (node.kind) {
			case "literal":
				return plain(literalType(node), bound);
			case "selector":
				return this.checkSelector(node, bound);
			case "variable":
				return this.checkVariable(node, bound);
			case "property":
				return this.checkProperty(node, scope, candidate, bound);
			case "bare_name":
				return plain(this.checkBareName(node, scope, candidate), bound);
			case "unary":
				return this.checkUnary(node, scope, candidate, bound);
			case "binary":
				return this.checkBinary(node, scope, candidate, bound);
			case "call":
				return this.checkCall(node, scope, candidate, bound);
		}
		this.error("unsupported expression");
		return undefined;
	}

	private checkCall(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const info = findFunction(node.text);
		if (info === undefined) {
			this.error(
				`unknown function "${node.text}"`,
				suggestClosest(
					node.text,
					FUNCTIONS.map((entry) => entry.name)
				)
			);
			return undefined;
		}
		const arity = node.children.length;
		if (
			arity < info.minimumArguments ||
			(info.maximumArguments !== undefined && arity > info.maximumArguments)
		) {
			this.error(arityMessage(info, arity));
			return undefined;
		}
		return info.check(this, node, scope, candidate, bound);
	}

	checkIf(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		const condition = this.check(node.children[0], scope, candidate, bound);
		if (condition === undefined) return undefined;
		if (condition.type !== Type.Bool) {
			this.error("if needs a bool condition");
			return undefined;
		}
		const thenType = this.check(node.children[1], scope, candidate, condition.whenTrue);
		if (thenType === undefined) return undefined;
		const elseType = this.check(node.children[2], scope, candidate, condition.whenFalse);
		if (elseType === undefined) return undefined;
		let type: Type;
		if (isNumber(thenType.type) && isNumber(elseType.type)) {
			type = widen(thenType.type, elseType.type);
		} else if (thenType.type === elseType.type) {
			type = thenType.type;
		} else {
			this.error("if needs matching branch types");
			return undefined;
		}
		// INFO: the taken branch may be the int one of a mixed pair; the
		// evaluator widens it so the checked float type holds at run time.
		node.widenToFloat = type === Type.Float;
		return {
			type,
			whenTrue: intersect(thenType.whenTrue, elseType.whenTrue),
			whenFalse: intersect(thenType.whenFalse, elseType.whenFalse)
		};
	}

	checkNumericArguments(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		let result: Type = Type.Int;
		for (const child of node.children) {
			const type = this.check(child, scope, candidate, bound);
			if (type === undefined) return undefined;
			if (!isNumber(type.type)) {
				this.error(`${node.text} needs numbers`);
				return undefined;
			}
			result = widen(result, type.type);
		}
		return { type: result, whenTrue: bound, whenFalse: bound };
	}

	checkRounding(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const type = this.check(node.children[0], scope, candidate, bound);
		if (type === undefined) return undefined;
		if (!isNumber(type.type)) {
			this.error(`${node.text} needs a number`);
			return undefined;
		}
		return { type: Type.Int, whenTrue: bound, whenFalse: bound };
	}

	// INFO: a set call shares its first argument, the set, and a condition that
	// runs per candidate; the candidate is the entity the set holds.
	private checkSetArgument(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Type | undefined {
		const setType = this.check(node.children[0], scope, candidate, bound);
		if (setType === undefined) return undefined;
		if (!isSet(setType.type)) {
			this.error(`${node.text} needs a set`);
			return undefined;
		}
		return setType.type;
	}

	checkCount(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		const setType = this.checkSetArgument(node, scope, candidate, bound);
		if (setType === undefined) return undefined;
		// INFO: a member set holds its members; only count and any read it, and
		// only without a condition.
		if (setType === Type.MemberSet) {
			if (node.children.length > 1) {
				this.error("count needs a seat set or card set for a condition");
				return undefined;
			}
			return { type: Type.Int, whenTrue: bound, whenFalse: bound };
		}
		if (!this.checkOptionalCondition(node, 1, entityOf(setType), bound)) return undefined;
		return { type: Type.Int, whenTrue: bound, whenFalse: bound };
	}

	checkAny(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		const setType = this.checkSetArgument(node, scope, candidate, bound);
		if (setType === undefined) return undefined;
		if (setType === Type.MemberSet) {
			if (node.children.length > 1) {
				this.error("any needs a seat set or card set for a condition");
				return undefined;
			}
			return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
		}
		if (!this.checkOptionalCondition(node, 1, entityOf(setType), bound)) return undefined;
		return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
	}

	checkAll(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		const setType = this.checkSetArgument(node, scope, candidate, bound);
		if (setType === undefined) return undefined;
		if (node.children.length < 2) {
			this.error("all needs a condition");
			return undefined;
		}
		if (setType === Type.MemberSet) {
			this.error("all needs a seat set or card set for a condition");
			return undefined;
		}
		if (!this.checkOptionalCondition(node, 1, entityOf(setType), bound)) return undefined;
		return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
	}

	checkSum(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		const setType = this.checkSetArgument(node, scope, candidate, bound);
		if (setType === undefined) return undefined;
		if (setType === Type.MemberSet) {
			this.error("sum needs a seat set or card set for a condition");
			return undefined;
		}
		// INFO: the value expression is checked in the candidate scope so a bare
		// name reads the candidate's property.
		const value = this.check(node.children[1], "candidate", entityOf(setType), bound);
		if (value === undefined) return undefined;
		if (!isNumber(value.type)) {
			this.error("sum needs a number expression");
			return undefined;
		}
		// INFO: an empty float sum is 0.0, so the int result widens when the
		// value expression is float.
		node.widenToFloat = value.type === Type.Float;
		return { type: value.type, whenTrue: bound, whenFalse: bound };
	}

	private checkOptionalCondition(
		node: Node,
		index: number,
		entity: Type,
		bound: Set<string>
	): boolean {
		if (node.children.length <= index) return true;
		return this.checkCondition(node.children[index], entity, bound, false) !== undefined;
	}

	checkContains(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const setType = this.check(node.children[0], scope, candidate, bound);
		if (setType === undefined) return undefined;
		if (!isSet(setType.type)) {
			this.error("contains needs a set");
			return undefined;
		}
		const memberType = memberOf(setType.type);
		const member = this.check(node.children[1], scope, candidate, bound);
		if (member === undefined) return undefined;
		if (member.type !== memberType) {
			this.error(`contains needs a ${typeName(memberType)} for a ${typeName(setType.type)}`);
			return undefined;
		}
		return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
	}

	checkShares(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		for (const child of node.children) {
			const type = this.check(child, scope, candidate, bound);
			if (type === undefined) return undefined;
			if (type.type !== Type.MemberSet) {
				this.error("shares needs member sets");
				return undefined;
			}
		}
		return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
	}

	checkHasTag(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		const target = this.check(node.children[0], scope, candidate, bound);
		if (target === undefined) return undefined;
		if (target.type !== Type.Card && target.type !== Type.Rule) {
			this.error("has_tag needs a card or a rule");
			return undefined;
		}
		const tag = this.check(node.children[1], scope, candidate, bound);
		if (tag === undefined) return undefined;
		if (tag.type !== Type.String) {
			this.error("has_tag needs a string tag");
			return undefined;
		}
		return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
	}

	// INFO: `defined($x)` is the guard that binds `$x`; its argument is allowed
	// to be unbound, and when the call is false the variable stays unbound.
	checkDefined(
		node: Node,
		_scope: Scope,
		_candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		if (node.children[0].kind !== "variable") {
			this.error("defined needs a $variable");
			return undefined;
		}
		if (this.findVariable(node.children[0]) === undefined) return undefined;
		const whenTrue = new Set(bound);
		whenTrue.add(node.children[0].text);
		return { type: Type.Bool, whenTrue, whenFalse: bound };
	}

	// INFO: `default($x, value)` supplies the value for an unbound `$x`, so its
	// first argument is read without the unbound-variable guard.
	checkDefault(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		if (node.children[0].kind !== "variable") {
			this.error("default needs a $variable");
			return undefined;
		}
		const variable = this.findVariable(node.children[0]);
		if (variable === undefined) return undefined;
		const fallback = this.check(node.children[1], scope, candidate, bound);
		if (fallback === undefined) return undefined;
		let type: Type;
		if (isNumber(variable.type) && isNumber(fallback.type)) {
			type = widen(variable.type, fallback.type);
			// INFO: assigned, not set, so a re-check can clear the flag.
			node.widenToFloat = type === Type.Float;
		} else if (variable.type === fallback.type) {
			type = variable.type;
		} else {
			this.error(
				`default needs a ${typeName(variable.type)} fallback for $${node.children[0].text}`
			);
			return undefined;
		}
		return { type, whenTrue: bound, whenFalse: bound };
	}

	checkStatusMagnitude(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const seat = this.check(node.children[0], scope, candidate, bound);
		if (seat === undefined) return undefined;
		if (seat.type !== Type.Seat) {
			this.error("status_magnitude needs a seat");
			return undefined;
		}
		const status = this.check(node.children[1], scope, candidate, bound);
		if (status === undefined) return undefined;
		if (status.type !== Type.String) {
			this.error("status_magnitude needs a string status");
			return undefined;
		}
		return { type: Type.Int, whenTrue: bound, whenFalse: bound };
	}

	// INFO: `random(low, high)` draws from the seeded RNG; two literal bounds
	// that are already inverted can never be a valid range.
	checkRandom(node: Node, scope: Scope, candidate: Type, bound: Set<string>): Narrowed | undefined {
		for (const child of node.children) {
			const type = this.check(child, scope, candidate, bound);
			if (type === undefined) return undefined;
			if (type.type !== Type.Int) {
				this.error("random needs ints");
				return undefined;
			}
		}
		const low = integerLiteral(node.children[0]);
		const high = integerLiteral(node.children[1]);
		if (low !== undefined && high !== undefined && low > high) {
			this.error("random needs low <= high");
			return undefined;
		}
		return { type: Type.Int, whenTrue: bound, whenFalse: bound };
	}

	private checkSelector(node: Node, bound: Set<string>): Narrowed | undefined {
		const type = selectorType(node.text);
		if (type === undefined) {
			this.error(`unknown selector @${node.text}`, suggestClosest(node.text, SELECTOR_NAMES));
			return undefined;
		}
		for (const filter of node.children) {
			if (this.checkCondition(filter, entityOf(type), bound, true) === undefined) {
				return undefined;
			}
		}
		return { type, whenTrue: bound, whenFalse: bound };
	}

	// INFO: a filter and the condition argument of a set function are both
	// boolean predicates over the candidate, so they share one rule; only the
	// message differs.
	private checkCondition(
		node: Node,
		candidate: Type,
		bound: Set<string>,
		isFilter: boolean
	): Type | undefined {
		const type = this.check(node, "candidate", candidate, bound);
		if (type === undefined) return undefined;
		if (type.type !== Type.Bool) {
			const prefix = isFilter
				? "filter must be a boolean condition"
				: "condition must be a boolean";
			this.error(`${prefix}, got ${typeName(type.type)}`);
			return undefined;
		}
		return type.type;
	}

	private findVariable(node: Node): VariableInfo | undefined {
		const variable = this.schema.variables.get(node.text);
		if (variable === undefined) {
			this.error(
				`unknown variable $${node.text}`,
				suggestClosest(node.text, variableNames(this.schema))
			);
			return undefined;
		}
		return variable;
	}

	private checkVariable(node: Node, bound: Set<string>): Narrowed | undefined {
		const variable = this.findVariable(node);
		if (variable === undefined) return undefined;
		if (variable.optional && !bound.has(node.text)) {
			this.error(`variable $${node.text} may be unbound; guard it with defined($${node.text})`);
			return undefined;
		}
		return { type: variable.type, whenTrue: bound, whenFalse: bound };
	}

	private checkProperty(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const base = this.check(node.children[0], scope, candidate, bound);
		if (base === undefined) return undefined;
		if (isSet(base.type)) {
			this.error(setReadMessage(base.type));
			return undefined;
		}
		if (base.type === Type.Rule) {
			this.error("cannot read properties of a rule");
			return undefined;
		}
		if (propertiesOf(this.schema, base.type) === undefined) {
			this.error(`cannot read "${node.text}" on a value of type ${typeName(base.type)}`);
			return undefined;
		}
		return plain(this.lookupProperty(base.type, node.text), bound);
	}

	private lookupProperty(entity: Type, key: string): Type | undefined {
		const type = propertyTypeOf(this.schema, entity, key);
		if (type === undefined) {
			this.error(
				`unknown property "${key}" on ${typeName(entity)}`,
				suggestClosest(key, propertyNames(this.schema, entity))
			);
			return undefined;
		}
		return type;
	}

	private checkBareName(node: Node, scope: Scope, candidate: Type): Type | undefined {
		if (scope !== "candidate") {
			this.error(`bare name '${node.text}' is only valid inside [ ] or a set function condition`);
			return undefined;
		}
		return this.lookupProperty(candidate, node.text);
	}

	private checkUnary(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const operand = this.check(node.children[0], scope, candidate, bound);
		if (operand === undefined) return undefined;
		if (node.text === "-") {
			if (!isNumber(operand.type)) {
				this.error("operator - needs numbers");
				return undefined;
			}
			return { type: operand.type, whenTrue: bound, whenFalse: bound };
		}
		if (operand.type !== Type.Bool) {
			this.error("operator ! needs a boolean");
			return undefined;
		}
		// INFO: `!a` swaps the bindings that hold when it is true and false.
		return { type: Type.Bool, whenTrue: operand.whenFalse, whenFalse: operand.whenTrue };
	}

	private checkBinary(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>
	): Narrowed | undefined {
		const symbol = node.text;
		if (symbol === "&&" || symbol === "||") {
			return this.checkLogical(node, scope, candidate, bound, symbol === "&&");
		}
		const left = this.check(node.children[0], scope, candidate, bound);
		if (left === undefined) return undefined;
		const right = this.check(node.children[1], scope, candidate, bound);
		if (right === undefined) return undefined;

		if (symbol === "+" || symbol === "-" || symbol === "*" || symbol === "/") {
			if (!isNumber(left.type) || !isNumber(right.type)) {
				this.error(`operator ${symbol} needs numbers`);
				return undefined;
			}
			if (symbol === "/" && isZeroLiteral(node.children[1])) {
				this.error("division by zero");
				return undefined;
			}
			return { type: widen(left.type, right.type), whenTrue: bound, whenFalse: bound };
		}
		if (symbol === "%") {
			if (left.type !== Type.Int || right.type !== Type.Int) {
				this.error("operator % needs ints");
				return undefined;
			}
			if (isZeroLiteral(node.children[1])) {
				this.error("division by zero");
				return undefined;
			}
			return { type: Type.Int, whenTrue: bound, whenFalse: bound };
		}
		if (symbol === "==" || symbol === "!=") {
			// INFO: numbers compare across int and float, so only a difference
			// between two other types is a mismatch.
			if (left.type !== right.type && (!isNumber(left.type) || !isNumber(right.type))) {
				this.error(
					`operator ${symbol} cannot compare ${typeName(left.type)} with ${typeName(right.type)}`
				);
				return undefined;
			}
			return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
		}
		if (symbol === "<" || symbol === "<=" || symbol === ">" || symbol === ">=") {
			// INFO: v1 orders neither strings nor sets, so both need numbers.
			if (!isNumber(left.type) || !isNumber(right.type)) {
				if (
					isSet(left.type) ||
					isSet(right.type) ||
					left.type === Type.String ||
					right.type === Type.String
				) {
					this.error(`operator ${symbol} needs numbers`);
				} else {
					this.error(`cannot compare ${typeName(left.type)} with ${typeName(right.type)}`);
				}
				return undefined;
			}
			return { type: Type.Bool, whenTrue: bound, whenFalse: bound };
		}
		this.error(`unsupported operator ${symbol}`);
		return undefined;
	}

	// INFO: `a && b` checks `b` with the variables `a` binds when true; `a || b`
	// checks `b` with the variables `a` binds when false.
	private checkLogical(
		node: Node,
		scope: Scope,
		candidate: Type,
		bound: Set<string>,
		isAnd: boolean
	): Narrowed | undefined {
		const left = this.check(node.children[0], scope, candidate, bound);
		if (left === undefined) return undefined;
		if (left.type !== Type.Bool) {
			this.error(`operator ${node.text} needs booleans`);
			return undefined;
		}
		const branch = isAnd ? left.whenTrue : left.whenFalse;
		const right = this.check(node.children[1], scope, candidate, branch);
		if (right === undefined) return undefined;
		if (right.type !== Type.Bool) {
			this.error(`operator ${node.text} needs booleans`);
			return undefined;
		}
		if (isAnd) {
			return {
				type: Type.Bool,
				whenTrue: right.whenTrue,
				whenFalse: intersect(left.whenFalse, right.whenFalse)
			};
		}
		return {
			type: Type.Bool,
			whenTrue: intersect(left.whenTrue, right.whenTrue),
			whenFalse: right.whenFalse
		};
	}
}

function integerLiteral(node: Node): bigint | undefined {
	if (node.kind !== "literal") return undefined;
	return typeof node.literal === "bigint" ? node.literal : undefined;
}

export function checkExpression(
	source: string,
	schema: Schema,
	expected: Type | undefined,
	file: string,
	pointer: string,
	initial?: GuardState
): CheckResult {
	const parsed = parseExpression(source);
	if (parsed.error !== undefined) {
		return {
			diagnostics: [
				{
					file,
					pointer,
					message: formatParseError(parsed.error),
					suggestion: ""
				}
			],
			nodeCount: 0,
			boundWhenTrue: new Set(),
			boundWhenFalse: new Set()
		};
	}
	if (parsed.root === undefined) {
		return {
			diagnostics: [{ file, pointer, message: "internal checker error", suggestion: "" }],
			nodeCount: 0,
			boundWhenTrue: new Set(),
			boundWhenFalse: new Set()
		};
	}
	return checkParsedExpression(
		parsed.root,
		schema,
		expected,
		file,
		pointer,
		initial ?? { bound: new Set() }
	);
}

export function checkParsedExpression(
	root: Node,
	schema: Schema,
	expected: Type | undefined,
	file: string,
	pointer: string,
	initial: GuardState
): CheckResult {
	const nodeCount = countNodes(root);
	if (nodeCount > MAXIMUM_EXPRESSION_NODES) {
		return {
			diagnostics: [
				{
					file,
					pointer,
					message: `expression has ${nodeCount} nodes; the limit is ${MAXIMUM_EXPRESSION_NODES}`,
					suggestion: ""
				}
			],
			nodeCount,
			boundWhenTrue: new Set(),
			boundWhenFalse: new Set()
		};
	}

	const checker = new Checker(schema, expected, file, pointer, initial);
	const type = checker.checkRoot(root);
	const result: CheckResult = {
		type,
		diagnostics: checker.takeDiagnostics(),
		nodeCount,
		boundWhenTrue: checker.boundTrue(),
		boundWhenFalse: checker.boundFalse()
	};
	// INFO: a checker path that returns no type must leave a reason behind.
	if (result.type === undefined && result.diagnostics.length === 0) {
		result.diagnostics.push({ file, pointer, message: "internal checker error", suggestion: "" });
	}
	return result;
}

export function checkAssignment(
	source: string,
	schema: Schema,
	file: string,
	pointer: string,
	initial?: GuardState
): Diagnostic[] {
	const parsed = parseAssignment(source);
	if (parsed.error !== undefined) {
		return [{ file, pointer, message: formatParseError(parsed.error), suggestion: "" }];
	}
	if (parsed.assignment === undefined) {
		return [{ file, pointer, message: "internal checker error", suggestion: "" }];
	}
	return checkParsedAssignment(
		parsed.assignment,
		schema,
		file,
		pointer,
		initial ?? { bound: new Set() }
	);
}

export function checkParsedAssignment(
	assignment: Assignment,
	schema: Schema,
	file: string,
	pointer: string,
	initial: GuardState
): Diagnostic[] {
	const nodeCount = countNodes(assignment.target) + countNodes(assignment.value);
	if (nodeCount > MAXIMUM_EXPRESSION_NODES) {
		return [
			{
				file,
				pointer,
				message: `expression has ${nodeCount} nodes; the limit is ${MAXIMUM_EXPRESSION_NODES}`,
				suggestion: ""
			}
		];
	}
	const checker = new Checker(schema, undefined, file, pointer, initial);
	return checker.checkAssignment(assignment);
}
