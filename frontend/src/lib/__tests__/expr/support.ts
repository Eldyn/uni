import { Type, createSchema } from "$lib/expr/types";
import type { Schema } from "$lib/expr/types";

// INFO: the schema the expression tests share; it is small and hand written so
// a test failure points at the rule under test, not at a fixture. Mirrors
// `MakeTestSchema` in `tests/unit/expr_test_support.hpp`.
export function makeTestSchema(): Schema {
	const schema = createSchema();
	schema.seatProperties = new Map([
		["hand_size", Type.Int],
		["seat", Type.Int],
		["name", Type.String],
		["hand", Type.CardSet],
		["axe:stunned", Type.Bool]
	]);
	schema.cardProperties = new Map([["kind", Type.String]]);
	schema.cardSlots = new Map([
		["color", Type.MemberSet],
		["value", Type.MemberSet]
	]);
	schema.matchProperties = new Map([
		["turn", Type.Int],
		["top", Type.Card],
		["tree:growth", Type.Int],
		["uni:active_color", Type.MemberSet]
	]);
	schema.settings = new Map([["uni:window_ms", Type.Int]]);
	schema.variables = new Map([
		["played", { type: Type.Card, optional: false }],
		["responder", { type: Type.Seat, optional: true }],
		["choice", { type: Type.MemberSet, optional: true }],
		["rule", { type: Type.Rule, optional: false }]
	]);
	return schema;
}
