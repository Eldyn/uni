import { describe, it, expect, vi, afterEach } from "vitest";
import MockThrelte from "./MockThrelte.svelte";
import MockThrelteCamera from "./MockThrelteCamera.svelte";
import MockAllCards3D from "./MockAllCards3D.svelte";

vi.mock("@threlte/core", () => ({
	T: new Proxy(
		{},
		{
			get: (_, key) => (key === "PerspectiveCamera" ? MockThrelteCamera : MockThrelte)
		}
	),
	useTask: vi.fn(),
	useThrelte: () => ({ scene: {}, camera: { current: {} }, invalidate: vi.fn() })
}));

vi.mock("@threlte/extras", () => ({
	HTML: MockThrelte,
	interactivity: vi.fn(),
	useInteractivity: () => ({ raycaster: { camera: null } })
}));

vi.mock("$components/game/three/cardFaceAtlas", () => ({
	preloadCardArt: vi.fn(() => new Promise(() => {}))
}));

vi.mock("$components/game/three/AllCards3D.svelte", () => ({
	default: MockAllCards3D
}));

import { flushSync } from "svelte";
import { render, cleanup, screen } from "@testing-library/svelte";
import Scene3D from "$components/game/three/Scene3D.svelte";
import { computeSceneGeometry } from "$components/game/layout/sceneGeometry";
import {
	addCameraOffsets,
	cameraPunchOffset,
	cameraZoomOffset,
	offsetCameraPosition,
	ZERO_CAMERA_OFFSET
} from "$components/game/layout/cameraRig";
import { CardBus, CARD_BUS_KEY } from "$components/game/card-bus.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";
import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";

function renderedCameraPosition(): [number, number, number] {
	return JSON.parse(screen.getByTestId("scene-camera").dataset.position!);
}

describe("Scene3D camera composition", () => {
	afterEach(() => {
		storeCameraImpulse.clear();
		cleanup();
		vi.restoreAllMocks();
	});

	it("composes the impulse offset and the zoom dolly onto the base rig", () => {
		const viewport = { width: 1200, height: 800, aspect: 1.5, orientation: "landscape" as const };
		const geometry = computeSceneGeometry(viewport, 0);
		render(Scene3D, {
			props: {
				mappedOpponents: [],
				viewport,
				geometry,
				colorFor: () => "#ff0000",
				selectedId: null,
				onSelectionChange: vi.fn(),
				onPlay: vi.fn()
			},
			context: new Map<unknown, unknown>([
				[CARD_BUS_KEY, new CardBus()],
				[CARD_REGISTRY_KEY, new CardRegistry()]
			])
		});
		flushSync();
		expect(renderedCameraPosition()).toEqual(geometry.rig.position);

		// A live punch plus a zoom-in: the offset moves the camera, the zoom
		// dollies it toward the look-at point on top of that.
		const punch = cameraPunchOffset(0.5);
		storeCameraImpulse.offset = punch;
		storeCameraImpulse.zoom = 1.25;
		flushSync();
		const expected = offsetCameraPosition(
			geometry.rig,
			addCameraOffsets(punch, cameraZoomOffset(geometry.rig, 1.25))
		);
		expect(expected).not.toEqual(geometry.rig.position);
		const [x, y, z] = renderedCameraPosition();
		expect(x).toBeCloseTo(expected[0], 5);
		expect(y).toBeCloseTo(expected[1], 5);
		expect(z).toBeCloseTo(expected[2], 5);

		// Back at rest the camera returns to the base rig exactly.
		storeCameraImpulse.offset = ZERO_CAMERA_OFFSET;
		storeCameraImpulse.zoom = 1;
		flushSync();
		expect(renderedCameraPosition()).toEqual(geometry.rig.position);
	});
});
