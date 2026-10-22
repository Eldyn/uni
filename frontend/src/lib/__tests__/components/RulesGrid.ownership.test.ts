import { describe, it, expect, vi } from "vitest";
import { render, screen, fireEvent } from "@testing-library/svelte";
import RulesGrid from "$components/lobby/settings/RulesGrid.svelte";

const HINT = "Not owned. Get Party Rules in the shop.";

describe("RulesGrid ownership gating", () => {
	it("disables an unowned rule and shows the hint", () => {
		render(RulesGrid, {
			props: {
				rules: [
					{
						id: "progressive",
						label: "Progressive",
						description: "Escalating draw penalties.",
						enabled: false,
						locked: true,
						hint: HINT
					}
				],
				onrulechange: vi.fn()
			}
		});

		expect(screen.getByRole("checkbox", { name: "Progressive" })).toBeDisabled();
		expect(screen.getByText(HINT)).toBeInTheDocument();
	});

	it("keeps owned and official rules enabled without a hint", async () => {
		const onrulechange = vi.fn();
		render(RulesGrid, {
			props: {
				rules: [
					{
						id: "progressive",
						label: "Progressive",
						description: "Escalating draw penalties.",
						enabled: false
					},
					{
						id: "seven_zero",
						label: "7-0 Rule",
						description: "Swap hands on a seven.",
						enabled: true
					}
				],
				onrulechange
			}
		});

		const owned = screen.getByRole("checkbox", { name: "Progressive" });
		const official = screen.getByRole("checkbox", { name: "7-0 Rule" });
		expect(owned).toBeEnabled();
		expect(official).toBeEnabled();
		expect(screen.queryByText(HINT)).toBeNull();

		await fireEvent.click(owned);
		expect(onrulechange).toHaveBeenCalledWith("progressive", true);
	});

	it("disables every rule for a non-host", () => {
		render(RulesGrid, {
			props: {
				rules: [
					{
						id: "seven_zero",
						label: "7-0 Rule",
						description: "Swap hands on a seven.",
						enabled: true
					}
				],
				disabled: true,
				onrulechange: vi.fn()
			}
		});

		expect(screen.getByRole("checkbox", { name: "7-0 Rule" })).toBeDisabled();
	});
});
