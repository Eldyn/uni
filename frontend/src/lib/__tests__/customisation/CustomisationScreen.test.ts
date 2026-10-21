// The customisation hub's shelf shell: the live avatar preview, the suggestion
// row, the category list and the selected category's placeholder content.
// WebGL is absent, so the real AvatarStage renders its fallback Avatar.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import { flushSync } from "svelte";
import MockThrelte from "$lib/__tests__/components/MockThrelte.svelte";
import CustomisationScreen from "$components/customisation/CustomisationScreen.svelte";
import { setCatalogueForTest } from "$lib/avatar/catalogue";
import { avatarFixture } from "$lib/__tests__/avatar/avatarFixture";

vi.mock("@threlte/core", () => ({
	Canvas: MockThrelte,
	T: new Proxy(
		{},
		{
			get: () => MockThrelte
		}
	)
}));

const CATEGORIES = [
	"Bases",
	"Hairs",
	"Eyes",
	"Mouths",
	"Facial hair",
	"Bodywear",
	"Motifs",
	"Sets",
	"Table",
	"Rules"
];

beforeEach(() => {
	vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
	setCatalogueForTest(avatarFixture());
});

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("CustomisationScreen", () => {
	it("renders the live avatar preview", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(screen.getByRole("region", { name: "Preview" })).toBeInTheDocument();
		expect(container.querySelector(".avatar-stage")).not.toBeNull();
	});

	it("lists every category exactly once", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		for (const label of CATEGORIES) {
			expect(screen.getAllByRole("button", { name: label })).toHaveLength(1);
		}
		expect(container.querySelectorAll("[data-category]")).toHaveLength(CATEGORIES.length);
	});

	it("shows the For you suggestion row in the left panel", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(screen.getByText("For you")).toBeInTheDocument();
		expect(container.querySelector('[data-placeholder="suggestions"]')).not.toBeNull();
	});

	it("marks the selected category and swaps in its placeholder content", async () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(container.querySelector('[data-active-category="bases"]')).not.toBeNull();

		const table = screen.getByRole("button", { name: "Table" });
		await fireEvent.click(table);
		flushSync();

		expect(table).toHaveAttribute("aria-current", "page");
		expect(container.querySelector('[data-active-category="table"]')).not.toBeNull();
		expect(screen.getByText("Card face")).toBeInTheDocument();
		expect(screen.getByText("Card back")).toBeInTheDocument();
		expect(screen.getByText("Playmat")).toBeInTheDocument();
	});

	it("shows a divider before the Table and Rules categories", () => {
		const { container } = render(CustomisationScreen);
		flushSync();

		expect(container.querySelector(".customisation-divider")).not.toBeNull();
	});
});
