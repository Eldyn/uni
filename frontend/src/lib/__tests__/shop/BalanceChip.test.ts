// The top bar's Blank balance chip: the amount from the store, and a [+]
// button that asks to open the Get Blanks sheet.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import BalanceChip from "$components/shop/BalanceChip.svelte";
import chipSource from "../../components/shop/BalanceChip.svelte?raw";

afterEach(cleanup);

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
});
