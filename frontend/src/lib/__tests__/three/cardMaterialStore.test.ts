import { describe, it, expect, afterEach } from "vitest";
import { Texture } from "three";
import {
	cardMaterialParts,
	cardMaterialRefCount,
	getCardMaterial,
	releaseCardMaterial,
	resetCardMaterialStore
} from "$components/game/three/cardMaterialStore.svelte";

afterEach(() => resetCardMaterialStore());

describe("cardMaterialStore: one variant per render state", () => {
	it("returns the same material for the same key", () => {
		const page = new Texture();
		const parts = cardMaterialParts.face(page, false, true);
		const first = getCardMaterial("face", parts, {
			map: page,
			transparent: false,
			depthTest: true,
			patch: () => {}
		});
		const second = getCardMaterial("face", parts, {
			map: page,
			transparent: false,
			depthTest: true,
			patch: () => {}
		});
		expect(second).toBe(first);
	});

	it("returns another material when one bit of the key differs", () => {
		const page = new Texture();
		const opaque = getCardMaterial("face", cardMaterialParts.face(page, false, true), {
			map: page,
			transparent: false,
			depthTest: true,
			patch: () => {}
		});
		const transparent = getCardMaterial("face", cardMaterialParts.face(page, true, true), {
			map: page,
			transparent: true,
			depthTest: true,
			patch: () => {}
		});
		const otherPage = new Texture();
		const otherTexture = getCardMaterial("face", cardMaterialParts.face(otherPage, false, true), {
			map: otherPage,
			transparent: false,
			depthTest: true,
			patch: () => {}
		});
		expect(transparent).not.toBe(opaque);
		expect(otherTexture).not.toBe(opaque);
		expect(otherTexture).not.toBe(transparent);
	});

	it("decrements the lease on release", () => {
		const texture = new Texture();
		const parts = cardMaterialParts.art(texture, false, true);
		getCardMaterial("art", parts, { map: texture });
		getCardMaterial("art", parts, { map: texture });
		expect(cardMaterialRefCount("art", parts)).toBe(2);
		releaseCardMaterial("art", parts);
		expect(cardMaterialRefCount("art", parts)).toBe(1);
		releaseCardMaterial("art", parts);
		expect(cardMaterialRefCount("art", parts)).toBe(0);
	});

	it("disposes every variant once and empties the store on reset", () => {
		const silhouette = new Texture();
		const rim = getCardMaterial("rim", cardMaterialParts.rim(silhouette), {
			map: silhouette,
			transparent: true,
			depthWrite: false
		});
		const sprite = getCardMaterial("sprite", cardMaterialParts.sprite(new Texture(), true, true), {
			map: new Texture(),
			transparent: true
		});
		let rimDisposals = 0;
		let spriteDisposals = 0;
		rim.addEventListener("dispose", () => (rimDisposals += 1));
		sprite.addEventListener("dispose", () => (spriteDisposals += 1));

		resetCardMaterialStore();

		expect(rimDisposals).toBe(1);
		expect(spriteDisposals).toBe(1);
		expect(cardMaterialRefCount("rim", cardMaterialParts.rim(silhouette))).toBe(0);
		expect(
			getCardMaterial("rim", cardMaterialParts.rim(silhouette), {
				map: silhouette,
				transparent: true,
				depthWrite: false
			})
		).not.toBe(rim);
	});

	it("keys the shadow and rim variants by their silhouette texture", () => {
		const first = new Texture();
		const second = new Texture();
		const shadowSpec = (map: Texture) => ({ map, transparent: true, depthWrite: false });

		const shadowFirst = getCardMaterial(
			"shadow",
			cardMaterialParts.shadow(true, first),
			shadowSpec(first)
		);
		const shadowSecond = getCardMaterial(
			"shadow",
			cardMaterialParts.shadow(true, second),
			shadowSpec(second)
		);
		expect(shadowSecond).not.toBe(shadowFirst);

		const rimFirst = getCardMaterial("rim", cardMaterialParts.rim(first), shadowSpec(first));
		const rimSecond = getCardMaterial("rim", cardMaterialParts.rim(second), shadowSpec(second));
		expect(rimSecond).not.toBe(rimFirst);
	});

	it("throws in dev when a cache hit is asked for a different spec", () => {
		const texture = new Texture();
		const parts = cardMaterialParts.art(texture, false, true);
		getCardMaterial("art", parts, { map: texture, alphaTest: 0.5, depthWrite: true });

		expect(() =>
			getCardMaterial("art", parts, { map: texture, alphaTest: 0.25, depthWrite: true })
		).toThrow(/art/);
	});

	it("throws in dev on a double release", () => {
		const texture = new Texture();
		const parts = cardMaterialParts.sprite(texture, false, true);
		getCardMaterial("sprite", parts, { map: texture });
		releaseCardMaterial("sprite", parts);

		expect(() => releaseCardMaterial("sprite", parts)).toThrow(/sprite/);
	});

	it("sets the fixed fields of every variant", () => {
		const material = getCardMaterial(
			"layer",
			cardMaterialParts.layer("value", new Texture(), false, 0.5, true, true),
			{
				alphaTest: 0.5
			}
		);
		expect(material.vertexColors).toBe(true);
		expect(material.toneMapped).toBe(false);
		expect(material.color.getHex()).toBe(0xffffff);
		expect(material.opacity).toBe(1);
		expect(material.alphaTest).toBe(0.5);
	});
});
