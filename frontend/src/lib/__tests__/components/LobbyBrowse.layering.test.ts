import { describe, it, expect, vi } from "vitest";
import { render, within } from "@testing-library/svelte";

class StubResizeObserver {
	observe() {}
	unobserve() {}
	disconnect() {}
}
vi.stubGlobal("ResizeObserver", StubResizeObserver);

vi.mock("$lib/stores/lobby.svelte", () => ({
	storeLobby: { available: [], fetchList: vi.fn(), listError: false }
}));
vi.mock("$lib/stores/catalog.svelte", () => ({
	storeCatalog: { ensureLoaded: vi.fn(), rules: [] }
}));
vi.mock("$lib/stores/auth.svelte", () => ({ storeAuth: { username: "eldyn" } }));
vi.mock("$lib/stores/navigation.svelte", () => ({ storeNavigation: { goto: vi.fn() } }));

import LobbyBrowse from "$components/lobby/LobbyBrowse.svelte";

// The shell's ShopBackdrop is position: fixed at z-index 0, so it paints over
// every sibling that is not positioned. The browse content keeps its own
// stacking level so it sits above that shared backdrop.
describe("LobbyBrowse over the card backdrop", () => {
	it("lifts the toolbar, empty-state titles and CTA with their own stacking level", () => {
		const { container } = render(LobbyBrowse);

		const content = container.querySelector('[data-testid="browse-content"]');

		expect(container.querySelector(".shop-backdrop")).toBeNull();
		expect(content).toBeInTheDocument();
		expect(content!.classList.contains("relative")).toBe(true);
		expect(content!.classList.contains("z-1")).toBe(true);

		expect(within(content as HTMLElement).getByTitle("Create lobby")).toBeInTheDocument();
	});
});
