// The marketplace card: art in a square tile, then the bottom strip with the
// name centred on its own line, a row of price left and wishlist right. The
// card opens the purchase modal; the wishlist toggle is a separate control
// that does not.

import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import MarketplaceCard from "$components/shop/MarketplaceCard.svelte";
import cardSource from "../../components/shop/MarketplaceCard.svelte?raw";
import { cardFaceTileBox } from "$lib/collection/cardFaceThumb";
import { cardFaceFitScale } from "$lib/shop/skinGallery";
import type { CatalogueItem, Loadout } from "$lib/avatar/types";

vi.mock("$lib/avatar/useBakedAvatar.svelte", () => ({
	createBakedAvatar: () => ({
		url: "blob:card",
		set: vi.fn(),
		destroy: vi.fn()
	})
}));

const viewer: Loadout = { shape: "uni:round", skin: "basic:green", slots: {} };

function makeItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return {
		id: "uni:hat_cap",
		slot: "head_top",
		name: "Cap",
		asset: { kind: "still", path: "head_top/uni_hat_cap.png", bob: [[0, 0]] },
		regions: 1,
		rarity: "common",
		price: 80,
		...overrides
	};
}

function renderCard(item: CatalogueItem = makeItem(), props: Record<string, unknown> = {}) {
	const onselect = vi.fn();
	const ontoggle = vi.fn();
	const utils = render(MarketplaceCard, {
		props: {
			item,
			owned: false,
			selected: true,
			loadout: viewer,
			wishlisted: false,
			wishlistCount: 7,
			showWishlist: true,
			onselect,
			ontoggle,
			...props
		}
	});
	return { onselect, ontoggle, ...utils };
}

/** The declarations of one CSS rule, read straight from the component source. */
function cssBlock(source: string, selector: string): string {
	const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
	const match = source.match(new RegExp(`${escaped}\\s*\\{([^}]*)\\}`));
	if (!match) throw new Error(`rule not found: ${selector}`);
	return match[1];
}

afterEach(cleanup);

describe("MarketplaceCard", () => {
	it("puts the name top centre in Pypx thick", () => {
		const block = cssBlock(cardSource, ".marketplace-name");
		expect(block).toMatch(/font-family:\s*var\(--pypx\)/);
		expect(block).toMatch(/font-weight:\s*800/);
		expect(block).toMatch(/text-align:\s*center/);
	});

	it.each([
		["background", "backdrops/dusk_sky.png", "/assets/backdrops/dusk_sky.png"],
		["playmat", "playmat/dusk.png", "/assets/playmat/dusk.png"],
		["card_back", "cards/backs/stars.png", "/assets/cards/backs/stars.png"]
	] as const)("shows the art of a %s item, not the avatar", (slot, path, url) => {
		renderCard(makeItem({ id: `uni:${slot}_x`, slot, asset: { kind: "still", path } }));

		const art = document.querySelector<HTMLImageElement>(".marketplace-art img");
		expect(art?.getAttribute("src")).toBe(url);
		expect(document.querySelector(".marketplace-art .avatar-fit")).toBeNull();
	});

	it("shows the name, the price and the Blank icon", () => {
		renderCard();

		expect(screen.getByText("Cap")).toBeInTheDocument();
		expect(document.querySelector(".marketplace-price")).toHaveTextContent("80");
		expect(screen.getByRole("img", { name: "Blank" })).toBeInTheDocument();
	});

	it("stacks the name above a row of price left and wishlist right", () => {
		const { container } = renderCard();

		const strip = container.querySelector(".marketplace-footer")!;
		expect(strip.firstElementChild).toHaveClass("marketplace-name");

		const meta = strip.querySelector(".marketplace-meta")!;
		expect(meta.firstElementChild).toHaveClass("marketplace-price");
		expect(meta.lastElementChild).toHaveClass("marketplace-wishlist-count");
	});

	it("shows the wishlist count with a bookmark icon", () => {
		const { container } = renderCard(makeItem(), { wishlistCount: 12 });

		const count = container.querySelector("[data-wishlist-count]");
		expect(count).toHaveAttribute("data-wishlist-count", "12");
		expect(count).toHaveTextContent("12");
		expect(count?.querySelector(".marketplace-bookmark")).toBeInTheDocument();
	});

	it("marks the wishlist toggle pressed when the item is wanted", () => {
		const { container } = renderCard(makeItem(), { wishlisted: true });

		expect(container.querySelector("[data-wishlist-toggle]")).toHaveAttribute(
			"aria-pressed",
			"true"
		);
	});

	it("toggles the wishlist without opening the detail", async () => {
		const { container, onselect, ontoggle } = renderCard();

		await fireEvent.click(container.querySelector("[data-wishlist-toggle]")!);

		expect(ontoggle).toHaveBeenCalledTimes(1);
		expect(onselect).not.toHaveBeenCalled();
	});

	it("opens the detail when the rest of the card is clicked", async () => {
		const { onselect } = renderCard();

		await fireEvent.click(screen.getByRole("button", { name: /cap/i }));

		expect(onselect).toHaveBeenCalledTimes(1);
	});

	it("hides the count and the toggle for guests", () => {
		const { container } = renderCard(makeItem(), { showWishlist: false });

		expect(container.querySelector("[data-wishlist-count]")).toBeNull();
		expect(container.querySelector("[data-wishlist-toggle]")).toBeNull();
	});

	it("shows an OWNED ribbon instead of the price for an owned item", () => {
		const { container } = renderCard(makeItem(), { owned: true });

		expect(container.querySelector(".marketplace-owned")).toHaveTextContent("OWNED");
		expect(container.querySelector(".marketplace-price")).toBeNull();
	});

	it("is the grid's single tab stop only when selected", () => {
		const selected = renderCard(makeItem(), { selected: true });
		expect(selected.container.querySelector("[data-item-id]")).toHaveAttribute("tabindex", "0");
		cleanup();

		const idle = renderCard(makeItem(), { selected: false });
		expect(idle.container.querySelector("[data-item-id]")).toHaveAttribute("tabindex", "-1");
	});

	it("stays inside its square tile with the strip overlaid", () => {
		const frame = cssBlock(cardSource, ".marketplace-card-open :global(.rarity-frame)");
		expect(frame).toMatch(/aspect-ratio:\s*1/);

		const footer = cssBlock(cardSource, ".marketplace-footer");
		expect(footer).toMatch(/position:\s*absolute/);
		expect(footer).toMatch(/bottom:\s*0/);
	});

	it("keeps one border: the frame's, not a second one on the art tile", () => {
		const { container } = renderCard();

		const tile = container.querySelector(".marketplace-art-tile");
		expect(tile).not.toHaveClass("pixel-bordered");
		expect(tile?.querySelector(".marketplace-art")).not.toBeNull();

		const tileRule = cssBlock(cardSource, ".marketplace-art-tile");
		expect(tileRule).toMatch(/aspect-ratio:\s*1/);
		expect(tileRule).toMatch(/background:\s*var\(--surface\)/);
		expect(tileRule).not.toMatch(/--pc-fill/);
		expect(tileRule).not.toMatch(/pixel-bordered/);
	});
});

describe("MarketplaceCard card face", () => {
	it("composes the skin face and its border layer", () => {
		renderCard(
			makeItem({
				id: "uni:midnight",
				slot: "card_face",
				asset: { kind: "still", path: "cards/skins/midnight" }
			})
		);

		const face = document.querySelector(".marketplace-card-art .skin-face");
		expect(face?.getAttribute("data-face")).toBe("7");
		expect(face?.innerHTML).toContain("/assets/cards/skins/midnight/7.png");
		expect(face?.innerHTML).toContain("/assets/cards/skins/midnight/border.png");
		expect(document.querySelector(".marketplace-art .avatar-fit")).toBeNull();
	});

	it("falls back to the poster when the skin defines no face art", () => {
		renderCard(
			makeItem({
				id: "uni:card_face_x",
				slot: "card_face",
				asset: { kind: "still", path: "cards", faces: {} }
			})
		);

		expect(document.querySelector(".skin-face")).toBeNull();
		expect(
			document.querySelector<HTMLImageElement>(".marketplace-art img")?.getAttribute("src")
		).toBe("/assets/cards/7.png");
	});
});

describe("MarketplaceCard card fit", () => {
	const TILE = 200;
	const FOOTER = 50;

	it("fits a card on both axes inside the area above the footer", () => {
		const free = cardFaceFitScale(TILE, TILE - FOOTER);
		const whole = cardFaceFitScale(TILE, TILE);

		expect(whole).toBe(3);
		expect(free).toBe(2);

		const box = cardFaceTileBox(free);
		expect(box.height).toBeLessThanOrEqual(TILE - FOOTER);
		expect(box.width).toBeLessThanOrEqual(TILE);
	});

	it("reserves the footer under the card instead of letting it cover the art", () => {
		const { container } = renderCard(
			makeItem({
				id: "uni:midnight",
				slot: "card_face",
				asset: { kind: "still", path: "cards/skins/midnight" }
			})
		);

		const art = container.querySelector<HTMLElement>(".marketplace-card-art");
		expect(art?.getAttribute("style")).toContain("--card-footer");
		expect(cardSource).toMatch(/bind:clientHeight=\{footerHeight\}/);

		const rule = cssBlock(cardSource, ".marketplace-card-art");
		expect(rule).toMatch(/inset:\s*0 0 var\(--card-footer/);
		expect(rule).toMatch(/place-items:\s*center/);
	});

	it("draws the composed face at a whole pixel scale, not by width only", () => {
		renderCard(
			makeItem({
				id: "uni:midnight",
				slot: "card_face",
				asset: { kind: "still", path: "cards/skins/midnight" }
			})
		);

		const face = document.querySelector<HTMLElement>(".marketplace-card-art .skin-face");
		const style = face?.getAttribute("style") ?? "";
		const width = Number(style.match(/width:\s*(\d+)px/)?.[1]);
		const height = Number(style.match(/height:\s*(\d+)px/)?.[1]);
		expect(height / width).toBeCloseTo(60 / 43);
		expect(cardSource).toMatch(/cardFaceFitScale\(artWidth/);
		expect(cardSource).not.toMatch(/cardFaceTileScale/);
	});

	it("draws a card back as a contained card above the footer", () => {
		const { container } = renderCard(
			makeItem({
				id: "uni:stars",
				slot: "card_back",
				asset: { kind: "still", path: "cards/backs/stars.png" }
			})
		);

		const art = container.querySelector<HTMLImageElement>(".marketplace-card-art img");
		expect(art?.getAttribute("src")).toBe("/assets/cards/backs/stars.png");
		expect(art?.getAttribute("style")).toContain("width: 43px");
		expect(art?.getAttribute("style")).toContain("height: 60px");
		expect(container.querySelector(".marketplace-art-image")).toBeNull();

		const rule = cssBlock(cardSource, ".marketplace-card-art-image");
		expect(rule).toMatch(/object-fit:\s*contain/);
		expect(rule).not.toMatch(/object-fit:\s*cover/);
		expect(rule).toMatch(/image-rendering:\s*pixelated/);
	});

	it("draws the base back when a card back has no poster", () => {
		const { container } = renderCard(
			makeItem({
				id: "uni:backless",
				slot: "card_back",
				asset: { kind: "still", path: "" }
			})
		);

		expect(
			container.querySelector<HTMLImageElement>(".marketplace-card-art img")?.getAttribute("src")
		).toBe("/assets/cards/back.png");
	});
});

describe("MarketplaceCard table art", () => {
	it.each(["background", "playmat"] as const)("bleeds a %s art to the tile edges", (slot) => {
		const { container } = renderCard(
			makeItem({
				id: `uni:${slot}_x`,
				slot,
				asset: { kind: "still", path: "backdrops/dusk_sky.png" }
			})
		);

		expect(container.querySelector(".marketplace-art-image")).toHaveClass("full-bleed-art");
	});

	it("keeps a card back out of the full-bleed table rule", () => {
		const { container } = renderCard(
			makeItem({
				id: "uni:card_back_x",
				slot: "card_back",
				asset: { kind: "still", path: "cards/backs/stars.png" }
			})
		);

		expect(container.querySelector(".marketplace-art-image")).toBeNull();
		expect(container.querySelector(".marketplace-card-art")).not.toBeNull();
	});

	it("draws table art with no inset and keeps pixel art crisp", () => {
		const bleed = cssBlock(cardSource, ".marketplace-art-image.full-bleed-art");
		expect(bleed).toMatch(/padding:\s*0/);
		expect(bleed).toMatch(/object-fit:\s*cover/);

		const base = cssBlock(cardSource, ".marketplace-art-image");
		expect(base).toMatch(/image-rendering:\s*pixelated/);
	});
});

const NOW = Date.parse("2026-10-26T12:00:00Z");
const DAY_MS = 24 * 60 * 60 * 1000;

function isoAt(offsetMs: number): string {
	return new Date(NOW + offsetMs).toISOString();
}

function eyesItem(overrides: Partial<CatalogueItem> = {}): CatalogueItem {
	return makeItem({ id: "uni:eyes_dot", slot: "eyes", name: "Dot", ...overrides });
}

function saleItem(untilOffsetMs: number): CatalogueItem {
	return eyesItem({
		price: 100,
		sale: { price: 60, from: isoAt(-DAY_MS), until: isoAt(untilOffsetMs) }
	});
}

describe("MarketplaceCard type plate", () => {
	it("shows the item type with its localized label", () => {
		const { container } = renderCard(eyesItem(), { nowMs: NOW });

		const plate = container.querySelector(".type-plate");
		expect(plate).toHaveAttribute("data-type", "avatar");
		expect(plate).toHaveTextContent("Avatar");
		expect(plate).toHaveAttribute("aria-hidden", "true");
	});

	it("draws the plate border with pixel-bordered, filled with the type colour", () => {
		const { container } = renderCard(eyesItem(), { nowMs: NOW });

		const plate = container.querySelector(".type-plate");
		expect(plate).toHaveClass("pixel-bordered");
		expect(plate).not.toHaveClass("pixel-corners");

		const plateRules = [...cardSource.matchAll(/([^{}]*\.type-plate[^{}]*)\{([^}]*)\}/g)]
			.filter(([, selector]) => !selector.includes("data-type"))
			.map(([, , body]) => body)
			.join("\n");
		expect(plateRules).not.toMatch(/border:\s*2px solid/);
		expect(plateRules).not.toMatch(/background:/);
		expect(plateRules).toMatch(/--pc-fill:\s*var\(--type-colour\)/);
	});

	it("can hide the plate", () => {
		const { container } = renderCard(eyesItem(), { nowMs: NOW, showTypePlate: false });

		expect(container.querySelector(".type-plate")).toBeNull();
	});

	it("keeps the type icon and drops the text in a compact card", () => {
		const { container } = renderCard(eyesItem(), { nowMs: NOW });

		expect(container.querySelector(".type-plate .type-glyph")).toBeTruthy();
		expect(container.querySelector(".type-plate-label")).toHaveTextContent("Avatar");
		expect(cardSource).toMatch(/container-type:\s*inline-size/);
		expect(cardSource).toMatch(
			/@container marketplace-card \(max-width: 10rem\)[\s\S]*?\.type-plate-label\s*\{[^}]*display:\s*none/
		);
	});
});

describe("MarketplaceCard NEW flag", () => {
	it("flags an item added three days ago", () => {
		const { container } = renderCard(eyesItem({ added: isoAt(-3 * DAY_MS) }), { nowMs: NOW });

		const flag = container.querySelector(".new-flag");
		expect(flag).toHaveTextContent("NEW");
		expect(flag).toHaveAttribute("aria-hidden", "true");
	});

	it("does not flag an old item", () => {
		const { container } = renderCard(eyesItem({ added: isoAt(-90 * DAY_MS) }), { nowMs: NOW });

		expect(container.querySelector(".new-flag")).toBeNull();
	});

	it("does not flag an owned item", () => {
		const { container } = renderCard(eyesItem({ added: isoAt(-3 * DAY_MS) }), {
			nowMs: NOW,
			owned: true
		});

		expect(container.querySelector(".new-flag")).toBeNull();
	});
});

describe("MarketplaceCard sale price", () => {
	it("strikes the old price and shows the sale price and the percent off", () => {
		const { container } = renderCard(saleItem(DAY_MS), { nowMs: NOW });

		expect(container.querySelector("s.price-old")).toHaveTextContent("100");
		expect(container.querySelector(".price-current")).toHaveTextContent("60");
		expect(container.querySelector(".marketplace-price")).toContainElement(
			screen.getByRole("img", { name: "Blank" })
		);
		expect(container.querySelector(".sale-flag")).toHaveTextContent("-40%");
	});

	it("shows the plain price when the sale has ended", () => {
		const { container } = renderCard(saleItem(-60 * 60 * 1000), { nowMs: NOW });

		expect(container.querySelector("s.price-old")).toBeNull();
		expect(container.querySelector(".sale-flag")).toBeNull();
		expect(container.querySelector(".price-current")).toHaveTextContent("100");
	});

	it("shows only OWNED for an owned item on sale", () => {
		const { container } = renderCard(saleItem(DAY_MS), { nowMs: NOW, owned: true });

		expect(container.querySelector(".marketplace-owned")).toHaveTextContent("OWNED");
		expect(container.querySelector(".marketplace-price")).toBeNull();
		expect(container.querySelector(".sale-flag")).toBeNull();
	});

	it("colours the sale flag red", () => {
		expect(cssBlock(cardSource, ".sale-flag")).toMatch(/var\(--redCard\)/);
	});
});

describe("MarketplaceCard flags", () => {
	it.each([
		[".new-flag", "--greenCard"],
		[".sale-flag", "--redCard"]
	])("draws %s with pixel-bordered, filled with %s", (selector, colour) => {
		const item = eyesItem({
			added: isoAt(-3 * DAY_MS),
			price: 100,
			sale: { price: 60, from: isoAt(-DAY_MS), until: isoAt(DAY_MS) }
		});
		const { container } = renderCard(item, { nowMs: NOW });

		const flag = container.querySelector(selector);
		expect(flag).toHaveClass("pixel-bordered");
		expect(flag).not.toHaveClass("pixel-corners");

		const flagRules = [...cardSource.matchAll(/([^{}]*)\{([^}]*)\}/g)]
			.filter(([, rule]) => rule.split(",").some((part) => part.trim().startsWith(selector)))
			.map(([, , body]) => body)
			.join("\n");
		expect(flagRules).not.toMatch(/border:\s*2px solid/);
		expect(flagRules).not.toMatch(/background:/);
		expect(flagRules).toMatch(/--pc-border:\s*var\(--pixel-shadow\)/);
		expect(flagRules).toMatch(new RegExp(`--pc-fill:\\s*var\\(${colour}\\)`));
		expect(flagRules).toMatch(/padding:\s*calc\(0\.1rem \+ 2px\) calc\(0\.3rem \+ 2px\)/);
	});
});

describe("MarketplaceCard open button", () => {
	it("names the item, its type and its price", () => {
		renderCard(saleItem(DAY_MS), { nowMs: NOW });

		const button = screen.getByRole("button", { name: /dot/i });
		expect(button).toHaveAccessibleName(expect.stringContaining("Avatar"));
		expect(button).toHaveAccessibleName(expect.stringContaining("60"));
		expect(button).toHaveAccessibleName(expect.stringContaining("-40%"));
	});

	it("names OWNED instead of a price for an owned item", () => {
		renderCard(eyesItem(), { nowMs: NOW, owned: true });

		const button = screen.getByRole("button", { name: /dot/i });
		expect(button).toHaveAccessibleName(expect.stringContaining("OWNED"));
		expect(button).not.toHaveAccessibleName(expect.stringContaining("80"));
	});

	it("opens once on Enter", async () => {
		const { onselect } = renderCard(eyesItem(), { nowMs: NOW });

		await fireEvent.keyDown(screen.getByRole("button", { name: /dot/i }), { key: "Enter" });

		expect(onselect).toHaveBeenCalledTimes(1);
	});
});
