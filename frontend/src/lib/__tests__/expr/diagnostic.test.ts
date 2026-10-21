import { describe, expect, it } from "vitest";
import {
	ROOT_POINTER,
	appendPointerToken,
	formatDiagnostic,
	suggestClosest
} from "$lib/expr/diagnostic";
import type { Diagnostic } from "$lib/expr/diagnostic";

describe("expr diagnostics", () => {
	it("formats with a suggestion", () => {
		const diagnostic: Diagnostic = {
			file: "mods/a/rules/x.json",
			pointer: "/rule/when",
			message: 'unknown property "hand_sze" on seat',
			suggestion: "hand_size"
		};
		expect(formatDiagnostic(diagnostic)).toBe(
			'mods/a/rules/x.json#/rule/when: unknown property "hand_sze" on seat (did you mean "hand_size")'
		);
	});

	it("formats without a suggestion", () => {
		const diagnostic: Diagnostic = {
			file: "file",
			pointer: "/p",
			message: "message",
			suggestion: ""
		};
		expect(formatDiagnostic(diagnostic)).toBe("file#/p: message");
	});

	it("an empty key token keeps its separator", () => {
		expect(appendPointerToken(ROOT_POINTER, "")).toBe("//");
		expect(appendPointerToken("", "")).toBe("//");
		expect(appendPointerToken("/a", "")).toBe("/a/");
		expect(appendPointerToken(appendPointerToken(ROOT_POINTER, ""), "b")).toBe("//b");
	});

	it("escapes a slash and a tilde in a pointer token", () => {
		expect(appendPointerToken(ROOT_POINTER, "a/b~c")).toBe("/a~1b~0c");
	});

	it("suggest closest finds a typo", () => {
		expect(suggestClosest("hand_sze", ["hand_size", "seat", "name"])).toBe("hand_size");
	});

	it("suggest closest rejects a far word", () => {
		expect(suggestClosest("zzz", ["hand_size", "seat"])).toBe("");
	});

	it("suggest closest counts a transposition as one edit", () => {
		expect(suggestClosest("crad", ["card"])).toBe("card");
	});

	it("suggest closest gives no suggestion for a distant short word", () => {
		expect(suggestClosest("zzz", ["card"])).toBe("");
	});

	it("suggest closest pruning still picks the right candidate", () => {
		expect(suggestClosest("crad", ["card_declaration_name", "card"])).toBe("card");
	});

	it("suggest closest keeps a candidate of a near length", () => {
		expect(suggestClosest("sea", ["seat"])).toBe("seat");
	});

	it("suggest closest skips a candidate of a far length", () => {
		expect(suggestClosest("hand", ["hand_size"])).toBe("");
	});

	it("a huge word against many candidates stays fast", () => {
		const word = "x".repeat(64 * 1024);
		const candidates: string[] = [];
		for (let index = 0; index < 20000; index += 1) {
			candidates.push(`hand_size_${index}`);
		}
		const started = Date.now();
		expect(suggestClosest(word, candidates)).toBe("");
		expect(Date.now() - started).toBeLessThan(1000);
	});
});
