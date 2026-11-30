// Layout contract for the Workshop. jsdom has no layout engine, so these
// assert the shipped CSS source; the real widths still need a browser check.
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";

const root = resolve(__dirname, "../../components/workshop");
const read = (file: string): string => readFileSync(resolve(root, file), "utf8");
const style = (file: string): string => read(file).split("<style>")[1] ?? "";

describe("Workshop item page layout", () => {
	const css = style("WorkshopDetail.svelte");
	const base = css.split("@media (min-width: 1024px)")[0];

	it("stacks gallery over facts below the desktop breakpoint", () => {
		expect(base).toMatch(/\.workshop-detail-main\s*\{[^}]*flex-direction:\s*column/);
		expect(base).not.toMatch(/grid-template-columns:\s*minmax\(0, 3fr\)/);
	});

	it("puts the gallery left and the facts right on desktop, with no fixed max-width", () => {
		expect(css).toMatch(
			/@media \(min-width: 1024px\)[\s\S]*grid-template-columns:\s*minmax\(0, 3fr\) minmax\(16rem, 2fr\)/
		);
		expect(css).not.toMatch(/max-width\s*:/);
	});

	it("lets long names and credits wrap instead of widening the page", () => {
		expect(css).toMatch(/overflow-wrap:\s*anywhere/);
		expect(css).toMatch(/\.workshop-detail-main\s*\{[^}]*min-width:\s*0/);
	});
});

describe("Workshop browse layout", () => {
	const css = style("WorkshopBrowse.svelte");

	it("uses two columns on a phone and reflows to auto-fill from 600 px", () => {
		const base = css.split("@media (min-width: 600px)")[0];
		expect(base).toMatch(/\.workshop-grid\s*\{[^}]*repeat\(2, minmax\(0, 1fr\)\)/);
		expect(css).toMatch(
			/@media \(min-width: 600px\)[\s\S]*repeat\(auto-fill, minmax\(15rem, 1fr\)\)/
		);
	});

	it("puts the tag rail beside the grid only from 1024 px, and has no fixed max-width", () => {
		expect(css).toMatch(
			/@media \(min-width: 1024px\)[\s\S]*minmax\(10rem, 14rem\) minmax\(0, 1fr\)/
		);
		expect(css).not.toMatch(/max-width\s*:/);
	});

	it("keeps every touch target at 44 px", () => {
		expect(css).toMatch(/\.workshop-sort,\s*\.workshop-tag\s*\{[^}]*min-height:\s*44px/);
		expect(css).toMatch(/\.workshop-control\s*\{[^}]*min-height:\s*44px/);
		expect(css).toMatch(/\.workshop-upload-button\s*\{[^}]*min-height:\s*44px/);
	});

	it("scrolls the strip sideways inside its own box, not the page", () => {
		expect(css).toMatch(/\.workshop-strip\s*\{[^}]*overflow-x:\s*auto/);
		expect(css).toMatch(/scroll-snap-type:\s*x proximity/);
	});

	it("lets every grid cell shrink, so a long name cannot push a column wide", () => {
		expect(css).toMatch(/\.workshop-grid > li\s*\{[^}]*min-width:\s*0/);
		expect(css).toMatch(/\.workshop-browse\s*\{[^}]*min-width:\s*0/);
	});

	it("stops the skeleton and the card lift under reduced motion", () => {
		expect(css).toMatch(
			/prefers-reduced-motion: reduce[\s\S]*\.workshop-skeleton\s*\{[^}]*animation:\s*none/
		);
		const card = style("WorkshopCard.svelte");
		expect(card).toMatch(/prefers-reduced-motion: reduce[\s\S]*transition:\s*none/);
		expect(card).toMatch(/prefers-reduced-motion: reduce[\s\S]*transform:\s*none/);
	});
});

describe("Workshop phone layout at 375 and 390 px", () => {
	const browse = style("WorkshopBrowse.svelte");
	const detail = style("WorkshopDetail.svelte");

	it("keeps the filter bar in one column below 720 px", () => {
		expect(browse).toMatch(/\.workshop-toolbar\s*\{[^}]*grid-template-columns:\s*minmax\(0, 1fr\)/);
		expect(browse).toMatch(
			/@media \(min-width: 720px\)[\s\S]*\.workshop-toolbar\s*\{[^}]*minmax\(0, 2fr\) minmax\(0, 3fr\)/
		);
	});

	it("lets the pager and its count line wrap instead of running off the edge", () => {
		expect(browse).toMatch(/\.workshop-pager\s*\{[^}]*flex-wrap:\s*wrap/);
		expect(browse).toMatch(/\.workshop-pager-status\s*\{[^}]*flex-basis:\s*100%/);
		expect(browse).toMatch(/\.workshop-pager-status\s*\{[^}]*overflow-wrap:\s*anywhere/);
	});

	it("keeps every page button and the range select at a 44 px touch target", () => {
		expect(browse).toMatch(/\.workshop-page\s*\{[^}]*min-width:\s*44px[^}]*min-height:\s*44px/);
		expect(browse).toMatch(/\.workshop-control\s*\{[^}]*width:\s*100%/);
	});

	it("has no fixed width wide enough to overflow a 375 px phone", () => {
		// INFO: 340 px is the narrowest phone this pass targets (375 px less the
		//       page padding); a wider fixed minimum would push the page sideways.
		expect(browse).not.toMatch(/^\s+min-width:\s*(?:3[4-9]\d|[4-9]\d{2,}|\d{4,})px/m);
		expect(detail).not.toMatch(/^\s+min-width:\s*(?:3[4-9]\d|[4-9]\d{2,}|\d{4,})px/m);
		expect(detail).not.toMatch(/^\s+width:\s*(?:3[4-9]\d|[4-9]\d{2,}|\d{4,})px/m);
	});

	it("stacks the item page, and its gallery never widens it", () => {
		const base = detail.split("@media (min-width: 1024px)")[0];
		expect(detail).toMatch(/\.workshop-detail-main\s*\{[^}]*flex-direction:\s*column/);
		expect(style("WorkshopGallery.svelte")).toMatch(/\.workshop-gallery\s*\{[^}]*min-width:\s*0/);
	});
});

describe("Workshop tokens and borders", () => {
	it.each([
		"WorkshopBrowse",
		"WorkshopCard",
		"WorkshopDetail",
		"WorkshopGallery",
		"WorkshopMarkdown"
	])("%s.svelte uses no raw colour", (name) => {
		expect(style(`${name}.svelte`)).not.toMatch(/#[0-9a-fA-F]{3,8}\b|rgba?\(|hsla?\(/);
	});

	it("frames the card with a notch border and never marks a state by colour alone", () => {
		expect(read("WorkshopCard.svelte")).toMatch(/class="workshop-card pixel-bordered"/);
		const browse = style("WorkshopBrowse.svelte");
		expect(browse).toMatch(/aria-pressed="true"\][\s\S]*border:\s*3px double/);
		expect(style("WorkshopGallery.svelte")).toMatch(
			/aria-pressed="true"\][\s\S]*border:\s*3px double/
		);
	});
});
