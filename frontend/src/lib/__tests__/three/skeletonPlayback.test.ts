import { describe, expect, it } from "vitest";
import {
	AnimationClip,
	AnimationMixer,
	Bone,
	BoxGeometry,
	Group,
	MeshStandardMaterial,
	QuaternionKeyframeTrack,
	Skeleton,
	SkinnedMesh
} from "three";
import { clone as cloneSkeleton } from "three/examples/jsm/utils/SkeletonUtils.js";
import { ModelClipController } from "$components/game/three/modelClipController";
import { parseModelPlayback } from "$components/game/three/modelPlayback";

function skinned(): { root: Group; bone: Bone; clip: AnimationClip } {
	const root = new Group();
	const bone = new Bone();
	bone.name = "bone";
	const mesh = new SkinnedMesh(new BoxGeometry(1, 1, 1), new MeshStandardMaterial());
	mesh.add(bone);
	mesh.bind(new Skeleton([bone]));
	root.add(mesh);
	const clip = new AnimationClip("wave", 1, [
		new QuaternionKeyframeTrack(
			"bone.quaternion",
			[0, 1],
			[0, 0, 0, 1, 0, 0, Math.sin(Math.PI / 4), Math.cos(Math.PI / 4)]
		)
	]);
	return { root, bone, clip };
}

describe("skinned clip playback", () => {
	it("clones a skeleton and animates the clone's bone independently", () => {
		const { root, bone, clip } = skinned();
		const clone = cloneSkeleton(root);
		const clonedBone = clone.getObjectByName("bone");
		if (clonedBone === undefined) throw new Error("cloned bone missing");
		const mixer = new AnimationMixer(clone);
		const controller = new ModelClipController(mixer, [clip]);
		expect(controller.play("wave", parseModelPlayback(undefined, undefined, undefined))).toBe(true);
		const before = clonedBone.quaternion.clone();
		controller.update(0.5);
		expect(clonedBone.quaternion.equals(before)).toBe(false);
		expect(bone.quaternion.equals(before)).toBe(true);
	});
});
