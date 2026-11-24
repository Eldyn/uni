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

// ShopBackdrop is position: fixed at z-index 0, so it paints over every
// sibling that is not positioned. The browse content needs its own stacking
// level, and it must come after the backdrop in document order.
describe("LobbyBrowse over the card backdrop", () => {
	it("lifts the toolbar, empty-state titles and CTA with their own stacking level", () => {
		const { container } = render(LobbyBrowse);

		const backdrop = container.querySelector(".shop-backdrop");
		const content = container.querySelector('[data-testid="browse-content"]');

		expect(backdrop).toBeInTheDocument();
		expect(content).toBeInTheDocument();
		expect(content!.classList.contains("relative")).toBe(true);
		expect(content!.classList.contains("z-1")).toBe(true);

		const afterBackdrop =
			backdrop!.compareDocumentPosition(content!) & Node.DOCUMENT_POSITION_FOLLOWING;
		expect(afterBackdrop).toBeTruthy();

		expect(within(content as HTMLElement).getByTitle("Create lobby")).toBeInTheDocument();
	});
});
