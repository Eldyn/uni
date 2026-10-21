import { describe, expect, it } from "vitest";
import type { Diagnostic } from "$lib/expr/diagnostic";
import { checkAssignment } from "$lib/expr/checker";
import { checkCondition, parseCondition } from "$lib/expr/condition";
import type { Condition, ConditionParseResult } from "$lib/expr/condition";
import { parseExpression } from "$lib/expr/parser";
import { makeTestSchema } from "./support";

const kFile = "mods/a/rules/x.json";

function parse(value: unknown): ConditionParseResult {
	return parseCondition(value, kFile, "/when");
}

// INFO: parse tests and check tests share the pointer `/when` so a failure
// points at the rule slot that holds the condition.
function check(value: unknown): Diagnostic[] {
	const parsed = parse(value);
	expect(parsed.condition).toBeDefined();
	if (parsed.condition === undefined) return [];
	return checkCondition(parsed.condition, makeTestSchema(), kFile, "/when").diagnostics;
}

function firstMessage(diagnostics: Diagnostic[]): string {
	expect(diagnostics.length).toBeGreaterThan(0);
	return diagnostics[0].message;
}

function firstPointer(diagnostics: Diagnostic[]): string {
	expect(diagnostics.length).toBeGreaterThan(0);
	return diagnostics[0].pointer;
}

describe("expr condition", () => {
	it("a leaf string is an expression condition", () => {
		const parsed = parse("defined($responder)");
		expect(parsed.condition).toBeDefined();
		if (parsed.condition === undefined) return;
		expect(parsed.condition.kind).toBe("expression");
		expect(parsed.condition.source).toBe("defined($responder)");
		expect(parsed.condition.expression).toBeDefined();
		expect(parsed.diagnostics).toEqual([]);
	});

	it("a leaf expression that does not parse is rejected", () => {
		const parsed = parse("1 +");
		expect(parsed.condition).toBeUndefined();
		expect(parsed.diagnostics.length).toBeGreaterThan(0);
		expect(firstPointer(parsed.diagnostics)).toBe("/when");
	});

	it("a leaf over the node budget is rejected", () => {
		let source = "1";
		for (let index = 0; index < 128; index += 1) source += " + 1";
		const parsed = parse(source);
		expect(parsed.condition).toBeUndefined();
		expect(parsed.diagnostics.length).toBeGreaterThan(0);
		expect(parsed.diagnostics[0].message).toBe("expression has 257 nodes; the limit is 256");
		expect(parsed.diagnostics[0].pointer).toBe("/when");

		const nested = parse({ all_of: [source] });
		expect(nested.diagnostics.length).toBeGreaterThan(0);
		expect(nested.diagnostics[0].pointer).toBe("/when/all_of/0");
	});

	it("an all_of parses to one child per entry", () => {
		const parsed = parse({ all_of: ["a", "b"] });
		expect(parsed.condition).toBeDefined();
		if (parsed.condition === undefined) return;
		expect(parsed.condition.kind).toBe("all_of");
		expect(parsed.condition.children).toHaveLength(2);
		expect(parsed.condition.children[0].kind).toBe("expression");
		expect(parsed.condition.children[0].source).toBe("a");
		expect(parsed.condition.children[1].kind).toBe("expression");
		expect(parsed.condition.children[1].source).toBe("b");
		expect(parsed.diagnostics).toEqual([]);
	});

	it("an empty group needs at least one condition", () => {
		const parsed = parse({ all_of: [] });
		expect(parsed.condition).toBeUndefined();
		expect(firstMessage(parsed.diagnostics)).toBe("all_of needs at least one condition");
		expect(firstPointer(parsed.diagnostics)).toBe("/when/all_of");
	});

	it("a condition object holds exactly one group", () => {
		const parsed = parse({ all_of: ["x"], any_of: ["y"] });
		expect(parsed.condition).toBeUndefined();
		expect(firstMessage(parsed.diagnostics)).toBe(
			"a condition object holds exactly one of all_of, any_of, none_of"
		);
		expect(firstPointer(parsed.diagnostics)).toBe("/when");
	});

	it("a number leaf is an error", () => {
		const root = parse(5);
		expect(root.condition).toBeUndefined();
		expect(firstMessage(root.diagnostics)).toBe("condition leaves are expression strings");
		expect(firstPointer(root.diagnostics)).toBe("/when");

		const nested = parse({ all_of: [5] });
		expect(nested.condition).toBeUndefined();
		expect(firstMessage(nested.diagnostics)).toBe("condition leaves are expression strings");
		expect(firstPointer(nested.diagnostics)).toBe("/when/all_of/0");
	});

	it("an unknown key in a group is an error", () => {
		const parsed = parse({ all_of: ["a"], typo: 1 });
		expect(parsed.condition).toBeUndefined();
		expect(parsed.diagnostics).toHaveLength(1);
		expect(parsed.diagnostics[0].message).toBe('unknown key "typo"');
		expect(parsed.diagnostics[0].pointer).toBe("/when/typo");
	});

	it("an unknown key close to a group key suggests it", () => {
		const parsed = parse({ all_of: ["a"], none_off: ["b"] });
		expect(parsed.diagnostics.length).toBeGreaterThan(0);
		expect(parsed.diagnostics[0].message).toBe('unknown key "none_off"');
		expect(parsed.diagnostics[0].pointer).toBe("/when/none_off");
		expect(parsed.diagnostics[0].suggestion).toBe("none_of");
	});

	it("a group value that is not an array is an error", () => {
		const text = parse({ all_of: "a" });
		expect(text.condition).toBeUndefined();
		expect(firstMessage(text.diagnostics)).toBe("all_of must be an array of conditions");
		expect(firstPointer(text.diagnostics)).toBe("/when/all_of");

		const number = parse({ any_of: 5 });
		expect(number.condition).toBeUndefined();
		expect(firstMessage(number.diagnostics)).toBe("any_of must be an array of conditions");
		expect(firstPointer(number.diagnostics)).toBe("/when/any_of");

		const none = parse({ none_of: 5 });
		expect(none.condition).toBeUndefined();
		expect(firstMessage(none.diagnostics)).toBe("none_of must be an array of conditions");
		expect(firstPointer(none.diagnostics)).toBe("/when/none_of");
	});

	it("a group nested to the limit still parses", () => {
		let node: unknown = "leaf";
		for (let level = 0; level < 64; level += 1) node = { all_of: [node] };
		const parsed = parse(node);
		expect(parsed.condition).toBeDefined();
		expect(parsed.diagnostics).toEqual([]);
	});

	it("a group nested past the limit is an error", () => {
		let node: unknown = "leaf";
		let offendingPointer = "/when";
		for (let level = 0; level < 70; level += 1) {
			if (level < 64) offendingPointer += "/all_of/0";
			node = { all_of: [node] };
		}
		const parsed = parse(node);
		expect(parsed.condition).toBeUndefined();
		expect(parsed.diagnostics.length).toBeGreaterThan(0);
		expect(parsed.diagnostics[0].message).toBe(
			"conditions are nested too deeply (more than 64 levels)"
		);
		expect(parsed.diagnostics[0].pointer).toBe(offendingPointer);
	});

	it("every bad child of a group is reported", () => {
		const parsed = parse({ all_of: [5, 6] });
		expect(parsed.condition).toBeUndefined();
		expect(parsed.diagnostics).toHaveLength(2);
		expect(parsed.diagnostics[0].pointer).toBe("/when/all_of/0");
		expect(parsed.diagnostics[1].pointer).toBe("/when/all_of/1");
	});

	it("all_of guards the leaves after it", () => {
		expect(check({ all_of: ["defined($responder)", "$responder.hand_size > 0"] })).toEqual([]);
	});

	it("any_of and none_of guard the leaves after them", () => {
		const diagnostics = check({
			any_of: ["$responder.hand_size > 5", "defined($responder)"]
		});
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].pointer).toBe("/when/any_of/0");

		expect(check({ any_of: ["!defined($responder)", "$responder.hand_size > 5"] })).toEqual([]);
		expect(check({ none_of: ["!defined($responder)", "$responder.hand_size == 0"] })).toEqual([]);
	});

	it("a nested group inherits the guards of its earlier siblings", () => {
		const specExample = {
			all_of: ["defined($responder)", { any_of: ["$responder.hand_size > 5", "@match.turn > 20"] }]
		};
		expect(check(specExample)).toEqual([]);
	});

	it("a condition leaf must be bool", () => {
		const diagnostics = check({ all_of: ["@next.hand_size"] });
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].message).toBe("condition must be bool, got int");
		expect(diagnostics[0].pointer).toBe("/when/all_of/0");
	});

	it("an all_of leaf without its guard may be unbound", () => {
		const diagnostics = check({ all_of: ["$responder.hand_size > 0"] });
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].pointer).toBe("/when/all_of/0");
		expect(diagnostics[0].message).toContain("may be unbound");
	});

	it("an all_of guard after the leaf does not narrow it", () => {
		const diagnostics = check({
			all_of: ["$responder.hand_size > 0", "defined($responder)"]
		});
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].pointer).toBe("/when/all_of/0");
		expect(diagnostics[0].message).toContain("may be unbound");
	});

	it("a none_of leaf without its guard may be unbound", () => {
		const diagnostics = check({ none_of: ["$responder.hand_size == 0"] });
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].pointer).toBe("/when/none_of/0");
		expect(diagnostics[0].message).toContain("may be unbound");
	});

	it("a none_of guard after the leaf does not narrow it", () => {
		const diagnostics = check({
			none_of: ["$responder.hand_size == 0", "!defined($responder)"]
		});
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].pointer).toBe("/when/none_of/0");
		expect(diagnostics[0].message).toContain("may be unbound");
	});

	it("a guard inside a nested group narrows later siblings", () => {
		const condition = {
			all_of: [{ all_of: ["defined($responder)"] }, "$responder.hand_size > 0"]
		};
		expect(check(condition)).toEqual([]);
	});

	it("a guard inside a none_of group narrows later siblings", () => {
		const condition = {
			all_of: [{ none_of: ["!defined($responder)"] }, "$responder.hand_size > 0"]
		};
		expect(check(condition)).toEqual([]);
	});

	it("a failing check points into the nested group", () => {
		const diagnostics = check({
			all_of: ["defined($responder)", { any_of: ["@next.hand_size"] }]
		});
		expect(diagnostics.length).toBeGreaterThan(0);
		expect(diagnostics[0].pointer).toBe("/when/all_of/1/any_of/0");
		expect(diagnostics[0].message).toBe("condition must be bool, got int");
	});

	it("the bindings of a condition flow into the set that follows it", () => {
		const when = {
			all_of: ["defined($responder)", "$responder.hand_size > 0"]
		};
		const parsed = parse(when);
		expect(parsed.condition).toBeDefined();
		if (parsed.condition === undefined) return;
		const checked = checkCondition(parsed.condition, makeTestSchema(), kFile, "/when");
		expect(checked.diagnostics).toEqual([]);
		expect(checked.boundWhenTrue.has("responder")).toBe(true);

		const unguarded = checkAssignment(
			"$responder.axe:stunned = true",
			makeTestSchema(),
			kFile,
			"/steps/0/set"
		);
		expect(unguarded.length).toBeGreaterThan(0);
		expect(unguarded[0].message).toContain("may be unbound");

		const guarded = checkAssignment(
			"$responder.axe:stunned = true",
			makeTestSchema(),
			kFile,
			"/steps/0/set",
			{ bound: checked.boundWhenTrue }
		);
		expect(guarded).toEqual([]);
	});

	it("an any_of condition binds only what every branch binds", () => {
		const both = parse({
			any_of: ["defined($responder) && defined($choice)", "defined($choice)"]
		});
		expect(both.condition).toBeDefined();
		if (both.condition === undefined) return;
		const checked = checkCondition(both.condition, makeTestSchema(), kFile, "/when");
		expect(checked.diagnostics).toEqual([]);
		expect(checked.boundWhenTrue.has("choice")).toBe(true);
		expect(checked.boundWhenTrue.has("responder")).toBe(false);
	});

	it("a none_of condition binds the variables its leaves rule out", () => {
		const parsed = parse({ none_of: ["!defined($choice)"] });
		expect(parsed.condition).toBeDefined();
		if (parsed.condition === undefined) return;
		const checked = checkCondition(parsed.condition, makeTestSchema(), kFile, "/when");
		expect(checked.diagnostics).toEqual([]);
		expect(checked.boundWhenTrue.has("choice")).toBe(true);
	});

	it("a hand-built condition nested past the limit is an error", () => {
		const leaf = parseExpression("true");
		expect(leaf.error).toBeUndefined();
		if (leaf.root === undefined) throw new Error("expected a leaf");
		let node: Condition = {
			kind: "expression",
			source: "true",
			children: [],
			expression: leaf.root
		};
		for (let level = 0; level < 70; level += 1) {
			node = { kind: "all_of", source: "", children: [node] };
		}
		const checked = checkCondition(node, makeTestSchema(), kFile, "/when");
		expect(checked.diagnostics.length).toBeGreaterThan(0);
		expect(checked.diagnostics[0].message).toBe(
			"conditions are nested too deeply (more than 64 levels)"
		);
	});
});
