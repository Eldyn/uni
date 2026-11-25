import type { Object3D } from "three";

/** Stops three from recomposing `object`'s matrix every frame and rebuilds it
 *  once from its current position, rotation and scale. The next render also
 *  recomputes its world matrix and its descendants'. Call it again after any
 *  write to those three values. */
export function freezeMatrix(object: Object3D): void {
	object.matrixAutoUpdate = false;
	object.updateMatrix();
}
