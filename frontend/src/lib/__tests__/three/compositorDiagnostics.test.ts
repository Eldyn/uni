import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import {
	MAX_REPORTED_DIAGNOSTICS,
	clearCompositorDiagnostics,
	reportCompositorDiagnostics,
	type CompositorDiagnosticLike
} from "$components/game/three/compositorDiagnostics";

function messages(...text: string[]): CompositorDiagnosticLike[] {
	return text.map((message) => ({ message }));
}

function suppressionCount(warn: { mock: { calls: unknown[][] } }): number {
	return warn.mock.calls.filter((call) => String(call[0]).includes("suppressed")).length;
}

beforeEach(() => {
	clearCompositorDiagnostics();
});

afterEach(() => {
	vi.restoreAllMocks();
});

describe("reportCompositorDiagnostics", () => {
	it("warns with the location and every message of the composition", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("uni:red_5", [
			{ phase: "check", slot: "color", owner: "uni:red", message: "unknown property" },
			{ phase: "conflict", slot: "value", owner: "uni:five", message: "band conflict" }
		]);

		expect(warn).toHaveBeenCalledTimes(1);
		const line = String(warn.mock.calls[0]?.[0]);
		expect(line).toContain("uni:red_5/color (uni:red)");
		expect(line).toContain("unknown property");
		expect(line).toContain("uni:red_5/value (uni:five)");
		expect(line).toContain("band conflict");
	});

	it("stays silent when the composition is clean", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("uni:red_5", []);

		expect(warn).not.toHaveBeenCalled();
	});

	it("warns once for the same kind and message", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("uni:red_5", messages("unknown property"));
		reportCompositorDiagnostics("uni:red_5", messages("unknown property"));

		expect(warn).toHaveBeenCalledTimes(1);
	});

	it("warns for each distinct problem", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("uni:red_5", messages("first"));
		reportCompositorDiagnostics("uni:blue_5", messages("second"));

		expect(warn).toHaveBeenCalledTimes(2);
	});

	it("spends one entry on one broken kind across many card states", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		for (let state = 0; state < MAX_REPORTED_DIAGNOSTICS * 4; state += 1) {
			reportCompositorDiagnostics("uni:red_5", messages("unknown property"));
		}
		reportCompositorDiagnostics("uni:blue_5", messages("band conflict"));

		expect(warn).toHaveBeenCalledTimes(2);
		expect(String(warn.mock.calls[1]?.[0])).toContain("band conflict");
		expect(suppressionCount(warn)).toBe(0);
	});

	it("stops after the bounded number of distinct problems, suppressing once", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		for (let index = 0; index < MAX_REPORTED_DIAGNOSTICS + 5; index += 1) {
			reportCompositorDiagnostics(`uni:kind_${index}`, messages(`problem ${index}`));
		}

		expect(warn).toHaveBeenCalledTimes(MAX_REPORTED_DIAGNOSTICS + 1);
		expect(suppressionCount(warn)).toBe(1);
		expect(String(warn.mock.calls.at(-1)?.[0])).toContain("suppressed");

		reportCompositorDiagnostics("uni:kind_after", messages("later problem"));

		expect(warn).toHaveBeenCalledTimes(MAX_REPORTED_DIAGNOSTICS + 1);
		expect(suppressionCount(warn)).toBe(1);
	});
});
