import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { cleanup, render, screen } from "@testing-library/svelte";
import { flushSync } from "svelte";
import {
	overrideCosmeticView,
	storeCosmeticView,
	type TableLook
} from "$lib/cosmetics/cosmeticView.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import CosmeticViewHarness from "./CosmeticViewHarness.svelte";

const EQUIPPED = {
	card_face: "uni:card_face_midnight",
	card_back: "uni:card_back_stars",
	playmat: "uni:playmat_dusk",
	background: null
};

describe("storeCosmeticView", () => {
	beforeEach(() => storeCosmetics.reset());
	afterEach(() => storeCosmetics.reset());

	it("mirrors the equipped slots, with the fx slots empty", () => {
		storeCosmetics.slots = { ...EQUIPPED };

		expect(storeCosmeticView.look).toEqual({ ...EQUIPPED, fx_draw: null, fx_win: null });
	});

	it("follows an equip reactively", () => {
		const seen: (string | null)[] = [];
		const stop = $effect.root(() => {
			$effect(() => {
				seen.push(storeCosmeticView.look.playmat);
			});
		});
		flushSync();

		storeCosmetics.slots = { ...storeCosmetics.slots, playmat: "uni:playmat_dusk" };
		flushSync();
		stop();

		expect(seen).toEqual([null, "uni:playmat_dusk"]);
	});
});

describe("overrideCosmeticView", () => {
	beforeEach(() => storeCosmetics.reset());
	afterEach(() => storeCosmetics.reset());

	it("lets an override key win and other keys fall through to the base", () => {
		storeCosmetics.slots = { ...EQUIPPED };
		const view = overrideCosmeticView(storeCosmeticView, () => ({
			playmat: "uni:playmat_other"
		}));

		expect(view.look.playmat).toBe("uni:playmat_other");
		expect(view.look.card_face).toBe(EQUIPPED.card_face);
		expect(view.look.card_back).toBe(EQUIPPED.card_back);
	});

	it("treats an explicit null as the default look and undefined as fall-through", () => {
		storeCosmetics.slots = { ...EQUIPPED };
		const view = overrideCosmeticView(storeCosmeticView, () => ({
			card_face: null,
			card_back: undefined
		}));

		expect(view.look.card_face).toBeNull();
		expect(view.look.card_back).toBe(EQUIPPED.card_back);
	});

	it("carries an fx override, which the base never sets", () => {
		const view = overrideCosmeticView(storeCosmeticView, () => ({ fx_win: "uni:fx_win_test" }));

		expect(view.look.fx_win).toBe("uni:fx_win_test");
		expect(view.look.fx_draw).toBeNull();
	});

	it("re-resolves when the override or the base changes", () => {
		let override = $state<Partial<TableLook>>({ card_face: "uni:card_face_a" });
		const view = overrideCosmeticView(storeCosmeticView, () => override);
		const seen: string[] = [];
		const stop = $effect.root(() => {
			$effect(() => {
				seen.push(`${view.look.card_face}|${view.look.playmat}`);
			});
		});
		flushSync();

		override = { card_face: "uni:card_face_b" };
		flushSync();
		storeCosmetics.slots = { ...storeCosmetics.slots, playmat: "uni:playmat_dusk" };
		flushSync();
		stop();

		expect(seen).toEqual([
			"uni:card_face_a|null",
			"uni:card_face_b|null",
			"uni:card_face_b|uni:playmat_dusk"
		]);
	});
});

describe("useCosmeticView", () => {
	beforeEach(() => storeCosmetics.reset());
	afterEach(() => {
		cleanup();
		storeCosmetics.reset();
	});

	it("reads the equipped store without a provider", () => {
		storeCosmetics.slots = { ...EQUIPPED };
		render(CosmeticViewHarness);

		expect(screen.getByTestId("look-card-face").textContent).toBe(EQUIPPED.card_face);
		expect(screen.getByTestId("look-playmat").textContent).toBe(EQUIPPED.playmat);
	});

	it("reads the provided view under a provider", () => {
		storeCosmetics.slots = { ...EQUIPPED };
		const view = overrideCosmeticView(storeCosmeticView, () => ({
			card_face: null,
			playmat: "uni:playmat_other"
		}));
		render(CosmeticViewHarness, { props: { view } });

		expect(screen.getByTestId("look-card-face").textContent).toBe("default");
		expect(screen.getByTestId("look-playmat").textContent).toBe("uni:playmat_other");
	});
});
