// The purchase confirmation popup: item summary, balance and balance after,
// CONFIRM and CANCEL; Register for a guest; the reason line on a failed buy;
// the cosmetic Use action for an owned cosmetic. It never offers TRY ON.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen, within } from "@testing-library/svelte";
import PurchaseModal from "$components/shop/PurchaseModal.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import type { BuyFailure } from "$lib/shop/shopBackend";
import type { CatalogueItem, Loadout, Palette } from "$lib/avatar/types";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		url: null,
		set: vi.fn(),
		destroy: vi.fn()
	})
}));

const viewer: Loadout = { shape: "uni:round", skin: "basic:green", slots: {} };

function makeItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: "uni:test",
		slot: "eyes",
		name: "Test Eyes",
		asset: { kind: "strip", path: "eyes/uni_eyes_dot.png" },
		regions: 1,
		rarity: "rare",
		price: 600,
		...overrides
	};
}

function renderModal(
	item: CatalogueItem | Palette = makeItem(),
	props: Record<string, unknown> = {}
) {
	const handlers = { onconfirm: vi.fn(), oncancel: vi.fn(), onregister: vi.fn() };
	const utils = render(PurchaseModal, {
		props: {
			item,
			owned: false,
			balance: 1500,
			guest: false,
			loadout: viewer,
			error: null,
			...handlers,
			...props
		}
	});
	return { ...handlers, ...utils };
}

beforeEach(() => {
	storeCosmetics.reset();
});

afterEach(() => {
	cleanup();
	document.body.innerHTML = "";
});

describe("PurchaseModal", () => {
	it("shows the name, rarity, price, balance, balance after and the actions", () => {
		renderModal();
		const dialog = screen.getByRole("dialog");

		expect(within(dialog).getByText("uni:test")).toBeInTheDocument();
		expect(within(dialog).getByText("600")).toBeInTheDocument();
		expect(dialog.querySelector('[data-rarity="rare"]')).toBeTruthy();
		expect(dialog.querySelector("[data-purchase-balance]")).toHaveTextContent("1500");
		expect(dialog.querySelector("[data-purchase-balance-after]")).toHaveTextContent("900");
		expect(within(dialog).getByRole("button", { name: "CONFIRM" })).toBeInTheDocument();
		expect(within(dialog).getByRole("button", { name: "CANCEL" })).toBeInTheDocument();
	});

	it("confirms the purchase and cancels without buying", async () => {
		const { onconfirm, oncancel } = renderModal();
		const dialog = screen.getByRole("dialog");

		await fireEvent.click(within(dialog).getByRole("button", { name: "CONFIRM" }));
		expect(onconfirm).toHaveBeenCalledTimes(1);
		expect(onconfirm).toHaveBeenCalledWith(600);

		await fireEvent.click(within(dialog).getByRole("button", { name: "CANCEL" }));
		expect(oncancel).toHaveBeenCalledTimes(1);
	});

	it("shows Register for a guest instead of CONFIRM", async () => {
		const { onconfirm, onregister } = renderModal(makeItem(), { guest: true });
		const dialog = screen.getByRole("dialog");

		expect(within(dialog).queryByRole("button", { name: "CONFIRM" })).toBeNull();
		await fireEvent.click(within(dialog).getByRole("button", { name: "Register" }));

		expect(onregister).toHaveBeenCalledTimes(1);
		expect(onconfirm).not.toHaveBeenCalled();
	});

	it("keeps the reason line for a failed buy", () => {
		const failures: [BuyFailure, RegExp][] = [
			["insufficient_cash", /not enough blank/i],
			["already_owned", /already own/i],
			["network", /could not reach/i]
		];

		for (const [reason, expected] of failures) {
			renderModal(makeItem(), { error: reason });
			expect(within(screen.getByRole("dialog")).getByRole("alert")).toHaveTextContent(expected);
			cleanup();
			document.body.innerHTML = "";
		}
	});

	it("disables CONFIRM for a catalogue-only fx item, which is never sold", () => {
		const { onconfirm } = renderModal(makeItem({ id: "uni:fx_draw_spark", slot: "fx_draw" }), {
			balance: 10_000
		});
		const dialog = screen.getByRole("dialog");
		const confirm = within(dialog).getByRole("button", { name: "CONFIRM" });

		expect(confirm).toBeDisabled();
		expect(within(dialog).getByText("This item is no longer available.")).toBeInTheDocument();
		expect(within(dialog).queryByRole("button", { name: "Use" })).toBeNull();
		expect(onconfirm).not.toHaveBeenCalled();
	});

	it("disables CONFIRM and explains an owned item", () => {
		const { onconfirm } = renderModal(makeItem(), { owned: true });
		const dialog = screen.getByRole("dialog");
		const confirm = within(dialog).getByRole("button", { name: "CONFIRM" });

		expect(confirm).toBeDisabled();
		expect(within(dialog).getByText("You already own this.")).toBeInTheDocument();
		expect(onconfirm).not.toHaveBeenCalled();
	});

	it("offers Use for an owned cosmetic", async () => {
		const equip = vi.spyOn(storeCosmetics, "equip").mockResolvedValue({ ok: true });
		const cosmetic = makeItem({ id: "uni:face_neon", slot: "card_face" });
		renderModal(cosmetic, { owned: true });
		const dialog = screen.getByRole("dialog");

		expect(within(dialog).queryByRole("button", { name: "CONFIRM" })).toBeNull();
		await fireEvent.click(within(dialog).getByRole("button", { name: "Use" }));

		expect(equip).toHaveBeenCalledWith("card_face", cosmetic.id);
		equip.mockRestore();
	});

	it("hides the balance rows when the cosmetic is only used", () => {
		renderModal(makeItem({ id: "uni:face_neon", slot: "card_face" }), { owned: true });
		const dialog = screen.getByRole("dialog");

		expect(dialog.querySelector("[data-purchase-balance]")).toBeNull();
		expect(dialog.querySelector("[data-purchase-balance-after]")).toBeNull();
	});

	it("never renders TRY ON", () => {
		renderModal();
		expect(screen.queryByRole("button", { name: /try on/i })).toBeNull();
	});

	it("cancels on Escape", async () => {
		const { oncancel } = renderModal();
		await fireEvent.keyDown(document, { key: "Escape" });
		expect(oncancel).toHaveBeenCalledTimes(1);
	});
});

describe("PurchaseModal with a palette", () => {
	const NEON: Palette = {
		id: "uni:neon",
		name: "Neon",
		price: 900,
		swatches: [
			{ id: "uni:neon:hot", hex: "#ff2d95", price: 250, rarity: "rare" },
			{ id: "uni:neon:volt", hex: "#00e5ff", price: 600, rarity: "epic" }
		]
	};

	it("shows the strip, the name, the rarity, the price and both balances", () => {
		renderModal(NEON);
		const dialog = screen.getByRole("dialog");

		expect(dialog.querySelector('[data-mode="strip"]')).toBeTruthy();
		expect(dialog.querySelector(".item-art")).toBeNull();
		expect(within(dialog).getByText("Buy palette")).toBeInTheDocument();
		expect(within(dialog).getByRole("heading", { name: "Neon" })).toBeInTheDocument();
		expect(within(dialog).getByText(/epic/i)).toBeInTheDocument();
		expect(dialog.querySelector("[data-purchase-price]")).toHaveTextContent("900");
		expect(dialog.querySelector("[data-purchase-balance]")).toHaveTextContent("1500");
		expect(dialog.querySelector("[data-purchase-balance-after]")).toHaveTextContent("600");
	});

	it("confirms the palette purchase", async () => {
		const { onconfirm } = renderModal(NEON);

		await fireEvent.click(
			within(screen.getByRole("dialog")).getByRole("button", { name: "CONFIRM" })
		);
		expect(onconfirm).toHaveBeenCalledTimes(1);
	});

	it("blocks a palette the balance cannot cover", () => {
		renderModal(NEON, { balance: 500 });
		const dialog = screen.getByRole("dialog");

		expect(within(dialog).getByRole("button", { name: "CONFIRM" })).toBeDisabled();
		expect(within(dialog).getByText("Not enough Blank")).toBeInTheDocument();
	});

	it("shows Register to a guest", async () => {
		const { onregister, onconfirm } = renderModal(NEON, {
			guest: true
		});
		const dialog = screen.getByRole("dialog");

		expect(within(dialog).queryByRole("button", { name: "CONFIRM" })).toBeNull();
		await fireEvent.click(within(dialog).getByRole("button", { name: "Register" }));
		expect(onregister).toHaveBeenCalledTimes(1);
		expect(onconfirm).not.toHaveBeenCalled();
	});

	it("shows the failure reason of a failed palette buy", () => {
		renderModal(NEON, { error: "not_available" });

		expect(within(screen.getByRole("dialog")).getByRole("alert")).toHaveTextContent(
			/no longer available/i
		);
	});
});

const SALE_NOW = Date.parse("2026-10-19T12:00:00Z");
const DAY_MS = 24 * 60 * 60 * 1000;

function withSale(price: number, untilOffsetMs = DAY_MS): Partial<CatalogueItem> {
	return {
		sale: {
			price,
			from: new Date(SALE_NOW - DAY_MS).toISOString(),
			until: new Date(SALE_NOW + untilOffsetMs).toISOString()
		}
	};
}

describe("PurchaseModal sale price", () => {
	const saleItem = () => makeItem({ price: 600, ...withSale(360) });

	it("shows the sale price with the struck list price", () => {
		renderModal(saleItem(), { nowMs: SALE_NOW });
		const dialog = screen.getByRole("dialog");

		expect(dialog.querySelector(".detail-price .price-current")).toHaveTextContent("360");
		expect(dialog.querySelector(".detail-price .price-old")).toHaveTextContent("600");
		expect(dialog.querySelector("[data-purchase-balance-after]")).toHaveTextContent("1140");
	});

	it("enables CONFIRM when the balance covers the sale price but not the list price", () => {
		renderModal(saleItem(), { balance: 400, nowMs: SALE_NOW });
		const confirm = within(screen.getByRole("dialog")).getByRole("button", { name: "CONFIRM" });

		expect(confirm).toBeEnabled();
	});

	it("disables CONFIRM below the sale price", () => {
		renderModal(saleItem(), { balance: 300, nowMs: SALE_NOW });
		const confirm = within(screen.getByRole("dialog")).getByRole("button", { name: "CONFIRM" });

		expect(confirm).toBeDisabled();
	});

	it("charges the list price once the sale has ended", () => {
		renderModal(makeItem({ price: 600, ...withSale(360, -60_000) }), {
			balance: 400,
			nowMs: SALE_NOW
		});
		const confirm = within(screen.getByRole("dialog")).getByRole("button", { name: "CONFIRM" });

		expect(confirm).toBeDisabled();
	});

	it("keeps the modal open with the reason after a backend insufficient_cash", () => {
		renderModal(saleItem(), { balance: 400, nowMs: SALE_NOW, error: "insufficient_cash" });
		const dialog = screen.getByRole("dialog");

		expect(within(dialog).getByRole("alert")).toHaveTextContent(/not enough blank/i);
		expect(within(dialog).getByRole("button", { name: "CANCEL" })).toBeInTheDocument();
	});

	describe("after a price_changed refusal", () => {
		it("shows the new price and the reason line", () => {
			renderModal(makeItem(), { error: "price_changed", priceOverride: 450 });
			const dialog = screen.getByRole("dialog");
			expect(dialog.textContent).toContain("450");
			expect(dialog.textContent).not.toContain("600");
			expect(within(dialog).getByRole("alert").textContent).toMatch(/price changed/i);
		});

		it("confirms again at the new price", async () => {
			const { onconfirm } = renderModal(makeItem(), {
				error: "price_changed",
				priceOverride: 450
			});
			await fireEvent.click(
				within(screen.getByRole("dialog")).getByRole("button", { name: "CONFIRM" })
			);
			expect(onconfirm).toHaveBeenCalledWith(450);
		});
	});
});
