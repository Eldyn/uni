import { describe, expect, it } from "vitest";
import { checkAssignment, checkParsedAssignment } from "$lib/expr/checker";
import { applyAssignment, collectWrittenKeys } from "$lib/expr/evaluator";
import type { EvalError } from "$lib/expr/evaluator";
import { formatParseError, parseAssignment } from "$lib/expr/parser";
import type { Assignment } from "$lib/expr/parser";
import { Type } from "$lib/expr/types";
import type { EntityRef, Schema, Value } from "$lib/expr/types";
import { intValue, makeTestSchema, FakeContext, kAna, kBo, kCy } from "./support";

const kFile = "mods/a/rules/x.json";
const kPointer = "/rule/steps/0/set";

// INFO: the shared test schema plus the writable properties the assignment
// tests need: a float, a boolean, a string and a card member slot.
function makeSchema(): Schema {
	const schema = makeTestSchema();
	schema.seatProperties.set("seat:score", Type.Float);
	schema.seatProperties.set("seat:multiplier", Type.Float);
	schema.seatProperties.set("seat:ready", Type.Bool);
	schema.seatProperties.set("seat:nickname", Type.String);
	schema.cardSlots.set("uni:marker", Type.MemberSet);
	return schema;
}

function check(source: string) {
	return checkAssignment(source, makeSchema(), kFile, kPointer);
}

function parse(source: string): Assignment {
	const result = parseAssignment(source);
	expect(result.error).toBeUndefined();
	if (result.assignment === undefined) throw new Error("expected an assignment");
	return result.assignment;
}

// INFO: the fake context has no match numeric property, so the compound case
// stores its current value and its result here. The per-seat maps give a
// writable integer and float property so a later seat can fail a computation.
class AssignmentContext extends FakeContext {
	growth = 2n;
	counters = new Map<EntityRef, bigint>();
	multipliers = new Map<EntityRef, number>();
	refuseWrites = false;

	readProperty(entity: EntityRef, key: string): Value | undefined {
		if (entity.kind === Type.Match && key === "tree:growth") return intValue(this.growth);
		if (key === "seat:counter") {
			const found = this.counters.get(entity);
			if (found !== undefined) return intValue(found);
		}
		if (key === "seat:multiplier") {
			const found = this.multipliers.get(entity);
			if (found !== undefined) return { kind: "float", value: found };
		}
		return super.readProperty(entity, key);
	}

	writeProperty(entity: EntityRef, key: string, value: Value): boolean {
		if (this.refuseWrites) return false;
		if (entity.kind === Type.Match && key === "tree:growth" && value.kind === "int") {
			this.growth = value.value;
		}
		if (key === "seat:counter" && value.kind === "int") {
			this.counters.set(entity, value.value);
		}
		if (key === "seat:multiplier" && value.kind === "float") {
			this.multipliers.set(entity, value.value);
		}
		return super.writeProperty(entity, key, value);
	}
}

function requireError(error: EvalError | undefined): EvalError {
	expect(error).toBeDefined();
	if (error === undefined) throw new Error("expected a runtime error");
	return error;
}

describe("expr assignment", () => {
	it("a namespaced property accepts its declared type", () => {
		expect(check("@next.axe:stunned = true")).toEqual([]);
	});

	it("the value must fit the property type", () => {
		expect(check("@next.axe:stunned = 1")[0].message).toBe("expected bool, got int");
	});

	it("a built-in property is read-only", () => {
		expect(check("@next.hand_size = 2")[0].message).toBe(
			"built-in property hand_size is read-only"
		);
	});

	it("a compound assignment rejects a float for an int", () => {
		expect(check("@match.tree:growth += 1.5")[0].message).toBe(
			"expected int, got float (use floor(), ceil() or round())"
		);
	});

	it("compound assignment reads then writes the current value", () => {
		const context = new AssignmentContext();
		const assignment = parse("@match.tree:growth += 1");
		expect(applyAssignment(assignment, context)).toBeUndefined();
		expect(context.growth).toBe(3n);
		expect(context.writeLog).toEqual(["tree:growth = 3 on match 0"]);
	});

	it("a filtered selector writes every selected seat", () => {
		const context = new AssignmentContext();
		const assignment = parse("@others[hand_size > 3].axe:stunned = true");
		expect(applyAssignment(assignment, context)).toBeUndefined();
		expect(context.writeLog).toEqual([
			"axe:stunned = true on seat 0",
			"axe:stunned = true on seat 2"
		]);
	});

	it("an empty target reports empty_selector and writes nothing", () => {
		const context = new AssignmentContext();
		const assignment = parse("@others[hand_size > 100].axe:stunned = true");
		expect(requireError(applyAssignment(assignment, context)).code).toBe("empty_selector");
		expect(context.writeLog).toEqual([]);
	});

	it("collect written keys is the target property once", () => {
		const assignment = parse("@others[hand_size > 3].axe:stunned = true");
		expect(collectWrittenKeys(assignment)).toEqual(["axe:stunned"]);
	});

	it("an int is accepted where a float property is expected", () => {
		expect(check("@next.seat:score = 1")).toEqual([]);
	});

	it("an int assigned to a float property widens to double", () => {
		const context = new AssignmentContext();
		context.multipliers.set(kAna, 0.0);
		const assignment = parse("@next.seat:multiplier = 1");
		expect(applyAssignment(assignment, context)).toBeUndefined();
		expect(context.multipliers.get(kAna)).toBe(1.0);
	});

	it("an int assigned to an unset float property widens to double", () => {
		const context = new AssignmentContext();
		const assignment = parse("@next.seat:multiplier = 1");
		expect(
			checkParsedAssignment(assignment, makeSchema(), kFile, kPointer, {
				bound: new Set()
			})
		).toEqual([]);
		expect(applyAssignment(assignment, context)).toBeUndefined();
		expect(context.multipliers.get(kAna)).toBe(1.0);
	});

	it("a compound assignment rejects a non-number property", () => {
		expect(check("@next.seat:ready *= 1")[0].message).toBe("operator *= needs a number property");
		expect(check("@next.seat:ready -= 1")[0].message).toBe("operator -= needs a number property");
		expect(check("@next.seat:nickname *= 1")[0].message).toBe(
			"operator *= needs a number property"
		);
		expect(check("@self.hand.uni:marker *= 1")[0].message).toBe(
			"operator *= needs a number property"
		);
	});

	it("a compound assignment accepts a number property", () => {
		expect(check("@match.tree:growth -= 1")).toEqual([]);
		expect(check("@match.tree:growth *= 2")).toEqual([]);
	});

	it("an unknown property reports a suggestion", () => {
		const diagnostics = check("@next.axe:stuned = true");
		expect(diagnostics[0].message).toBe('unknown property "axe:stuned" on seat');
		expect(diagnostics[0].suggestion).toBe("axe:stunned");
	});

	it("a value that reads an unguarded optional variable errors", () => {
		expect(check("@next.axe:stunned = $responder.hand_size > 0")[0].message).toBe(
			"variable $responder may be unbound; guard it with defined($responder)"
		);
	});

	it("a defined guard allows the optional variable", () => {
		expect(
			check("@next.axe:stunned = if(defined($responder), $responder.hand_size > 0, false)")
		).toEqual([]);
	});

	it("an assignment parse error carries its offset", () => {
		const parsed = parseAssignment("@next.hand_size =");
		expect(parsed.error).toBeDefined();
		if (parsed.error === undefined) return;
		expect(check("@next.hand_size =")[0].message).toBe(formatParseError(parsed.error));
	});

	it("a later seat overflow reports an error and writes nothing", () => {
		const context = new AssignmentContext();
		context.counters.set(kAna, 1n);
		context.counters.set(kBo, 2n ** 63n - 1n);
		context.counters.set(kCy, 1n);
		const assignment = parse("@others.seat:counter += 1");
		expect(requireError(applyAssignment(assignment, context)).code).toBe("integer_overflow");
		expect(context.writeLog).toEqual([]);
	});

	it("a later seat float overflow reports an error and writes nothing", () => {
		const context = new AssignmentContext();
		context.multipliers.set(kAna, 1.0);
		context.multipliers.set(kBo, Number.MAX_VALUE);
		context.multipliers.set(kCy, 1.0);
		const assignment = parse("@others.seat:multiplier *= 2.0");
		expect(requireError(applyAssignment(assignment, context)).code).toBe("float_overflow");
		expect(context.writeLog).toEqual([]);
	});

	it("a refused write reports write_failed", () => {
		const context = new AssignmentContext();
		context.refuseWrites = true;
		const assignment = parse("@next.axe:stunned = true");
		expect(requireError(applyAssignment(assignment, context)).code).toBe("write_failed");
	});
});
