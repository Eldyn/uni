import { afterEach, describe, expect, it, vi } from "vitest";
import MockThrelte from "../components/MockThrelte.svelte";

vi.mock("@threlte/core", () => ({
	T: new Proxy({}, { get: () => MockThrelte }),
	useTask: vi.fn()
}));

vi.mock("$components/game/three/textures", () => ({
	loadSilhouette: vi.fn().mockResolvedValue(null)
}));

vi.mock("$components/game/three/cardFaceAtlas", async (importOriginal) => {
	const actual = await importOriginal<typeof import("$components/game/three/cardFaceAtlas")>();
	return { ...actual, cardFaceKeyFor: vi.fn(actual.cardFaceKeyFor) };
});

import { cleanup, render } from "@testing-library/svelte";
import CardMesh3D from "$components/game/three/CardMesh3D.svelte";
import { cardFaceKeyFor } from "$components/game/three/cardFaceAtlas";
import { storeCosmetics } from "$stores/cosmetics.svelte";
import type { Card } from "$stores/game.svelte";
import {
	COSMETIC_VIEW_KEY,
	overrideCosmeticView,
	storeCosmeticView
} from "$lib/cosmetics/cosmeticView.svelte";

const CARD = { id: 1, type: "red", value: "7" } as Card;

describe("CardMesh3D cosmetic view", () => {
	afterEach(() => {
		cleanup();
		vi.mocked(cardFaceKeyFor).mockClear();
		storeCosmetics.reset();
	});

	it("keys the atlas on the provided view's skins, not the equipped ones", () => {
		storeCosmetics.slots = {
			card_face: "uni:card_face_midnight",
			card_back: null,
			playmat: null,
			background: null
		};
		const view = overrideCosmeticView(storeCosmeticView, () => ({
			card_face: null,
			card_back: "uni:card_back_stars"
		}));
		render(CardMesh3D, {
			props: { card: CARD },
			context: new Map([[COSMETIC_VIEW_KEY, view]])
		});

		const skinPairs = vi
			.mocked(cardFaceKeyFor)
			.mock.calls.map(([, , , face, back]) => [face, back]);
		expect(skinPairs.length).toBeGreaterThan(0);
		for (const pair of skinPairs) expect(pair).toEqual([null, "uni:card_back_stars"]);
	});
});
