// INFO: the `uni_expr` evaluator, a port of `src/match/expr/evaluator.cpp`.
// Ints are BigInt and every int operation is range-checked; `/` and `%` follow
// C++ truncation; a NaN is `not_a_number` and an infinity `float_overflow`.

import type { Assignment, Node } from "./parser";
import { assignmentOperatorSymbol, countNodes } from "./parser";
import { Type, selectorType, typeName } from "./types";
import type { EntityRef, Value } from "./types";
import {
	boolValue,
	entitySetValue,
	entityValue,
	floatValue,
	intValue,
	stringValue
} from "./types";

export const MAXIMUM_EXPRESSION_NODES = 256;

const INT64_MIN = -(2n ** 63n);
const INT64_MAX = 2n ** 63n - 1n;

export type EvalErrorCode =
	| "division_by_zero"
	| "integer_overflow"
	| "float_overflow"
	| "not_a_number"
	| "empty_selector"
	| "unbound_variable"
	| "unknown_property"
	| "invalid_range"
	| "expression_too_large"
	| "type_mismatch"
	| "write_failed";

export interface EvalError {
	code: EvalErrorCode;
	message: string;
}

export type EvalResult = Value | EvalError;

export function isEvalError(result: EvalResult): result is EvalError {
	return "code" in result;
}

// INFO: the runtime side of an expression: which entities the selectors
// resolve to, what properties and variables hold, and the seeded match RNG.
export interface EvalContext {
	resolveSelector(name: string): EntityRef[];
	readProperty(entity: EntityRef, key: string): Value | undefined;
	writeProperty(entity: EntityRef, key: string, value: Value): boolean;
	getVariable(name: string): Value | undefined;
	hasTag(entity: EntityRef, tag: string): boolean;
	random(low: bigint, high: bigint): bigint;
	statusMagnitude(seat: EntityRef, status: string): bigint;
}

function fail(code: EvalErrorCode, message: string): EvalError {
	return { code, message };
}

function isNumber(value: Value): boolean {
	return value.kind === "int" || value.kind === "float";
}

function isFloat(value: Value): boolean {
	return value.kind === "float";
}

function isNotANumber(value: Value): boolean {
	return value.kind === "float" && Number.isNaN(value.value);
}

// INFO: an int widens to a float; there is no implicit float to int.
function asFloat(value: Value): number {
	return value.kind === "float" ? value.value : Number(value.kind === "int" ? value.value : 0n);
}

// INFO: applies the checker's widening hint to a value that may be an int.
function widenIntToFloat(value: Value): Value {
	return value.kind === "int" ? floatValue(Number(value.value)) : value;
}

function valueName(value: Value): string {
	if (value.kind === "entity") return typeName(value.value.kind);
	if (value.kind === "bool") return "bool";
	if (value.kind === "int") return "int";
	if (value.kind === "float") return "float";
	if (value.kind === "string") return "string";
	if (value.kind === "member_set") return "member_set";
	if (value.kind === "entity_set") {
		if (value.value.length === 0) return "set";
		return value.value[0].kind === Type.Seat ? "seat set" : "card set";
	}
	return "set";
}

// INFO: every int operation checks overflow so the result is an error, never
// wrapped.
function checkedInt(value: bigint): bigint | undefined {
	return value >= INT64_MIN && value <= INT64_MAX ? value : undefined;
}

function plus(left: bigint, right: bigint): bigint | undefined {
	return checkedInt(left + right);
}

function minus(left: bigint, right: bigint): bigint | undefined {
	return checkedInt(left - right);
}

function times(left: bigint, right: bigint): bigint | undefined {
	return checkedInt(left * right);
}

function negate(value: bigint): bigint | undefined {
	return minus(0n, value);
}

// INFO: every float result is checked: NaN is not_a_number, an infinity is a
// float overflow.
function checkedFloat(value: number): EvalResult {
	if (Number.isNaN(value)) return fail("not_a_number", "arithmetic produced not a number");
	if (!Number.isFinite(value)) return fail("float_overflow", "float overflow");
	return floatValue(value);
}

function literalValue(node: Node): EvalResult {
	if (typeof node.literal === "boolean") return boolValue(node.literal);
	if (typeof node.literal === "bigint") return intValue(node.literal);
	if (typeof node.literal === "number") return floatValue(node.literal);
	if (typeof node.literal === "string") return stringValue(node.literal);
	return fail("type_mismatch", "unsupported expression");
}

function variableValue(node: Node, context: EvalContext): EvalResult {
	const variable = context.getVariable(node.text);
	if (variable === undefined) {
		return fail("unbound_variable", `variable $${node.text} is not bound`);
	}
	return variable;
}

// INFO: a per-candidate predicate. A leaf error is returned as-is; a
// non-boolean result reports the caller's mismatch message, with the value's
// type appended when `describeValue` is set.
function evaluatePredicate(
	predicate: Node,
	context: EvalContext,
	entity: EntityRef,
	mismatchMessage: string,
	describeValue: boolean
): EvalResult {
	const result = evaluateNode(predicate, context, entity);
	if (isEvalError(result)) return result;
	if (result.kind !== "bool") {
		if (describeValue) {
			return fail("type_mismatch", `${mismatchMessage}, got ${valueName(result)}`);
		}
		return fail("type_mismatch", mismatchMessage);
	}
	return boolValue(result.value);
}

function selectorValue(node: Node, context: EvalContext): EvalResult {
	const resolved = context.resolveSelector(node.text);
	// INFO: a filter runs once per candidate; a bare name reads the candidate's
	// property, while other selectors keep their outer meaning.
	const result: EntityRef[] = [];
	for (const entity of resolved) {
		if (node.children.length === 0) {
			result.push(entity);
			continue;
		}
		const predicate = evaluatePredicate(
			node.children[0],
			context,
			entity,
			`filter on @${node.text} must be a boolean`,
			false
		);
		if (isEvalError(predicate)) return predicate;
		if (predicate.kind === "bool" && predicate.value) result.push(entity);
	}
	// INFO: the static selector type decides: a set selector is always a vector
	// even when it holds one entity, while a single selector is one entity or
	// empty_selector when it finds nothing.
	const type = selectorType(node.text);
	if (type === Type.SeatSet || type === Type.CardSet) return entitySetValue(result);
	if (result.length === 0) return fail("empty_selector", `@${node.text} selects no seats`);
	return entityValue(result[0]);
}

// INFO: a single-entity argument must yield exactly one entity. An empty
// selector reports empty_selector; several entities and any other value report
// the caller's mismatch message.
function expectSingleEntity(value: Value, node: Node, mismatchMessage: string): EvalResult {
	if (value.kind === "entity") return value;
	if (value.kind === "entity_set") {
		if (value.value.length === 0) {
			const name = node.kind === "selector" ? `@${node.text}` : "the selector";
			return fail("empty_selector", `${name} selects no seats`);
		}
		if (value.value.length > 1) return fail("type_mismatch", mismatchMessage);
		return entityValue(value.value[0]);
	}
	return fail("type_mismatch", mismatchMessage);
}

function propertyValue(
	node: Node,
	context: EvalContext,
	candidate: EntityRef | undefined
): EvalResult {
	const base = evaluateNode(node.children[0], context, candidate);
	if (isEvalError(base)) return base;
	const key = node.text;
	if (base.kind !== "entity" && base.kind !== "entity_set") {
		return fail("type_mismatch", `cannot read "${key}" on a value of type ${valueName(base)}`);
	}
	const single = expectSingleEntity(
		base,
		node.children[0],
		"reading a property of a seat set; use count(), any(), all(), sum() or a single-seat selector"
	);
	if (isEvalError(single)) return single;
	if (single.kind !== "entity") return fail("type_mismatch", "a selector must yield an entity");
	const property = context.readProperty(single.value, key);
	if (property === undefined) {
		return fail("unknown_property", `unknown property "${key}" on ${typeName(single.value.kind)}`);
	}
	return property;
}

function unaryValue(
	node: Node,
	context: EvalContext,
	candidate: EntityRef | undefined
): EvalResult {
	const operandResult = evaluateNode(node.children[0], context, candidate);
	if (isEvalError(operandResult)) return operandResult;
	const operand = operandResult;
	if (node.text === "-") {
		if (operand.kind === "int") {
			const negated = negate(operand.value);
			if (negated === undefined) return fail("integer_overflow", "integer overflow");
			return intValue(negated);
		}
		if (operand.kind === "float") return checkedFloat(-operand.value);
		return fail("type_mismatch", "operator - needs numbers");
	}
	if (node.text === "!") {
		if (operand.kind !== "bool") return fail("type_mismatch", "operator ! needs a boolean");
		return boolValue(!operand.value);
	}
	return fail("type_mismatch", `unsupported operator ${node.text}`);
}

// INFO: `&&` and `||` evaluate the right operand only when the left one does
// not decide the result, so a guarded read after them never runs.
function logicalValue(
	node: Node,
	context: EvalContext,
	candidate: EntityRef | undefined
): EvalResult {
	const symbol = node.text;
	const leftResult = evaluateNode(node.children[0], context, candidate);
	if (isEvalError(leftResult)) return leftResult;
	if (leftResult.kind !== "bool") {
		return fail("type_mismatch", `operator ${symbol} needs booleans`);
	}
	if ((symbol === "&&" && !leftResult.value) || (symbol === "||" && leftResult.value)) {
		return boolValue(leftResult.value);
	}
	const rightResult = evaluateNode(node.children[1], context, candidate);
	if (isEvalError(rightResult)) return rightResult;
	if (rightResult.kind !== "bool") {
		return fail("type_mismatch", `operator ${symbol} needs booleans`);
	}
	return boolValue(rightResult.value);
}

function orderedCompare(symbol: string, left: bigint | number, right: bigint | number): EvalResult {
	if (symbol === "<") return boolValue(left < right);
	if (symbol === "<=") return boolValue(left <= right);
	if (symbol === ">") return boolValue(left > right);
	return boolValue(left >= right);
}

// INFO: seat sets and card sets compare as sets, not in context order.
function entitySetsEqual(left: readonly EntityRef[], right: readonly EntityRef[]): boolean {
	if (left.length !== right.length) return false;
	const sort = (entities: readonly EntityRef[]) =>
		[...entities].sort((a, b) => (a.kind === b.kind ? a.id - b.id : a.kind < b.kind ? -1 : 1));
	const sortedLeft = sort(left);
	const sortedRight = sort(right);
	return sortedLeft.every(
		(entity, index) =>
			entity.kind === sortedRight[index].kind && entity.id === sortedRight[index].id
	);
}

function compare(symbol: string, left: Value, right: Value): EvalResult {
	if (symbol === "==" || symbol === "!=") {
		let equal = false;
		if (left.kind === "int" && right.kind === "int") {
			equal = left.value === right.value;
		} else if (isNumber(left) && isNumber(right)) {
			equal = asFloat(left) === asFloat(right);
		} else if (left.kind === right.kind) {
			switch (left.kind) {
				case "entity_set":
					equal = right.kind === "entity_set" && entitySetsEqual(left.value, right.value);
					break;
				case "member_set":
					equal =
						right.kind === "member_set" &&
						left.value.size === right.value.size &&
						[...left.value].every((member) => right.value.has(member));
					break;
				case "entity":
					equal =
						right.kind === "entity" &&
						left.value.kind === right.value.kind &&
						left.value.id === right.value.id;
					break;
				case "bool":
					equal = right.kind === "bool" && left.value === right.value;
					break;
				case "string":
					equal = right.kind === "string" && left.value === right.value;
					break;
				default:
					equal = false;
			}
		} else {
			return fail(
				"type_mismatch",
				`operator ${symbol} cannot compare ${valueName(left)} with ${valueName(right)}`
			);
		}
		return boolValue(symbol === "==" ? equal : !equal);
	}
	if (left.kind === "int" && right.kind === "int") {
		return orderedCompare(symbol, left.value, right.value);
	}
	if (isNumber(left) && isNumber(right)) {
		return orderedCompare(symbol, asFloat(left), asFloat(right));
	}
	return fail("type_mismatch", `operator ${symbol} needs numbers`);
}

export function applyBinary(symbol: string, left: Value, right: Value): EvalResult {
	if (symbol === "%") {
		if (left.kind !== "int" || right.kind !== "int") {
			return fail("type_mismatch", "operator % needs ints");
		}
		if (right.value === 0n) return fail("division_by_zero", "division by zero");
		if (left.value === INT64_MIN && right.value === -1n) {
			return fail("integer_overflow", "integer overflow");
		}
		return intValue(left.value % right.value);
	}
	if (symbol === "/") {
		if (left.kind === "int" && right.kind === "int") {
			if (right.value === 0n) return fail("division_by_zero", "division by zero");
			if (left.value === INT64_MIN && right.value === -1n) {
				return fail("integer_overflow", "integer overflow");
			}
			return intValue(left.value / right.value);
		}
		if (!isNumber(left) || !isNumber(right)) {
			return fail("type_mismatch", "operator / needs numbers");
		}
		const leftFloat = asFloat(left);
		const rightFloat = asFloat(right);
		if (rightFloat === 0.0) return fail("division_by_zero", "division by zero");
		return checkedFloat(leftFloat / rightFloat);
	}
	if (symbol === "+" || symbol === "-" || symbol === "*") {
		if (!isNumber(left) || !isNumber(right)) {
			return fail("type_mismatch", `operator ${symbol} needs numbers`);
		}
		if (isFloat(left) || isFloat(right)) {
			const leftFloat = asFloat(left);
			const rightFloat = asFloat(right);
			if (symbol === "+") return checkedFloat(leftFloat + rightFloat);
			if (symbol === "-") return checkedFloat(leftFloat - rightFloat);
			return checkedFloat(leftFloat * rightFloat);
		}
		if (left.kind !== "int" || right.kind !== "int") {
			return fail("type_mismatch", `operator ${symbol} needs numbers`);
		}
		const result =
			symbol === "+"
				? plus(left.value, right.value)
				: symbol === "-"
					? minus(left.value, right.value)
					: times(left.value, right.value);
		if (result === undefined) return fail("integer_overflow", "integer overflow");
		return intValue(result);
	}
	return compare(symbol, left, right);
}

function binaryValue(
	node: Node,
	context: EvalContext,
	candidate: EntityRef | undefined
): EvalResult {
	if (node.text === "&&" || node.text === "||") return logicalValue(node, context, candidate);
	const leftResult = evaluateNode(node.children[0], context, candidate);
	if (isEvalError(leftResult)) return leftResult;
	const rightResult = evaluateNode(node.children[1], context, candidate);
	if (isEvalError(rightResult)) return rightResult;
	return applyBinary(node.text, leftResult, rightResult);
}

// INFO: count, any, all and sum share the first argument, a set. A member set
// only supports count and any, without a condition.
function evaluateSetFunction(
	name: string,
	node: Node,
	context: EvalContext,
	candidate: EntityRef | undefined
): EvalResult {
	if (node.children.length === 0) return fail("type_mismatch", `${name} needs a set`);
	const setResult = evaluateNode(node.children[0], context, candidate);
	if (isEvalError(setResult)) return setResult;
	if (setResult.kind === "member_set") {
		if (name === "count" && node.children.length === 1) {
			return intValue(BigInt(setResult.value.size));
		}
		if (name === "any" && node.children.length === 1) {
			return boolValue(setResult.value.size > 0);
		}
		return fail("type_mismatch", `${name} needs a seat set or card set for a condition`);
	}
	if (setResult.kind !== "entity_set") return fail("type_mismatch", `${name} needs a set`);
	const entities = setResult.value;
	const conditionMessage = "condition must be a boolean";

	if (name === "count") {
		if (node.children.length === 1) return intValue(BigInt(entities.length));
		let matches = 0n;
		for (const entity of entities) {
			const predicate = evaluatePredicate(
				node.children[1],
				context,
				entity,
				conditionMessage,
				true
			);
			if (isEvalError(predicate)) return predicate;
			if (predicate.kind === "bool" && predicate.value) matches += 1n;
		}
		return intValue(matches);
	}
	if (name === "any") {
		if (node.children.length === 1) return boolValue(entities.length > 0);
		for (const entity of entities) {
			const predicate = evaluatePredicate(
				node.children[1],
				context,
				entity,
				conditionMessage,
				true
			);
			if (isEvalError(predicate)) return predicate;
			if (predicate.kind === "bool" && predicate.value) return boolValue(true);
		}
		return boolValue(false);
	}
	if (name === "all") {
		if (node.children.length < 2) return fail("type_mismatch", "all needs a condition");
		for (const entity of entities) {
			const predicate = evaluatePredicate(
				node.children[1],
				context,
				entity,
				conditionMessage,
				true
			);
			if (isEvalError(predicate)) return predicate;
			if (predicate.kind === "bool" && !predicate.value) return boolValue(false);
		}
		// INFO: an empty set is vacuously true.
		return boolValue(true);
	}
	// INFO: sum accumulates ints exactly and widens to float on the first float.
	if (node.children.length < 2) {
		return fail("type_mismatch", "sum needs a value expression");
	}
	// INFO: a float value type makes even an empty sum 0.0.
	let isFloatSum = node.widenToFloat;
	let intSum = 0n;
	let floatSum = 0.0;
	for (const entity of entities) {
		const valueResult = evaluateNode(node.children[1], context, entity);
		if (isEvalError(valueResult)) return valueResult;
		if (!isNumber(valueResult)) {
			return fail("type_mismatch", "sum needs a number expression");
		}
		if (isFloat(valueResult)) {
			if (!isFloatSum) {
				floatSum = Number(intSum);
				isFloatSum = true;
			}
			floatSum += asFloat(valueResult);
		} else if (valueResult.kind === "int") {
			if (isFloatSum) {
				floatSum += Number(valueResult.value);
			} else {
				const added = plus(intSum, valueResult.value);
				if (added === undefined) return fail("integer_overflow", "integer overflow");
				intSum = added;
			}
		}
	}
	if (isFloatSum) return checkedFloat(floatSum);
	return intValue(intSum);
}

function roundHalfAwayFromZero(value: number): number {
	return value < 0 ? -Math.round(-value) : Math.round(value);
}

function callValue(node: Node, context: EvalContext, candidate: EntityRef | undefined): EvalResult {
	const name = node.text;
	if (name === "defined") {
		if (node.children.length !== 1 || node.children[0].kind !== "variable") {
			return fail("type_mismatch", "defined needs a $variable");
		}
		return boolValue(context.getVariable(node.children[0].text) !== undefined);
	}
	if (name === "default") {
		if (node.children.length !== 2 || node.children[0].kind !== "variable") {
			return fail("type_mismatch", "default needs a $variable");
		}
		const variable = context.getVariable(node.children[0].text);
		const result =
			variable !== undefined ? variable : evaluateNode(node.children[1], context, candidate);
		if (isEvalError(result)) return result;
		// INFO: the checker widens a mixed pair to float, so the int side of it
		// becomes a double here.
		if (node.widenToFloat) return widenIntToFloat(result);
		return result;
	}
	if (name === "if") {
		if (node.children.length !== 3) {
			return fail("type_mismatch", "if takes a condition and two branches");
		}
		const condition = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(condition)) return condition;
		if (condition.kind !== "bool") return fail("type_mismatch", "if needs a bool condition");
		const branch = evaluateNode(node.children[condition.value ? 1 : 2], context, candidate);
		if (isEvalError(branch)) return branch;
		if (node.widenToFloat) return widenIntToFloat(branch);
		return branch;
	}
	// INFO: numeric helpers
	if (name === "min" || name === "max") {
		if (node.children.length < 2) {
			return fail(
				"type_mismatch",
				`${name} takes at least 2 arguments, got ${node.children.length}`
			);
		}
		let result = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(result)) return result;
		for (let index = 1; index < node.children.length; index += 1) {
			const next = evaluateNode(node.children[index], context, candidate);
			if (isEvalError(next)) return next;
			if (!isNumber(result) || !isNumber(next)) {
				return fail("type_mismatch", `${name} needs numbers`);
			}
			// INFO: a NaN operand makes min/max not a number whatever its
			// position.
			if (isNotANumber(result) || isNotANumber(next)) {
				return fail("not_a_number", `${name} got not a number`);
			}
			const mixed = isFloat(result) || isFloat(next);
			let chooseRight = false;
			if (mixed) {
				const leftFloat = asFloat(result);
				const rightFloat = asFloat(next);
				chooseRight = name === "min" ? rightFloat < leftFloat : rightFloat > leftFloat;
			} else if (result.kind === "int" && next.kind === "int") {
				chooseRight = name === "min" ? next.value < result.value : next.value > result.value;
			}
			if (chooseRight) result = next;
			// INFO: the checker widens a mixture to float, so the result follows.
			if (mixed) result = floatValue(asFloat(result));
		}
		return result;
	}
	if (name === "clamp") {
		if (node.children.length !== 3) {
			return fail("type_mismatch", `clamp takes 3 arguments, got ${node.children.length}`);
		}
		const valueResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(valueResult)) return valueResult;
		const lowResult = evaluateNode(node.children[1], context, candidate);
		if (isEvalError(lowResult)) return lowResult;
		const highResult = evaluateNode(node.children[2], context, candidate);
		if (isEvalError(highResult)) return highResult;
		if (!isNumber(valueResult) || !isNumber(lowResult) || !isNumber(highResult)) {
			return fail("type_mismatch", "clamp needs numbers");
		}
		// INFO: a NaN bound or value makes clamp not a number whatever its
		// position.
		if (isNotANumber(valueResult) || isNotANumber(lowResult) || isNotANumber(highResult)) {
			return fail("not_a_number", "clamp got not a number");
		}
		if (isFloat(valueResult) || isFloat(lowResult) || isFloat(highResult)) {
			let clamped = asFloat(valueResult);
			const lowFloat = asFloat(lowResult);
			const highFloat = asFloat(highResult);
			if (clamped < lowFloat) clamped = lowFloat;
			if (clamped > highFloat) clamped = highFloat;
			return checkedFloat(clamped);
		}
		if (valueResult.kind !== "int" || lowResult.kind !== "int" || highResult.kind !== "int") {
			return fail("type_mismatch", "clamp needs numbers");
		}
		let clamped = valueResult.value;
		if (clamped < lowResult.value) clamped = lowResult.value;
		if (clamped > highResult.value) clamped = highResult.value;
		return intValue(clamped);
	}
	if (name === "abs") {
		if (node.children.length !== 1) {
			return fail("type_mismatch", `abs takes 1 argument, got ${node.children.length}`);
		}
		const operandResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(operandResult)) return operandResult;
		if (operandResult.kind === "int") {
			if (operandResult.value === INT64_MIN) {
				return fail("integer_overflow", "integer overflow");
			}
			return intValue(operandResult.value < 0n ? -operandResult.value : operandResult.value);
		}
		if (operandResult.kind === "float") return checkedFloat(Math.abs(operandResult.value));
		return fail("type_mismatch", "abs needs numbers");
	}
	if (name === "floor" || name === "ceil" || name === "round") {
		if (node.children.length !== 1) {
			return fail("type_mismatch", `${name} takes 1 argument, got ${node.children.length}`);
		}
		const operandResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(operandResult)) return operandResult;
		if (operandResult.kind === "int") return intValue(operandResult.value);
		if (operandResult.kind === "float") {
			let result = 0.0;
			if (name === "floor") result = Math.floor(operandResult.value);
			else if (name === "ceil") result = Math.ceil(operandResult.value);
			else result = roundHalfAwayFromZero(operandResult.value);
			// INFO: a NaN result cannot convert to an int.
			if (Number.isNaN(result)) {
				return fail("not_a_number", "rounding produced not a number");
			}
			// INFO: the upper bound is exclusive because 2^63 itself is out of
			// range.
			if (!(result >= -9223372036854775808.0 && result < 9223372036854775808.0)) {
				return fail("integer_overflow", "integer overflow");
			}
			return intValue(BigInt(result));
		}
		return fail("type_mismatch", `${name} needs numbers`);
	}

	if (name === "count" || name === "any" || name === "all" || name === "sum") {
		return evaluateSetFunction(name, node, context, candidate);
	}

	if (name === "contains") {
		if (node.children.length !== 2) {
			return fail("type_mismatch", `contains takes 2 arguments, got ${node.children.length}`);
		}
		const setResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(setResult)) return setResult;
		const memberResult = evaluateNode(node.children[1], context, candidate);
		if (isEvalError(memberResult)) return memberResult;
		if (setResult.kind === "entity_set") {
			const single = expectSingleEntity(memberResult, node.children[1], "contains needs an entity");
			if (isEvalError(single)) return single;
			if (single.kind !== "entity") return fail("type_mismatch", "contains needs an entity");
			const wanted = single.value;
			for (const entity of setResult.value) {
				if (entity.kind === wanted.kind && entity.id === wanted.id) return boolValue(true);
			}
			return boolValue(false);
		}
		if (setResult.kind === "member_set") {
			if (memberResult.kind !== "member_set") {
				return fail("type_mismatch", "contains needs a member_set");
			}
			for (const member of memberResult.value) {
				if (!setResult.value.has(member)) return boolValue(false);
			}
			return boolValue(true);
		}
		return fail("type_mismatch", "contains needs a set");
	}

	if (name === "shares") {
		if (node.children.length !== 2) {
			return fail("type_mismatch", `shares takes 2 arguments, got ${node.children.length}`);
		}
		const leftResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(leftResult)) return leftResult;
		const rightResult = evaluateNode(node.children[1], context, candidate);
		if (isEvalError(rightResult)) return rightResult;
		if (leftResult.kind !== "member_set" || rightResult.kind !== "member_set") {
			return fail("type_mismatch", "shares needs member sets");
		}
		for (const member of leftResult.value) {
			if (rightResult.value.has(member)) return boolValue(true);
		}
		return boolValue(false);
	}

	if (name === "has_tag") {
		if (node.children.length !== 2) {
			return fail("type_mismatch", `has_tag takes 2 arguments, got ${node.children.length}`);
		}
		const targetResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(targetResult)) return targetResult;
		const tagResult = evaluateNode(node.children[1], context, candidate);
		if (isEvalError(tagResult)) return tagResult;
		if (tagResult.kind !== "string") {
			return fail("type_mismatch", "has_tag needs a string tag");
		}
		const entityResult = expectSingleEntity(
			targetResult,
			node.children[0],
			"has_tag needs a card or a rule"
		);
		if (isEvalError(entityResult)) return entityResult;
		if (entityResult.kind !== "entity") {
			return fail("type_mismatch", "has_tag needs a card or a rule");
		}
		return boolValue(context.hasTag(entityResult.value, tagResult.value));
	}

	if (name === "status_magnitude") {
		if (node.children.length !== 2) {
			return fail(
				"type_mismatch",
				`status_magnitude takes 2 arguments, got ${node.children.length}`
			);
		}
		const seatResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(seatResult)) return seatResult;
		const statusResult = evaluateNode(node.children[1], context, candidate);
		if (isEvalError(statusResult)) return statusResult;
		if (statusResult.kind !== "string") {
			return fail("type_mismatch", "status_magnitude needs a string status");
		}
		const entityResult = expectSingleEntity(
			seatResult,
			node.children[0],
			"status_magnitude needs a seat"
		);
		if (isEvalError(entityResult)) return entityResult;
		if (entityResult.kind !== "entity") {
			return fail("type_mismatch", "status_magnitude needs a seat");
		}
		return intValue(context.statusMagnitude(entityResult.value, statusResult.value));
	}

	if (name === "random") {
		if (node.children.length !== 2) {
			return fail("type_mismatch", `random takes 2 arguments, got ${node.children.length}`);
		}
		const lowResult = evaluateNode(node.children[0], context, candidate);
		if (isEvalError(lowResult)) return lowResult;
		const highResult = evaluateNode(node.children[1], context, candidate);
		if (isEvalError(highResult)) return highResult;
		if (lowResult.kind !== "int" || highResult.kind !== "int") {
			return fail("type_mismatch", "random needs ints");
		}
		// INFO: an empty range is a runtime error; the context RNG never runs.
		if (lowResult.value > highResult.value) {
			return fail("invalid_range", "random needs a low bound not above its high bound");
		}
		return intValue(context.random(lowResult.value, highResult.value));
	}

	return fail("type_mismatch", `unknown function "${name}"`);
}

function bareNameValue(
	node: Node,
	context: EvalContext,
	candidate: EntityRef | undefined
): EvalResult {
	if (candidate === undefined) {
		return fail(
			"type_mismatch",
			`bare name '${node.text}' is only valid inside [ ] or a set function condition`
		);
	}
	const property = context.readProperty(candidate, node.text);
	if (property === undefined) {
		return fail(
			"unknown_property",
			`unknown property "${node.text}" on ${typeName(candidate.kind)}`
		);
	}
	return property;
}

function evaluateNode(node: Node, context: EvalContext, candidate?: EntityRef): EvalResult {
	switch (node.kind) {
		case "literal":
			return literalValue(node);
		case "selector":
			return selectorValue(node, context);
		case "variable":
			return variableValue(node, context);
		case "property":
			return propertyValue(node, context, candidate);
		case "call":
			return callValue(node, context, candidate);
		case "unary":
			return unaryValue(node, context, candidate);
		case "binary":
			return binaryValue(node, context, candidate);
		case "bare_name":
			return bareNameValue(node, context, candidate);
	}
	return fail("type_mismatch", "unsupported expression");
}

export function evaluate(root: Node, context: EvalContext): EvalResult {
	// INFO: a caller may evaluate a tree the checker never saw, so the node
	// budget is applied here too, counted once for the whole tree.
	const nodeCount = countNodes(root);
	if (nodeCount > MAXIMUM_EXPRESSION_NODES) {
		return {
			code: "expression_too_large",
			message: `expression has ${nodeCount} nodes; the limit is ${MAXIMUM_EXPRESSION_NODES}`
		};
	}
	const result = evaluateNode(root, context);
	if (root.widenToFloat && !isEvalError(result)) return widenIntToFloat(result);
	return result;
}

export function applyAssignment(
	assignment: Assignment,
	context: EvalContext
): EvalError | undefined {
	const target = assignment.target;
	const resolved = evaluateNode(target.children[0], context);
	if (isEvalError(resolved)) return resolved;
	const entities: EntityRef[] = [];
	if (resolved.kind === "entity") entities.push(resolved.value);
	else if (resolved.kind === "entity_set") entities.push(...resolved.value);
	else return fail("type_mismatch", "an assignment target must select entities");
	if (entities.length === 0) {
		const name =
			target.children[0].kind === "selector" ? `@${target.children[0].text}` : "the selector";
		return fail("empty_selector", `${name} selects no seats`);
	}
	// INFO: the value expression runs once, whatever the target; the write is
	// repeated per entity.
	const valueResult = evaluateNode(assignment.value, context);
	if (isEvalError(valueResult)) return valueResult;
	let value = valueResult;
	if (assignment.value.widenToFloat) value = widenIntToFloat(value);
	const key = target.text;
	const symbol = assignmentOperatorSymbol(assignment.op);
	// INFO: pass one computes every new value without writing, so an error on
	// any entity stops the step with no partial writes.
	const pending: Array<{ entity: EntityRef; value: Value }> = [];
	for (const entity of entities) {
		if (assignment.op === "set") {
			// INFO: a float slot receives a double, so an int value widens when
			// the property already holds a double.
			const current = context.readProperty(entity, key);
			if (current !== undefined && current.kind === "float" && value.kind === "int") {
				pending.push({ entity, value: floatValue(Number(value.value)) });
			} else {
				pending.push({ entity, value });
			}
			continue;
		}
		const current = context.readProperty(entity, key);
		if (current === undefined) {
			return fail("unknown_property", `unknown property "${key}" on ${typeName(entity.kind)}`);
		}
		const combined = applyBinary(symbol, current, value);
		if (isEvalError(combined)) return combined;
		pending.push({ entity, value: combined });
	}
	// INFO: pass two writes the computed values. A context must not fail a write
	// it accepted in readProperty, so a refusal is still an error.
	for (const entry of pending) {
		if (!context.writeProperty(entry.entity, key, entry.value)) {
			return fail("write_failed", `the context refused a write to "${key}"`);
		}
	}
	return undefined;
}

export function collectWrittenKeys(assignment: Assignment): string[] {
	// INFO: the checker guarantees a property target, so this is the one key.
	return assignment.target.kind === "property" ? [assignment.target.text] : [];
}
