import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { fireEvent, render, screen } from "@testing-library/svelte";
import { tick } from "svelte";
import LoaderCard from "$components/common/loader/LoaderCard.svelte";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import { getCatalogue, resetContentCache, setCatalogueForTest } from "$lib/avatar/catalogue";
import type { CatalogueItem } from "$lib/avatar/types";

const FACE = { type: "red", value: "7" } as const;
const BOB: [number, number][] = [
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0],
	[0, 0]
];

function equipFace(itemId: string | null): void {
	storeCosmetics.slots = {
		card_face: itemId,
		card_back: null,
		playmat: null,
		background: null
	};
}

function installSkin(faces: Record<string, string>): string {
	const id = "uni:card_face_test";
	const skin = {
		id,
		slot: "card_face",
		name: "Test",
		asset: { kind: "still", path: "cards/skins/test", bob: BOB, faces },
		regions: 0,
		tint: "none",
		rarity: "rare",
		price: 400
	} as CatalogueItem;
	const catalogue = getCatalogue();
	setCatalogueForTest({ ...catalogue, items: [...catalogue.items, skin] });
	return id;
}

function borderSpriteStyle(): string | null {
	return (
		screen
			.getByTestId("loader-card-border")
			.querySelector(".tinted-sprite")
			?.getAttribute("style") ?? null
	);
}

describe("LoaderCard skins", () => {
	beforeEach(() => {
		storeCosmetics.reset();
	});

	afterEach(() => {
		resetContentCache();
	});

	it("renders the base face with no equipped skin", () => {
		render(LoaderCard, { props: { face: { ...FACE } } });
		const sprite = document.querySelector(".tinted-sprite");
		expect(sprite?.getAttribute("style")).toContain("/assets/cards/7.png");
		expect(screen.queryByTestId("loader-card-face-probe")).toBeNull();
	});

	it("renders the equipped face skin", () => {
		storeCosmetics.slots = {
			card_face: "uni:card_face_midnight",
			card_back: null,
			playmat: null,
			background: null
		};
		render(LoaderCard, { props: { face: { ...FACE } } });
		expect(screen.getByTestId("loader-card-face-probe").getAttribute("src")).toBe(
			"/assets/cards/skins/midnight/7.png"
		);
		expect(document.querySelector(".tinted-sprite")?.getAttribute("style")).toContain(
			"/assets/cards/skins/midnight/7.png"
		);
	});

	it("falls back to the base face when the skin file fails", async () => {
		storeCosmetics.slots = {
			card_face: "uni:card_face_midnight",
			card_back: null,
			playmat: null,
			background: null
		};
		render(LoaderCard, { props: { face: { ...FACE } } });

		await fireEvent.error(screen.getByTestId("loader-card-face-probe"));
		await tick();

		expect(screen.queryByTestId("loader-card-face-probe")).toBeNull();
		expect(document.querySelector(".tinted-sprite")?.getAttribute("style")).toContain(
			"/assets/cards/7.png"
		);
	});

	it("renders the skin's own border face when it defines one", () => {
		const id = installSkin({ border: "cards/skins/test/border_alt.png" });
		equipFace(id);

		render(LoaderCard, { props: { face: { ...FACE } } });

		expect(screen.getByTestId("loader-card-border-probe").getAttribute("src")).toBe(
			"/assets/cards/skins/test/border_alt.png"
		);
		expect(borderSpriteStyle()).toContain("/assets/cards/skins/test/border_alt.png");
	});

	it("renders the skin folder border when it maps no border face", () => {
		equipFace("uni:card_face_midnight");

		render(LoaderCard, { props: { face: { ...FACE } } });

		expect(screen.getByTestId("loader-card-border-probe").getAttribute("src")).toBe(
			"/assets/cards/skins/midnight/border.png"
		);
		expect(borderSpriteStyle()).toContain("/assets/cards/skins/midnight/border.png");
	});

	it("renders the base border with no equipped skin", () => {
		render(LoaderCard, { props: { face: { ...FACE } } });

		expect(screen.queryByTestId("loader-card-border-probe")).toBeNull();
		expect(borderSpriteStyle()).toContain("/assets/cards/border.png");
	});

	it("falls back to the base border when the skin border file fails", async () => {
		equipFace("uni:card_face_midnight");
		render(LoaderCard, { props: { face: { ...FACE } } });

		await fireEvent.error(screen.getByTestId("loader-card-border-probe"));
		await tick();

		expect(screen.queryByTestId("loader-card-border-probe")).toBeNull();
		expect(borderSpriteStyle()).toContain("/assets/cards/border.png");
	});

	it("draws a jolly border from the skin without tinting it", () => {
		equipFace("uni:card_face_midnight");

		render(LoaderCard, { props: { face: { type: "white", value: "jolly" } } });

		const border = screen.getByTestId("loader-card-border");
		expect(border.tagName).toBe("IMG");
		expect(border.getAttribute("src")).toBe("/assets/cards/skins/midnight/border.png");
	});

	it("renders the equipped back skin", () => {
		storeCosmetics.slots = {
			card_face: null,
			card_back: "uni:card_back_stars",
			playmat: null,
			background: null
		};
		render(LoaderCard, { props: { face: { ...FACE } } });
		expect(screen.getByTestId("loader-card-back").getAttribute("src")).toBe(
			"/assets/cards/backs/stars.png"
		);
	});

	it("falls back to the base back when the skin file fails", async () => {
		storeCosmetics.slots = {
			card_face: null,
			card_back: "uni:card_back_stars",
			playmat: null,
			background: null
		};
		render(LoaderCard, { props: { face: { ...FACE } } });

		await fireEvent.error(screen.getByTestId("loader-card-back"));
		await tick();

		expect(screen.getByTestId("loader-card-back").getAttribute("src")).toBe(
			"/assets/cards/back.png"
		);
	});
});
