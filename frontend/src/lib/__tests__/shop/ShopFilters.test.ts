// The shelf toolbar: a rarity select, a name search field and a sort select.

import { afterEach, describe, expect, it } from "vitest";
import { cleanup, fireEvent, render } from "@testing-library/svelte";
import ShopFilters from "$components/shop/ShopFilters.svelte";
import filtersSource from "../../components/shop/ShopFilters.svelte?raw";

afterEach(cleanup);

describe("ShopFilters", () => {
	it("renders the rarity, name and sort controls", () => {
		const { container } = render(ShopFilters);

		expect(container.querySelector('[data-filter="rarity"]')).toBeInTheDocument();
		expect(container.querySelector('[data-filter="name"]')).toBeInTheDocument();
		expect(container.querySelector('[data-filter="sort"]')).toBeInTheDocument();
	});

	it("places each control in its own grid area", () => {
		const { container } = render(ShopFilters);

		const area = (filter: string) =>
			container.querySelector(`[data-filter="${filter}"]`)?.closest("[data-filter-area]");
		expect(area("rarity")).toHaveAttribute("data-filter-area", "rarity");
		expect(area("name")).toHaveAttribute("data-filter-area", "name");
		expect(area("sort")).toHaveAttribute("data-filter-area", "sort");
	});

	it("lays the controls out on a grid sized by its own width, not by content", () => {
		// jsdom has no layout, so the grid contract is pinned in the source.
		const css = filtersSource.slice(filtersSource.indexOf("<style>"));

		expect(css).toMatch(/\.shop-filters\s*\{[^}]*container-type:\s*inline-size;/);
		expect(css).toMatch(/grid-template-areas:\s*"name name"\s*"rarity sort";/);
		expect(css).toMatch(/@container \(min-width: [\d.]+rem\)[^@]*"rarity name sort"/);
		expect(css).not.toMatch(/min-width:\s*8rem/);
	});

	it("leaves the sort select out when the list owns its order", () => {
		const { container } = render(ShopFilters, { props: { showSort: false } });

		expect(container.querySelector('[data-filter="rarity"]')).toBeInTheDocument();
		expect(container.querySelector('[data-filter="name"]')).toBeInTheDocument();
		expect(container.querySelector('[data-filter="sort"]')).toBeNull();
	});

	it("offers every rarity plus All", () => {
		const { container } = render(ShopFilters);

		const values = [
			...(container.querySelector('[data-filter="rarity"]') as HTMLSelectElement).options
		].map((option) => option.value);

		expect(values).toEqual(["all", "basic", "common", "rare", "epic", "special"]);
	});

	it("offers the four sort orders", () => {
		const { container } = render(ShopFilters);

		const values = [
			...(container.querySelector('[data-filter="sort"]') as HTMLSelectElement).options
		].map((option) => option.value);

		expect(values).toEqual(["popular", "newest", "priceAsc", "priceDesc"]);
	});

	it("starts with every item, no search and the popular order", () => {
		const { container } = render(ShopFilters);

		expect(container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')?.value).toBe("all");
		expect(container.querySelector<HTMLInputElement>('[data-filter="name"]')?.value).toBe("");
		expect(container.querySelector<HTMLSelectElement>('[data-filter="sort"]')?.value).toBe(
			"popular"
		);
	});

	it("updates the rarity and sort selects and the name field", async () => {
		const { container } = render(ShopFilters);

		const rarity = container.querySelector<HTMLSelectElement>('[data-filter="rarity"]')!;
		await fireEvent.change(rarity, { target: { value: "epic" } });
		expect(rarity.value).toBe("epic");

		const sort = container.querySelector<HTMLSelectElement>('[data-filter="sort"]')!;
		await fireEvent.change(sort, { target: { value: "priceDesc" } });
		expect(sort.value).toBe("priceDesc");

		const name = container.querySelector<HTMLInputElement>('[data-filter="name"]')!;
		await fireEvent.input(name, { target: { value: "cap" } });
		expect(name.value).toBe("cap");
	});
});
