import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import {
	MAX_REPORTED_COMPOSITIONS,
	clearCompositorDiagnostics,
	reportCompositorDiagnostics
} from "$components/game/three/compositorDiagnostics";

function messages(...text: string[]): { message: string }[] {
	return text.map((message) => ({ message }));
}

beforeEach(() => {
	clearCompositorDiagnostics();
});

afterEach(() => {
	vi.restoreAllMocks();
});

describe("reportCompositorDiagnostics", () => {
	it("warns with every message of the composition", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("face:a", messages("unknown property", "band conflict"));

		expect(warn).toHaveBeenCalledTimes(1);
		const line = String(warn.mock.calls[0]?.[0]);
		expect(line).toContain("unknown property");
		expect(line).toContain("band conflict");
	});

	it("stays silent when the composition is clean", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("face:a", []);

		expect(warn).not.toHaveBeenCalled();
	});

	it("warns once for the same cache key", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("face:a", messages("unknown property"));
		reportCompositorDiagnostics("face:a", messages("unknown property"));

		expect(warn).toHaveBeenCalledTimes(1);
	});

	it("warns for each distinct composition", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		reportCompositorDiagnostics("face:a", messages("first"));
		reportCompositorDiagnostics("face:b", messages("second"));

		expect(warn).toHaveBeenCalledTimes(2);
	});

	it("stops warning after the bounded number of compositions", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		for (let index = 0; index < MAX_REPORTED_COMPOSITIONS + 5; index += 1) {
			reportCompositorDiagnostics(`face:${index}`, messages(`problem ${index}`));
		}

		expect(warn).toHaveBeenCalledTimes(MAX_REPORTED_COMPOSITIONS);
	});
});
