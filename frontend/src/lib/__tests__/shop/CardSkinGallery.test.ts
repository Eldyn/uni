import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/svelte";
import type { CatalogueItem } from "$lib/avatar/types";
import CardSkinGallery from "$components/shop/CardSkinGallery.svelte";
import gallerySource from "../../components/shop/CardSkinGallery.svelte?raw";

const STILL_BOB: [number, number][] = [
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0]
];

function skin(path: string, faces?: Record<string, string>): CatalogueItem {
	return {
		id: "uni:card_face_test",
		slot: "card_face",
		name: "Test",
		asset: { kind: "still", path, bob: STILL_BOB, ...(faces ? { faces } : {}) },
		regions: 0,
		tint: "none",
		rarity: "rare",
		price: 400
	} as CatalogueItem;
}

function renderGallery(item: CatalogueItem) {
	return render(CardSkinGallery, { props: { asset: item.asset, itemName: "Test" } });
}

afterEach(() => {
	cleanup();
	vi.restoreAllMocks();
});

describe("CardSkinGallery", () => {
	it("lists every face of a full skin, labelled, with the 7 picked", () => {
		renderGallery(skin("cards/skins/midnight"));

		const faces = screen.getAllByRole("radio");
		expect(faces.map((face) => face.getAttribute("aria-label"))).toEqual([
			"0",
			"1",
			"2",
			"3",
			"4",
			"5",
			"6",
			"7",
			"8",
			"9",
			"Skip",
			"Reverse",
			"+2",
			"Wild",
			"+4",
			"Bomb"
		]);
		expect(screen.getByRole("radio", { name: "7" }).getAttribute("aria-checked")).toBe("true");
		expect(screen.getByRole("img", { name: "Test, 7" })).toBeTruthy();
	});

	it("lists only the faces a base-folder skin maps", () => {
		renderGallery(
			skin("cards", {
				skip: "cards/skins/x/skip.png",
				jolly_draw4: "cards/skins/x/jolly_draw4.png"
			})
		);

		expect(screen.getAllByRole("radio").map((face) => face.getAttribute("aria-label"))).toEqual([
			"Skip",
			"+4"
		]);
		expect(screen.getByRole("img", { name: "Test, Skip" })).toBeTruthy();
	});

	it("draws a mapped face from its own art and the rest from the folder", () => {
		vi.spyOn(HTMLElement.prototype, "clientHeight", "get").mockImplementation(function (
			this: HTMLElement
		) {
			return this.classList.contains("skin-gallery") ? 300 : 0;
		});
		const { container } = renderGallery(
			skin("cards/skins/midnight", { skip: "cards/skins/midnight/skip_alt.png" })
		);
		const skipButton = screen.getByRole("radio", { name: "Skip" });
		expect(skipButton.innerHTML).toContain("/assets/cards/skins/midnight/skip_alt.png");
		const sevenButton = screen.getByRole("radio", { name: "7" });
		expect(sevenButton.innerHTML).toContain("/assets/cards/skins/midnight/7.png");
		expect(container.querySelector(".gallery-main [data-face='7']")).toBeTruthy();
		expect(container.querySelector(".gallery-row")?.getAttribute("data-style")).toBe("cards");
	});

	it("marks a face the skin has no art for as the standard art", async () => {
		vi.spyOn(HTMLElement.prototype, "clientHeight", "get").mockImplementation(function (
			this: HTMLElement
		) {
			return this.classList.contains("skin-gallery") ? 300 : 0;
		});
		renderGallery(skin("cards/skins/midnight"));

		const bomb = screen.getByRole("radio", { name: "Bomb" });
		expect(bomb.querySelector(".face-base")).toBeNull();
		const probe = bomb.querySelector<HTMLImageElement>('img.skin-probe[src*="bomb"]');
		expect(probe).toBeTruthy();

		await fireEvent.error(probe!);

		expect(bomb.querySelector(".face-base")?.textContent?.trim()).toBe("Standard art");

		await fireEvent.click(bomb);
		expect(screen.getByRole("img", { name: "Test, Bomb, Standard art" })).toBeTruthy();
	});

	it("shows the clicked face as the large card", async () => {
		const { container } = renderGallery(skin("cards/skins/midnight"));

		await fireEvent.click(screen.getByRole("radio", { name: "Reverse" }));

		expect(screen.getByRole("radio", { name: "Reverse" }).getAttribute("aria-checked")).toBe(
			"true"
		);
		expect(screen.getByRole("img", { name: "Test, Reverse" })).toBeTruthy();
		expect(container.querySelector(".gallery-main [data-face='reverse']")).toBeTruthy();
	});

	it("moves the pick with the arrow, Home and End keys, with one tab stop", async () => {
		renderGallery(skin("cards/skins/midnight"));
		const seven = screen.getByRole("radio", { name: "7" });

		await fireEvent.keyDown(seven, { key: "ArrowRight" });
		const eight = screen.getByRole("radio", { name: "8" });
		expect(eight.getAttribute("aria-checked")).toBe("true");
		expect(document.activeElement).toBe(eight);

		await fireEvent.keyDown(eight, { key: "End" });
		expect(screen.getByRole("radio", { name: "Bomb" }).getAttribute("aria-checked")).toBe("true");

		await fireEvent.keyDown(screen.getByRole("radio", { name: "Bomb" }), { key: "ArrowRight" });
		expect(screen.getByRole("radio", { name: "0" }).getAttribute("aria-checked")).toBe("true");

		const tabStops = screen.getAllByRole("radio").filter((face) => face.tabIndex === 0);
		expect(tabStops).toHaveLength(1);
	});

	it("leaves out the row when the skin has a single face", () => {
		renderGallery(skin("cards", { border: "cards/skins/x/border.png" }));

		expect(screen.queryByRole("radiogroup")).toBeNull();
		expect(screen.getByRole("img", { name: "Test, 7" })).toBeTruthy();
	});

	it("lists the faces as text chips on a short stage", () => {
		const { container } = renderGallery(skin("cards/skins/midnight"));

		expect(container.querySelector(".gallery-row")?.getAttribute("data-style")).toBe("chips");
		expect(container.querySelector(".gallery-row .skin-face")).toBeNull();
		expect(screen.getByRole("radio", { name: "Skip" }).textContent?.trim()).toBe("Skip");
	});

	it("keeps the faces touch sized and honours reduced motion", () => {
		const rule = gallerySource.match(/\.gallery-face\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(rule).toMatch(/min-width:\s*44px/);
		expect(rule).toMatch(/min-height:\s*44px/);
		expect(gallerySource).toMatch(/prefers-reduced-motion/);
	});

	it("styles the face row with the accented scrollbar, hidden for chips", () => {
		const { container } = renderGallery(skin("cards/skins/midnight"));
		const row = container.querySelector(".gallery-row");

		expect(row?.classList.contains("scrollbar-accent")).toBe(true);
		const rowRule = gallerySource.match(/\n\t\.gallery-row\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(rowRule).not.toMatch(/scrollbar-width/);
		expect(gallerySource).toMatch(
			/\.gallery-row\[data-style="chips"\]\s*\{[^}]*scrollbar-width:\s*none/
		);
	});

	it("draws the picked face as a backdrop behind the large card", async () => {
		const { container } = renderGallery(skin("cards/skins/midnight"));

		const title = container.querySelector(".gallery-title");
		expect(title?.textContent?.trim()).toBe("7");
		expect(title?.getAttribute("aria-hidden")).toBe("true");
		expect(container.querySelectorAll(".gallery-title")).toHaveLength(1);
		expect(gallerySource).toMatch(
			/\.gallery-title\s*\{[^}]*color:\s*color-mix\(in srgb, var\(--backdrop-text\)/
		);
		expect(gallerySource).toMatch(/\.gallery-title\s*\{[^}]*font-family:\s*var\(--pypx\)/);
		expect(gallerySource).toMatch(/\.gallery-title\s*\{[^}]*font-weight:\s*800/);

		await fireEvent.click(screen.getByRole("radio", { name: "Reverse" }));
		expect(container.querySelector(".gallery-title")?.textContent?.trim()).toBe("Reverse");
	});

	it("names the skin small in the top-left corner, clear of the control", () => {
		const { container } = renderGallery(skin("cards/skins/midnight"));

		const name = container.querySelector(".gallery-name");
		expect(name?.textContent?.trim()).toBe("Test");
		expect(name?.getAttribute("aria-hidden")).toBe("true");
		const nameRule = gallerySource.match(/\n\t\.gallery-name\s*\{([^}]*)\}/)?.[1] ?? "";
		expect(nameRule).toMatch(/font-family:\s*var\(--tiny\)/);
		expect(nameRule).toMatch(/color:\s*var\(--backdrop-text-h\)/);
		expect(nameRule).toMatch(/pointer-events:\s*none/);
		expect(nameRule).toMatch(/text-overflow:\s*ellipsis/);
		expect(nameRule).toMatch(/inset-inline:\s*[^;]*3\.5rem/);
	});

	it("expands the gallery in place and closes on Escape with focus back on the control", async () => {
		const { container } = renderGallery(skin("cards/skins/midnight"));
		const gallery = container.querySelector<HTMLElement>(".skin-gallery")!;
		const control = screen.getByRole("button", { name: /^Fullscreen/ });

		await fireEvent.click(control);

		expect(gallery.classList.contains("is-fullscreen")).toBe(true);
		expect(control.getAttribute("aria-expanded")).toBe("true");
		expect(document.activeElement).toBe(control);
		expect(container.querySelectorAll(".skin-gallery")).toHaveLength(1);

		await fireEvent.keyDown(window, { key: "Escape" });

		expect(gallery.classList.contains("is-fullscreen")).toBe(false);
		expect(control.getAttribute("aria-expanded")).toBe("false");
		expect(document.activeElement).toBe(control);
	});

	it("leaves the control out when the gallery is decorative", () => {
		render(CardSkinGallery, {
			props: { asset: skin("cards/skins/midnight").asset, itemName: "Test", controls: false }
		});

		expect(screen.queryByRole("button", { name: /Fullscreen/ })).toBeNull();
	});
});
