import { describe, it, expect } from "vitest";
import {
	MENU_LABEL_MAX_PX,
	MENU_LABEL_MIN_PX,
	MENU_TILE_TEXT_WIDTH_PX,
	fitMenuLabel,
	menuLabelFontSizePx,
	widestWordEm
} from "$components/shell/menuLabelSize";
import de from "../../../../../messages/de.json";
import en from "../../../../../messages/en.json";
import es from "../../../../../messages/es.json";
import it_ from "../../../../../messages/it.json";
import ja from "../../../../../messages/ja.json";
import ko from "../../../../../messages/ko.json";
import pseudo from "../../../../../messages/pseudo.json";
import ru from "../../../../../messages/ru.json";
import uk from "../../../../../messages/uk.json";
import zh from "../../../../../messages/zh.json";

const LOCALES: Record<string, Record<string, string>> = {
	de,
	en,
	es,
	it: it_,
	ja,
	ko,
	pseudo,
	ru,
	uk,
	zh
};
const KEYS = ["nav_settings", "nav_leaderboard", "collection_title"];

describe("menuLabelFontSizePx", () => {
	it("keeps the full size for a short label", () => {
		expect(menuLabelFontSizePx("Settings")).toBe(MENU_LABEL_MAX_PX);
	});

	it("shrinks a long single word", () => {
		expect(menuLabelFontSizePx("Einstellungen")).toBeLessThan(MENU_LABEL_MAX_PX);
	});

	it("sizes by the widest word, not the whole label", () => {
		expect(menuLabelFontSizePx("Таблица лидеров")).toBe(menuLabelFontSizePx("Таблица"));
	});

	it("never goes below the minimum", () => {
		expect(menuLabelFontSizePx("x".repeat(60))).toBe(MENU_LABEL_MIN_PX);
	});

	it("counts a wide CJK glyph as one full em", () => {
		expect(widestWordEm("設定")).toBe(2);
	});

	it("fits the tile text box for every locale label", () => {
		for (const [locale, messages] of Object.entries(LOCALES)) {
			for (const key of KEYS) {
				const label = messages[key];
				const size = menuLabelFontSizePx(label);
				expect(
					widestWordEm(label) * size,
					`${locale}.${key} "${label}" overflows the tile`
				).toBeLessThanOrEqual(MENU_TILE_TEXT_WIDTH_PX + 0.01);
			}
		}
	});
});

/** The menu tile is 5rem square; the root font is 14 px at 320 px wide. */
const TILE_SIDE_PX_BY_VIEWPORT = { 320: 70, 360: 70.2, 390: 76.05 };
const TILE_PADDING_PX = 4;

/**
 * A label and its tile with a fake layout: the label is as wide as its
 * widest word, which is `wordEm` em of its current font size.
 */
function layOut(tileSidePx: number, wordEm: number) {
	const tile = document.createElement("button");
	tile.style.padding = `${TILE_PADDING_PX}px`;
	const label = document.createElement("span");
	tile.append(label);
	document.body.append(tile);
	Object.defineProperty(tile, "clientWidth", { get: () => Math.floor(tileSidePx) });
	Object.defineProperty(label, "scrollWidth", {
		get: () => Math.ceil(wordEm * Number.parseFloat(label.style.fontSize || "0"))
	});
	return { tile, label };
}

describe("fitMenuLabel", () => {
	it.each(Object.entries(TILE_SIDE_PX_BY_VIEWPORT))(
		"shrinks Leaderboard into the %s px wide tile",
		(_viewport, tileSidePx) => {
			// INFO: 9.14 em is "Leaderboard" in Habbo, measured in Chromium.
			const { tile, label } = layOut(tileSidePx, 9.14);

			fitMenuLabel(label, tile);

			const textBoxPx = Math.floor(tileSidePx) - 2 * TILE_PADDING_PX;
			expect(label.scrollWidth).toBeLessThanOrEqual(textBoxPx);
			expect(Number.parseFloat(label.style.fontSize)).toBeGreaterThan(MENU_LABEL_MIN_PX);
		}
	);

	it("keeps the full size for a label that fits", () => {
		const { tile, label } = layOut(76, 6);

		fitMenuLabel(label, tile);

		expect(label.style.fontSize).toBe(`${MENU_LABEL_MAX_PX}px`);
	});

	it("grows a label back when the tile gets wider", () => {
		const { tile, label } = layOut(76, 6);
		label.style.fontSize = "7px";

		fitMenuLabel(label, tile);

		expect(label.style.fontSize).toBe(`${MENU_LABEL_MAX_PX}px`);
	});

	it("stops at the minimum size", () => {
		const { tile, label } = layOut(70, 40);

		fitMenuLabel(label, tile);

		expect(label.style.fontSize).toBe(`${MENU_LABEL_MIN_PX}px`);
	});

	it("shrinks a label that wraps to so many lines that the tile grows taller", () => {
		const { tile, label } = layOut(70, 5);
		// INFO: four lines of 1.1 line height plus a 28 px icon and gap.
		Object.defineProperty(tile, "clientHeight", {
			get: () => Math.max(70, Math.ceil(28 + 4 * 1.1 * Number.parseFloat(label.style.fontSize)))
		});

		fitMenuLabel(label, tile);

		expect(tile.clientHeight).toBe(tile.clientWidth);
		expect(Number.parseFloat(label.style.fontSize)).toBeLessThan(MENU_LABEL_MAX_PX);
	});

	it("leaves the estimate alone when there is no layout", () => {
		const { tile, label } = layOut(0, 9.14);
		label.style.fontSize = "9.5px";

		fitMenuLabel(label, tile);

		expect(label.style.fontSize).toBe("9.5px");
	});
});
