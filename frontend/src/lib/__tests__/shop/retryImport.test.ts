import { describe, expect, it, vi } from "vitest";
import { importWithRetry } from "$lib/shop/retryImport";

describe("importWithRetry", () => {
	it("returns the module after one failed attempt", async () => {
		const load = vi
			.fn<() => Promise<string>>()
			.mockRejectedValueOnce(new Error("chunk"))
			.mockResolvedValue("stage");
		await expect(importWithRetry(load, 2, 0)).resolves.toBe("stage");
		expect(load).toHaveBeenCalledTimes(2);
	});

	it("gives up after the bounded attempts and throws the last error", async () => {
		const load = vi.fn<() => Promise<string>>().mockRejectedValue(new Error("chunk"));
		await expect(importWithRetry(load, 2, 0)).rejects.toThrow("chunk");
		expect(load).toHaveBeenCalledTimes(3);
	});
});
