import { describe, expect, it } from "vitest";
import { packedCardId } from "$components/game/three/cardHandleId";

describe("packedCardId", () => {
	it("accepts zero, the first card of the classic deck", () => {
		expect(packedCardId("0")).toBe(0);
	});

	it("accepts another packed id", () => {
		expect(packedCardId("123")).toBe(123);
	});

	it("rejects a composite table key", () => {
		expect(packedCardId("ring:alice:0")).toBe(-1);
	});

	it("rejects an empty id", () => {
		expect(packedCardId("")).toBe(-1);
	});

	it("rejects a blank id", () => {
		expect(packedCardId(" ")).toBe(-1);
	});

	it("rejects a negative id", () => {
		expect(packedCardId("-1")).toBe(-1);
	});

	it("rejects an integer beyond the safe range", () => {
		expect(packedCardId("9007199254740993")).toBe(-1);
	});
});
