import { describe, it, expect, vi, afterEach } from "vitest";
import type { Component } from "svelte";
import {
	BufferAttribute,
	Material,
	Mesh,
	MeshBasicMaterial,
	PerspectiveCamera,
	PlaneGeometry,
	Scene,
	Texture,
	Vector3
} from "three";
import RealThree from "./RealThree.svelte";
import CardsSceneRoot from "./CardsSceneRoot.svelte";
import SpriteSceneRoot from "./SpriteSceneRoot.svelte";
import { setRealName, registerTask, clearTasks, runTasks } from "./realThree";

vi.mock("@threlte/core", () => {
	const cache = new Map<string | symbol, Component>();
	return {
		T: new Proxy(
			{},
			{
				get: (_target, name) => {
					let wrapped = cache.get(name);
					if (!wrapped) {
						wrapped = ((anchor: unknown, props: unknown) => {
							setRealName(String(name));
							return (RealThree as unknown as (a: unknown, p: unknown) => unknown)(anchor, props);
						}) as unknown as Component;
						cache.set(name, wrapped);
					}
					return wrapped;
				}
			}
		),
		useTask: (task: (delta: number) => void) => registerTask(task)
	};
});

vi.mock("$components/game/three/textures", () => {
	// `loadSilhouette` caches by URL, so every card shares one silhouette
	// texture. Two calls must not hand back two textures.
	const silhouettes = new Map<string, Texture>();
	return {
		loadTexture: vi.fn(() => Promise.resolve(new Texture())),
		loadSilhouette: vi.fn((url: string) => {
			let texture = silhouettes.get(url);
			if (texture === undefined) {
				texture = new Texture();
				silhouettes.set(url, texture);
			}
			return Promise.resolve(texture);
		})
	};
});

import { render, cleanup } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose, type FlightPose } from "$components/game/animation/renderContext";
import { assetTextures } from "$components/game/three/assetTextures";
import { storeAnimation } from "$stores/animation.svelte";
import { cardMaterialLeaseCount } from "$components/game/three/cardMaterialStore.svelte";

const IDENTICAL_CARDS = 40;
const FRAMES = 5;

async function settle(): Promise<void> {
	for (let i = 0; i < 6; i++) {
		await tick();
		flushSync();
	}
}

async function mountIdenticalCards() {
	const { scene } = await mountBoard();
	return scene;
}

const EMOJI_FACE = { kind: "emoji", label: "★" } as const;

async function mountBoard(count = IDENTICAL_CARDS, cardFace?: { kind: string; label: string }) {
	const scene = new Scene();
	scene.matrixAutoUpdate = false;
	const registry = new CardRegistry();
	const poses: FlightPose[] = [];
	for (let i = 0; i < count; i++) {
		const meta = {
			type: "blue",
			value: "4",
			members: {},
			properties: {},
			...(cardFace ? { face: cardFace } : {})
		};
		poses.push(
			registry.ensureEntry(
				String(i + 1),
				createDefaultFlightPose({ x: 0.02 * i, z: 0.02 * i }),
				meta
			)
		);
		registry.setDecoration(String(i + 1), {
			opacity: 1,
			highlight: { color: "#ffe27a" }
		});
	}
	render(CardsSceneRoot, {
		context: new Map<unknown, unknown>([[CARD_REGISTRY_KEY, registry]]),
		props: { scene }
	});
	await settle();
	runTasks();
	return { scene, poses, registry };
}

function drawn(scene: Scene): Mesh[] {
	const meshes: Mesh[] = [];
	scene.traverse((object) => {
		if ("isMesh" in object) meshes.push(object as Mesh);
	});
	return meshes;
}

/** The meshes that carry the atlas face shader: a card's face plane. */
function faceMeshes(scene: Scene): Mesh[] {
	return drawn(scene).filter((mesh) => mesh.geometry.getAttribute("aUvRectFront") !== undefined);
}

function rectOf(geometry: Mesh["geometry"], name: string): number[] {
	const attribute = geometry.getAttribute(name);
	return [attribute.getX(0), attribute.getY(0), attribute.getZ(0), attribute.getW(0)];
}

interface DrawItem {
	mesh: Mesh;
	material: Material;
	/** The render group's order, which the renderer stamps on the list item. A
	 *  scene without render groups has one group at 0. */
	groupOrder: number;
	/** View-space depth: what three's two comparators sort on. */
	z: number;
}

/** A camera off the card plane's normal, so the fixture's z spread reaches the
 *  projected depth the transparent list sorts by. */
function boardCamera(): PerspectiveCamera {
	const camera = new PerspectiveCamera(50, 1, 0.1, 100);
	camera.position.set(0.6, 1.4, 0.9);
	camera.lookAt(0, 0, 0);
	return camera;
}

/** three's own two lists: opaque sorted by groupOrder, renderOrder, material
 *  id, view z and object id, then transparent by groupOrder, renderOrder, z
 *  descending and object id. */
function drawOrder(scene: Scene, camera: PerspectiveCamera): DrawItem[] {
	scene.updateMatrixWorld(true);
	camera.updateMatrixWorld();
	camera.matrixWorldInverse.copy(camera.matrixWorld).invert();
	const viewPoint = new Vector3();
	const items: DrawItem[] = drawn(scene).map((mesh) => {
		viewPoint.setFromMatrixPosition(mesh.matrixWorld).applyMatrix4(camera.matrixWorldInverse);
		return {
			mesh,
			material: mesh.material as Material,
			groupOrder: 0,
			z: viewPoint.z
		};
	});
	const opaque = items.filter((item) => !item.material.transparent);
	const transparent = items.filter((item) => item.material.transparent);
	opaque.sort(
		(a, b) =>
			a.groupOrder - b.groupOrder ||
			a.mesh.renderOrder - b.mesh.renderOrder ||
			a.material.id - b.material.id ||
			a.z - b.z ||
			a.mesh.id - b.mesh.id
	);
	transparent.sort(
		(a, b) =>
			a.groupOrder - b.groupOrder ||
			a.mesh.renderOrder - b.mesh.renderOrder ||
			b.z - a.z ||
			a.mesh.id - b.mesh.id
	);
	return [...opaque, ...transparent];
}

/** How many times the bound material changes across one frame's draw list. */
function idTransitionsPerFrame(scene: Scene): number {
	const order = drawOrder(scene, boardCamera());
	let transitions = 0;
	for (let index = 1; index < order.length; index += 1) {
		if (order[index].material.id !== order[index - 1].material.id) transitions += 1;
	}
	return transitions;
}

describe("card material churn", () => {
	afterEach(() => {
		cleanup();
		clearTasks();
	});

	it("draws the fixture with at most four materials and six id transitions per frame", async () => {
		const scene = await mountIdenticalCards();
		const materials = new Set(drawn(scene).map((mesh) => mesh.material));
		const transitions = idTransitionsPerFrame(scene);
		console.info(
			`CHURN cards=${IDENTICAL_CARDS} meshes=${drawn(scene).length} materials=${materials.size} idTransitionsPerFrame=${transitions}`
		);
		expect(materials.size).toBeLessThanOrEqual(4);
		expect(transitions).toBeLessThanOrEqual(6);
	});

	it("orders the transparent list by the projected depth, not the world z", async () => {
		const camera = boardCamera();
		const scene = new Scene();
		const material = new MeshBasicMaterial({ transparent: true });
		const far = new Mesh(new PlaneGeometry(), material);
		far.position.x = -0.6;
		const near = new Mesh(new PlaneGeometry(), material);
		near.position.x = 0.6;
		scene.add(far, near);

		const order = drawOrder(scene, camera).filter((item) => item.material.transparent);
		expect(order.map((item) => item.mesh)).toEqual([near, far]);
	});

	it("gives the fixture cards a depth spread the transparent list sorts on", async () => {
		const scene = await mountIdenticalCards();
		const transparent = drawOrder(scene, boardCamera()).filter((item) => item.material.transparent);
		const depths = transparent.map((item) => item.z);
		expect(new Set(depths).size).toBeGreaterThan(1);
		for (let index = 1; index < transparent.length; index += 1) {
			const previous = transparent[index - 1];
			const current = transparent[index];
			if (previous.mesh.renderOrder !== current.mesh.renderOrder) continue;
			expect(previous.z).toBeGreaterThanOrEqual(current.z - 1e-9);
		}
	});

	it("counts one id transition per material change in the draw order", async () => {
		const shared = new MeshBasicMaterial();
		const sharedScene = new Scene();
		for (let i = 0; i < 4; i += 1) {
			const mesh = new Mesh(new PlaneGeometry(), shared);
			mesh.position.x = i;
			sharedScene.add(mesh);
		}
		expect(idTransitionsPerFrame(sharedScene)).toBe(0);

		const ownMaterials = new Scene();
		for (let i = 0; i < 4; i += 1) {
			const mesh = new Mesh(new PlaneGeometry(), new MeshBasicMaterial());
			mesh.position.x = i;
			ownMaterials.add(mesh);
		}
		expect(idTransitionsPerFrame(ownMaterials)).toBe(3);
	});

	it("keeps per-card rect, colour and glint buffers while the material stays shared", async () => {
		const { scene, registry } = await mountBoard(2);
		const faces = faceMeshes(scene);
		expect(faces.length).toBe(2);
		storeAnimation.enabled = true;
		registry.setDecoration("1", { tableBound: true, dimmed: true, glint: true });
		await settle();
		runTasks(0.5);
		await settle();

		const [dimmed, plain] = faces;
		expect(dimmed.material).toBe(plain.material);
		const colour = (mesh: Mesh) => mesh.geometry.getAttribute("color");
		expect(colour(dimmed)).not.toBe(colour(plain));
		expect(colour(dimmed).getX(0)).toBeLessThan(colour(plain).getX(0));
		expect(dimmed.geometry.getAttribute("aGlint").getX(0)).toBe(1);
		expect(plain.geometry.getAttribute("aGlint").getX(0)).toBe(0);
		const rect = (mesh: Mesh) => mesh.geometry.getAttribute("aUvRectFront");
		expect(rect(dimmed)).not.toBe(rect(plain));
		expect(rectOf(dimmed.geometry, "aUvRectFront")).toEqual(rectOf(plain.geometry, "aUvRectFront"));
	});

	it("keeps the face rect attributes current when the card turns", async () => {
		const { scene, poses } = await mountBoard();
		const geometry = faceMeshes(scene)[0].geometry;
		const frontBefore = rectOf(geometry, "aUvRectFront");
		const backBefore = rectOf(geometry, "aUvRectBack");
		expect(frontBefore).not.toEqual(backBefore);
		poses[0].turned = true;
		await settle();
		expect(rectOf(geometry, "aUvRectFront")).toEqual(backBefore);
		expect(rectOf(geometry, "aUvRectBack")).toEqual(frontBefore);
	});

	it("shares one face material across identical cards", async () => {
		const scene = await mountIdenticalCards();
		const faces = faceMeshes(scene);
		expect(faces.length).toBe(IDENTICAL_CARDS);
		expect(new Set(faces.map((mesh) => mesh.material)).size).toBe(1);
	});

	it("shares one shadow material and one rim material across identical cards", async () => {
		const scene = await mountIdenticalCards();
		const materials = new Set(drawn(scene).map((mesh) => mesh.material));
		console.info(
			`MATERIALS cards=${IDENTICAL_CARDS} meshes=${drawn(scene).length} count=${materials.size}`
		);
		expect(materials.size).toBe(3);
	});

	it("shares one art material between two cards with the same art", async () => {
		const glyph = assetTextures.getGlyph(EMOJI_FACE.label);
		const scene = await mountBoard(2, EMOJI_FACE);
		const artMeshes = drawn(scene.scene).filter((mesh) => mesh.material.map === glyph);
		expect(artMeshes.length).toBe(2);
		expect(new Set(artMeshes.map((mesh) => mesh.material)).size).toBe(1);
	});

	it("shares one layer material per slot across two cards and another material per slot", async () => {
		const { scene } = await mountBoard(2, EMOJI_FACE);
		const layers = drawn(scene).filter((mesh) => mesh.geometry.userData.cardBaseUv !== undefined);
		expect(layers.length).toBe(6);

		const materials = layers.map((mesh) => mesh.material);
		for (let slot = 0; slot < 3; slot += 1) {
			expect(materials[slot + 3]).toBe(materials[slot]);
		}
		expect(new Set(materials).size).toBe(3);
		expect(new Set(layers.map((mesh) => mesh.position.z)).size).toBe(3);
	});

	it("shares one sprite material per texture and keeps each plane's tint in its own buffer", async () => {
		const scene = new Scene();
		const texture = new Texture();
		render(SpriteSceneRoot, { props: { scene, texture } });
		await settle();

		const planes = drawn(scene);
		expect(planes.length).toBe(2);
		expect(planes[0].material).toBe(planes[1].material);

		const colour = (mesh: Mesh) => mesh.geometry.getAttribute("color");
		expect(colour(planes[0])).not.toBe(colour(planes[1]));
		expect(colour(planes[0]).getW(0)).toBeCloseTo(0.5);
		expect(colour(planes[1]).getW(0)).toBeCloseTo(0.25);
		expect(colour(planes[0]).getX(0)).not.toBeCloseTo(colour(planes[1]).getX(0));
	});

	it("writes no geometry attribute while an unchanged card draws", async () => {
		const write = vi.spyOn(BufferAttribute.prototype, "needsUpdate", "set");
		try {
			await mountIdenticalCards();
			expect(write.mock.calls.length).toBeGreaterThan(0);
			write.mockClear();
			for (let frame = 0; frame < FRAMES; frame++) {
				runTasks();
				await settle();
			}
			expect(write.mock.calls.length).toBe(0);
		} finally {
			write.mockRestore();
		}
	});

	it("leaves no live lease behind when the cards unmount", async () => {
		await mountBoard(4, EMOJI_FACE);
		expect(cardMaterialLeaseCount()).toBeGreaterThan(0);
		cleanup();
		await settle();
		expect(cardMaterialLeaseCount()).toBe(0);
	});
});
