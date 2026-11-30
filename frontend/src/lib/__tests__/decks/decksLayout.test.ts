// Layout contract for Decks and Workshop. jsdom has no layout engine, so these
// assert the shipped CSS source; real widths still need a browser check.
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";

const root = resolve(__dirname, "../../components");
const read = (file: string): string => readFileSync(resolve(root, file), "utf8");
const style = (file: string): string => read(file).split("<style>")[1] ?? "";

describe("Decks and Workshop backdrop", () => {
	it.each(["decks/DecksScreen.svelte", "workshop/WorkshopScreen.svelte"])(
		"%s paints no opaque plate over the shell backdrop",
		(file) => {
			const css = style(file);
			expect(css).not.toMatch(/background(-color)?\s*:/);
			expect(read(file)).not.toMatch(/ShopBackdrop/);
		}
	);

	it("shell keeps one backdrop for decks and workshop", () => {
		const shell = read("shell/ShellFrame.svelte");
		expect(shell).toMatch(/decks:\s*0\.35/);
		expect(shell).toMatch(/workshop:\s*0\.35/);
	});
});

describe("Deck detail desktop layout", () => {
	const css = style("decks/DeckDetail.svelte");

	it("has no fixed max-width", () => {
		expect(css).not.toMatch(/max-width\s*:/);
	});

	it("splits side column and growing main column on desktop", () => {
		expect(css).toMatch(
			/@media \(min-width: 1024px\)[\s\S]*grid-template-columns:\s*minmax\(16rem, 24rem\) minmax\(0, 1fr\)/
		);
	});

	it("stacks below the desktop breakpoint", () => {
		const base = css.split("@media (min-width: 1024px)")[0];
		expect(base).toMatch(/\.deck-detail-body[\s\S]*flex-direction:\s*column/);
		expect(base).not.toMatch(/grid-template-columns:\s*minmax\(16rem/);
	});
});

describe("Deck editor desktop layout", () => {
	const css = style("decks/DeckEditor.svelte");

	it("has no fixed max-width", () => {
		expect(css).not.toMatch(/max-width\s*:/);
	});

	it("uses two columns on desktop with wide sections spanning both", () => {
		expect(css).toMatch(/@media \(min-width: 1024px\)[\s\S]*repeat\(2, minmax\(0, 1fr\)\)/);
		expect(css).toMatch(/\.deck-editor-wide[\s\S]*grid-column:\s*1 \/ -1/);
	});
});

describe("Deck browse phone layout", () => {
	it("stacks the toolbar fields at 640px and below", () => {
		expect(style("decks/DecksBrowse.svelte")).toMatch(
			/@media \(max-width: 640px\)[\s\S]*\.deck-toolbar[\s\S]*grid-template-columns:\s*minmax\(0, 1fr\)/
		);
	});
});
