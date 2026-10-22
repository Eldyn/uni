// storeCatalog caches the rule metadata for the session, including ownership.
// invalidate() must make the next ensureLoaded ask the server again.

import { beforeEach, describe, expect, it, vi } from "vitest";

const { mockEmitAndWait, mockConnect } = vi.hoisted(() => ({
	mockEmitAndWait: vi.fn(),
	mockConnect: vi.fn().mockResolvedValue(undefined)
}));

vi.mock("$lib/stores/ws.svelte", () => ({
	ws: { emitAndWait: mockEmitAndWait, connect: mockConnect },
	ClientAction: { MetadataRequest: "metadata_request" }
}));

import { storeCatalog } from "$lib/stores/catalog.svelte";

function metadata(rules: unknown[]) {
	return {
		ok: true,
		get: (key: string) => (key === "available_rules" ? rules : undefined)
	};
}

const RULE = {
	id: "progressive",
	label: "Progressive",
	description: "Escalating draw penalties.",
	item: "uni:rules_party"
};

describe("storeCatalog.invalidate", () => {
	beforeEach(() => {
		storeCatalog.rules = [];
		mockEmitAndWait.mockReset();
		mockConnect.mockReset();
		mockConnect.mockResolvedValue(undefined);
	});

	it("refetches ownership on the next ensureLoaded", async () => {
		mockEmitAndWait.mockResolvedValueOnce(metadata([{ ...RULE, owned: false }]));
		await storeCatalog.ensureLoaded();
		expect(mockEmitAndWait).toHaveBeenCalledTimes(1);
		expect(storeCatalog.rules[0]?.owned).toBe(false);

		storeCatalog.invalidate();
		expect(storeCatalog.rules).toEqual([]);

		mockEmitAndWait.mockResolvedValueOnce(metadata([{ ...RULE, owned: true }]));
		await storeCatalog.ensureLoaded();

		expect(mockEmitAndWait).toHaveBeenCalledTimes(2);
		expect(storeCatalog.rules[0]?.owned).toBe(true);
	});
});
