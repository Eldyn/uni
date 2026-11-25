// A stage chunk that fails to load must not leave the still poster for the
// rest of the page load: the loader retries (see retryImport.test.ts), then
// offers a tap to retry.

import { afterEach, describe, expect, it, vi } from "vitest";

const { chunk } = vi.hoisted(() => ({ chunk: { failures: 0, loads: 0 } }));

vi.mock("$components/shop/GamePreviewStage.svelte", async () => {
	chunk.loads += 1;
	if (chunk.failures > 0) {
		chunk.failures -= 1;
		throw new Error("Failed to fetch dynamically imported module");
	}
	const { default: stage } = await import("./MockGamePreviewStage.svelte");
	return { default: stage };
});

import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import LazyGamePreviewStage from "$components/shop/LazyGamePreviewStage.svelte";
import { stageProbe } from "./stageProbe";

const props = { override: { card_face: "uni:face_a" }, posterUrl: null, label: "A, in game" };

describe("lazy game preview stage chunk failure", () => {
	afterEach(() => {
		cleanup();
		stageProbe.live = [];
		chunk.failures = 0;
	});

	it("shows a tap-to-retry notice when every attempt fails, and recovers on tap", async () => {
		chunk.failures = 99;
		render(LazyGamePreviewStage, { props });
		const retry = await screen.findByRole("button", { name: /retry/i }, { timeout: 5000 });
		expect(stageProbe.live.length).toBe(0);

		chunk.failures = 0;
		await fireEvent.click(retry);
		await waitFor(() => expect(stageProbe.live.length).toBe(1), { timeout: 3000 });
		expect(screen.queryByRole("button", { name: /retry/i })).toBeNull();
	});
});
