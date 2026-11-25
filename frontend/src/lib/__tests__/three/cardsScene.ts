// The board fixture the release and shader-lease tests mount: a real
// `CardRegistry` feeding `AllCards3D`, so every card builds its real meshes.
import { render } from "@testing-library/svelte";
import { flushSync, tick } from "svelte";
import { type Mesh, Scene, type Texture } from "three";
import CardsSceneRoot from "./CardsSceneRoot.svelte";
import { runTasks } from "./realThree";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { createDefaultFlightPose } from "$components/game/animation/renderContext";

export const EMOJI_FACE = { kind: "emoji", label: "★" } as const;

export interface CardFaceFixture {
	kind: string;
	label: string;
}

function metaFor(face?: CardFaceFixture) {
	return {
		type: "blue",
		value: "4",
		members: {},
		properties: {},
		...(face ? { face } : {})
	};
}

export async function settle(): Promise<void> {
	for (let i = 0; i < 6; i++) {
		await tick();
		flushSync();
	}
}

export async function mountCardsWithFaces(
	count: number,
	face?: CardFaceFixture
): Promise<{ scene: Scene; registry: CardRegistry; poses: ReturnType<typeof posesFor> }> {
	const scene = new Scene();
	scene.matrixAutoUpdate = false;
	const registry = new CardRegistry();
	const poses = posesFor(count);
	for (const [index, pose] of poses.entries()) {
		registry.ensureEntry(String(index + 1), pose, metaFor(face));
		registry.setDecoration(String(index + 1), { opacity: 1 });
	}
	render(CardsSceneRoot, {
		context: new Map<unknown, unknown>([[CARD_REGISTRY_KEY, registry]]),
		props: { scene }
	});
	await settle();
	runTasks();
	return { scene, registry, poses };
}

function posesFor(count: number) {
	return Array.from({ length: count }, (_, index) =>
		createDefaultFlightPose({ x: 0.02 * index, z: 0.02 * index })
	);
}

export function drawn(scene: Scene): Mesh[] {
	const meshes: Mesh[] = [];
	scene.traverse((object) => {
		if ("isMesh" in object) meshes.push(object as Mesh);
	});
	return meshes;
}

/** The meshes drawn through one texture, for a site the material map names. */
export function meshesWithMap(scene: Scene, map: Texture | null): Mesh[] {
	return drawn(scene).filter((mesh) => (mesh.material as { map?: Texture | null }).map === map);
}
