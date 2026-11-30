// The rules grid header comes from the locale files, and the grid wraps
// instead of staying at two fixed columns.

import { describe, it, expect, vi, afterEach } from "vitest";
import { render, screen } from "@testing-library/svelte";
import RulesGrid from "$components/lobby/settings/RulesGrid.svelte";
import { storeI18n } from "$stores/i18n.svelte";

describe("RulesGrid header", () => {
	afterEach(async () => {
		await storeI18n.setLocale("en");
	});

	it("localises the header", async () => {
		await storeI18n.setLocale("de");
		render(RulesGrid, { props: { rules: [], onrulechange: vi.fn() } });
		expect(screen.getByText("Eigene Regeln")).toBeInTheDocument();
		expect(screen.queryByText("Custom Rules")).toBeNull();
	});

	it("omits the header when the panel already shows a section heading", () => {
		render(RulesGrid, { props: { rules: [], heading: false, onrulechange: vi.fn() } });
		expect(screen.queryByText("Custom Rules")).toBeNull();
	});

	it("uses an auto-fit grid so narrow panels fall back to one column", () => {
		const { container } = render(RulesGrid, {
			props: { rules: [], onrulechange: vi.fn() }
		});
		const grid = container.querySelector(".rules-grid") as HTMLElement;
		expect(grid).not.toBeNull();
		expect(grid.dataset.layout).toBe("auto-fit");
	});
});
