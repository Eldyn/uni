// The top bar's Blank balance chip: the amount from the store, and a [+]
// button that asks to open the Get Blanks sheet.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import BalanceChip from "$components/shop/BalanceChip.svelte";
import chipSource from "../../components/shop/BalanceChip.svelte?raw";

afterEach(cleanup);

function cssRule(selector: string): string {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	return [...chipSource.matchAll(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`, "g"))]
		.map((match) => match[1])
		.join("\n");
}

describe("BalanceChip", () => {
	it("shows the balance with the Blank icon", () => {
		const { container } = render(BalanceChip, { props: { balance: 320 } });

		const amount = container.querySelector("[data-balance]");
		expect(amount).toHaveAttribute("data-balance", "320");
		expect(amount).toHaveTextContent("320");
		expect(amount?.querySelector('.blank-icon[role="img"]')).toHaveAttribute("aria-label", "Blank");
	});

	it("has a Get Blanks button that calls onadd", async () => {
		const onadd = vi.fn();
		render(BalanceChip, { props: { balance: 320, onadd } });

		await fireEvent.click(screen.getByRole("button", { name: "Get Blanks" }));

		expect(onadd).toHaveBeenCalledTimes(1);
	});

	it("has no button without onadd", () => {
		render(BalanceChip, { props: { balance: 320 } });

		expect(screen.queryByRole("button")).not.toBeInTheDocument();
	});

	it("makes the button the 44px hit area around a visual box of 24px or more", () => {
		const rule = (selector: string) =>
			[
				...chipSource.matchAll(
					new RegExp(`${selector.replace(/[.]/g, "\\.")}\\s*\\{([^}]*)\\}`, "g")
				)
			]
				.map((match) => match[1])
				.join("\n");
		const hitArea = rule(".shop-balance-add");
		const box = rule(".shop-balance-add-box");

		expect(Number(hitArea.match(/width:\s*(\d+)px/)?.[1])).toBeGreaterThanOrEqual(44);
		expect(Number(hitArea.match(/height:\s*(\d+)px/)?.[1])).toBeGreaterThanOrEqual(44);
		expect(Number(box.match(/width:\s*(\d+)px/)?.[1])).toBeGreaterThanOrEqual(24);
		expect(Number(box.match(/height:\s*(\d+)px/)?.[1])).toBeGreaterThanOrEqual(24);
	});

	it("draws the visual box inside the button", () => {
		render(BalanceChip, { props: { balance: 320, onadd: vi.fn() } });

		const button = screen.getByRole("button", { name: "Get Blanks" });
		expect(button.querySelector(".shop-balance-add-box")).toBeInTheDocument();
	});

	it("draws the box with the shared pixel-bordered style, not a clipped border", () => {
		render(BalanceChip, { props: { balance: 320, onadd: vi.fn() } });

		const box = screen.getByRole("button", { name: "Get Blanks" }).firstElementChild;
		expect(box).toHaveClass("shop-balance-add-box", "pixel-bordered");
		expect(box).not.toHaveClass("pixel-corners");

		const boxRule = cssRule(".shop-balance-add-box");
		expect(boxRule).toMatch(/--pc-border:\s*var\(--accent\)/);
		expect(boxRule).toMatch(/--pc-fill:\s*var\(--surface-deep\)/);
		expect(boxRule).not.toMatch(/clip-path|\sborder:/);
	});

	it("fills the box on hover and draws keyboard focus inside it", () => {
		expect(cssRule(".shop-balance-add:hover .shop-balance-add-box")).toMatch(
			/--pc-fill:\s*var\(--accent\)/
		);
		const focusRule = cssRule(".shop-balance-add:focus-visible .shop-balance-add-box");
		expect(focusRule).toMatch(/--pc-border:\s*var\(--text-h\)/);
		expect(focusRule).toMatch(/--pc-width:\s*4px/);
	});
});
