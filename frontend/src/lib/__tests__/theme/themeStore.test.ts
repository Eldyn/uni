/**
 * The running card palette: the scheme store plus the colour-blind option are
 * the only inputs. Hand, table, piles and previews all read `cardColor`, so this
 * pins the two entry points the surfaces share.
 */

import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { cardColor, currentCardPaletteKey, storeTheme } from "$stores/theme.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import type { ColorScheme } from "$lib/theme";

describe("the running card palette", () => {
	let scheme: ColorScheme;
	let colourBlind: boolean;

	beforeEach(() => {
		scheme = storeTheme.scheme;
		colourBlind = storeRenderSettings.colourBlindCards;
		storeTheme.scheme = "dark";
		storeRenderSettings.colourBlindCards = false;
	});

	afterEach(() => {
		storeTheme.scheme = scheme;
		storeRenderSettings.colourBlindCards = colourBlind;
	});

	it("draws the shipped dark suits with the option off", () => {
		expect(cardColor("red")).toBe("#bd3130");
		expect(cardColor("yellow")).toBe("#f2cc47");
		expect(currentCardPaletteKey()).toBe("dark");
	});

	it("forces the friendly suits in dark mode when the option is on", () => {
		storeRenderSettings.colourBlindCards = true;
		expect(cardColor("red")).toBe("#ca4a49");
		expect(cardColor("green")).toBe("#79bd4c");
		expect(cardColor("blue")).toBe("#1790df");
		expect(cardColor("yellow")).toBe("#f6d55e");
		expect(currentCardPaletteKey()).toBe("dark-friendly");
	});

	it("restores the shipped dark suits when the option is switched off", () => {
		storeRenderSettings.colourBlindCards = true;
		expect(cardColor("blue")).toBe("#1790df");

		storeRenderSettings.colourBlindCards = false;
		expect(cardColor("blue")).toBe("#0470dd");
		expect(currentCardPaletteKey()).toBe("dark");
	});

	it("draws the friendly suits in the light scheme regardless of the option", () => {
		storeTheme.scheme = "light";
		expect(cardColor("red")).toBe("#ca4a49");
		expect(currentCardPaletteKey()).toBe("light");

		storeRenderSettings.colourBlindCards = true;
		expect(cardColor("red")).toBe("#ca4a49");
		expect(currentCardPaletteKey()).toBe("light");
	});

	it("leaves the generic body on the scheme neutral in dark mode with the option on", () => {
		storeRenderSettings.colourBlindCards = true;
		expect(cardColor("white")).toBe("#aaaaaa");
		expect(cardColor("black")).toBe("#1f1b18");
	});
});
