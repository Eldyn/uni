import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";
import {
	promptDrawGate,
	PROMPT_DRAW_GATE_CAP_MS,
	PROMPT_DRAW_GRACE_PER_CARD_MS
} from "$stores/promptDrawGate.svelte";

describe("prompt draw gate", () => {
	beforeEach(() => {
		vi.useFakeTimers();
		promptDrawGate.releaseAll();
	});

	afterEach(() => {
		promptDrawGate.releaseAll();
		vi.useRealTimers();
	});

	it("holds only draws at or before the prompt sequence", () => {
		promptDrawGate.hold(5);

		expect(promptDrawGate.hasBefore(4)).toBe(false);
		expect(promptDrawGate.hasBefore(5)).toBe(true);

		promptDrawGate.release(5);
		expect(promptDrawGate.hasBefore(5)).toBe(false);
	});

	it("hard-caps a hold so a prompt cannot stay gated forever", () => {
		promptDrawGate.hold(7);
		expect(promptDrawGate.hasBefore(7)).toBe(true);

		vi.advanceTimersByTime(PROMPT_DRAW_GATE_CAP_MS);
		expect(promptDrawGate.hasBefore(7)).toBe(false);
	});

	it("rearms a per-card cap when the beat starts", () => {
		const capMs = 3 * PROMPT_DRAW_GRACE_PER_CARD_MS;
		promptDrawGate.hold(9);
		vi.advanceTimersByTime(2000);
		expect(promptDrawGate.hasBefore(9)).toBe(true);

		promptDrawGate.rearm(9, capMs);
		vi.advanceTimersByTime(capMs - 1);
		expect(promptDrawGate.hasBefore(9)).toBe(true);

		vi.advanceTimersByTime(1);
		expect(promptDrawGate.hasBefore(9)).toBe(false);
	});

	it("returns an unsubscribe from onChange", () => {
		const listener = vi.fn();
		const off = promptDrawGate.onChange(listener);

		off();
		promptDrawGate.hold(11);
		expect(listener).not.toHaveBeenCalled();
	});
});
