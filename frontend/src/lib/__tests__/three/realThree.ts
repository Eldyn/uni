// A stand-in for threlte's `T` that builds REAL three objects, so a test can
// run three's own matrix pass over the tree a component mounts.
import { type BufferGeometry, Matrix4, Object3D } from "three";
import { vi } from "vitest";

export const PARENT_KEY = Symbol("real-three-parent");

const creationAttributes = new WeakMap<BufferGeometry, string[]>();

/** Every three object the stand-in built, in mount order. */
export const createdObjects: Object3D[] = [];

export function clearCreatedObjects(): void {
	createdObjects.length = 0;
}

/** Remembers the attribute names a geometry carried as its component finished
 *  creating it, before any effect or frame could add the rest. */
export function rememberGeometryCreation(geometry: BufferGeometry): void {
	creationAttributes.set(geometry, Object.keys(geometry.attributes));
}

/** The attributes `geometry` carried at creation, or undefined when it was not
 *  built through this stand-in. */
export function attributesAtCreation(geometry: BufferGeometry): string[] | undefined {
	return creationAttributes.get(geometry);
}

let mountingName = "Group";

export function setRealName(name: string): void {
	mountingName = name;
}

export function realName(): string {
	return mountingName;
}

export interface MatrixWork {
	/** `updateMatrix` calls: compose of a local matrix from position/rotation/scale. */
	composes: number;
	/** `multiplyMatrices` calls: parent-times-local world matrix recomputes. */
	worldRecomputes: number;
}

/** Runs `frames` render-time matrix passes over `scene` and returns the
 *  per-frame average of the work three did, the way `WebGLRenderer.render`
 *  does it (`scene.updateMatrixWorld()` once per frame). */
export function measureMatrixWork(scene: Object3D, frames: number): MatrixWork {
	const compose = vi.spyOn(Object3D.prototype, "updateMatrix");
	const world = vi.spyOn(Matrix4.prototype, "multiplyMatrices");
	try {
		for (let frame = 0; frame < frames; frame++) scene.updateMatrixWorld();
		return {
			composes: compose.mock.calls.length / frames,
			worldRecomputes: world.mock.calls.length / frames
		};
	} finally {
		compose.mockRestore();
		world.mockRestore();
	}
}

export function countObjects(root: Object3D): number {
	let count = 0;
	root.traverse(() => {
		count += 1;
	});
	return count;
}

const tasks: Array<(delta: number) => void> = [];

export function registerTask(task: (delta: number) => void): void {
	tasks.push(task);
}

export function clearTasks(): void {
	tasks.length = 0;
}

/** One animation frame: every component's `useTask` callback, in mount order. */
export function runTasks(delta = 1 / 60): void {
	for (const task of [...tasks]) task(delta);
}

/** How many objects under `root` hold a world matrix that differs from the one
 *  three computes with every matrix forced to rebuild from position, rotation
 *  and scale. Leaves the tree unfrozen, so call it last. */
export function staleMatrixCount(root: Object3D): number {
	const kept = new Map<Object3D, number[]>();
	root.traverse((object) => kept.set(object, [...object.matrixWorld.elements]));
	root.traverse((object) => {
		object.matrixAutoUpdate = true;
	});
	root.updateMatrixWorld(true);
	let stale = 0;
	for (const [object, elements] of kept) {
		const forced = object.matrixWorld.elements;
		if (elements.some((value, index) => Math.abs(value - forced[index]) > 1e-9)) stale += 1;
	}
	return stale;
}

/** Freezes every object under `root` again, the way a card mesh does after its
 *  own change: one compose from the current position, rotation and scale, then
 *  no work until something writes it. */
export function freezeTree(root: Object3D): void {
	root.traverse((object) => {
		object.matrixAutoUpdate = false;
		object.updateMatrix();
	});
}
