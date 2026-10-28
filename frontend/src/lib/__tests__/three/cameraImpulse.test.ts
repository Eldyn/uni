import { describe, it, expect } from "vitest";
import {
	CAMERA_IMPULSE_DEFAULTS,
	CAMERA_IMPULSE_LIMITS,
	parseCameraImpulse,
	shakeOffset,
	punchOffset,
	zoomFactorAt,
	type CameraPunch,
	type CameraPunchAxis,
	type CameraShake,
	type CameraZoom
} from "$components/game/three/camera/cameraImpulse";

const SHAKE: CameraShake = { kind: "shake", intensity: 1, duration: 0.5, hz: 18 };
const ZOOM: CameraZoom = { kind: "zoom", factor: 1.5, duration: 0.5 };

/** The parser returns the union; these narrow it to the kind under test. */
function parseShake(raw: unknown): CameraShake {
	const parsed = parseCameraImpulse("shake", raw);
	if (!parsed || parsed.kind !== "shake") throw new Error("expected a shake impulse");
	return parsed;
}

function parseZoom(raw: unknown): CameraZoom {
	const parsed = parseCameraImpulse("zoom", raw);
	if (!parsed || parsed.kind !== "zoom") throw new Error("expected a zoom impulse");
	return parsed;
}

function parsePunch(raw: unknown): CameraPunch {
	const parsed = parseCameraImpulse("punch", raw);
	if (!parsed || parsed.kind !== "punch") throw new Error("expected a punch impulse");
	return parsed;
}

function punchOn(axis: CameraPunchAxis): CameraPunch {
	return { kind: "punch", axis, strength: 1, duration: 0.3 };
}

/** The offset must be at rest; `-0` and `0` are the same rest, so compare magnitude. */
function expectAtRest(offset: { x: number; y: number; z: number }): void {
	expect(offset.x).toBeCloseTo(0, 10);
	expect(offset.y).toBeCloseTo(0, 10);
	expect(offset.z).toBeCloseTo(0, 10);
}

describe("parseCameraImpulse", () => {
	it("fills every field with the defaults for an empty object", () => {
		expect(parseShake({})).toEqual({ kind: "shake", ...CAMERA_IMPULSE_DEFAULTS.shake });
		expect(parseZoom({})).toEqual({ kind: "zoom", ...CAMERA_IMPULSE_DEFAULTS.zoom });
		expect(parsePunch({})).toEqual({ kind: "punch", ...CAMERA_IMPULSE_DEFAULTS.punch });
	});

	it("returns the accepted shape unchanged", () => {
		expect(parseShake({ intensity: 0.6, duration: 0.9, hz: 30 })).toEqual({
			kind: "shake",
			intensity: 0.6,
			duration: 0.9,
			hz: 30
		});
		expect(parseZoom({ factor: 0.8, duration: 1.2 })).toEqual({
			kind: "zoom",
			factor: 0.8,
			duration: 1.2
		});
		expect(parsePunch({ axis: "z", strength: 1.5, duration: 0.2 })).toEqual({
			kind: "punch",
			axis: "z",
			strength: 1.5,
			duration: 0.2
		});
	});

	it("ignores unknown keys", () => {
		expect(parseShake({ intensity: 0.4, wobble: true })).toEqual({
			kind: "shake",
			intensity: 0.4,
			duration: CAMERA_IMPULSE_DEFAULTS.shake.duration,
			hz: CAMERA_IMPULSE_DEFAULTS.shake.hz
		});
	});

	it("accepts the namespaced component name as the kind", () => {
		expect(parseCameraImpulse("camera.shake", {})?.kind).toBe("shake");
		expect(parseCameraImpulse("camera.zoom", {})?.kind).toBe("zoom");
		expect(parseCameraImpulse("camera.punch", {})?.kind).toBe("punch");
	});

	it("returns null for an unknown kind", () => {
		for (const kind of ["wobble", "camera.wobble", "", "SHAKE", null, undefined, 42]) {
			expect(parseCameraImpulse(kind, {})).toBeNull();
		}
	});

	it("returns null for a non-object", () => {
		for (const raw of [null, undefined, 0, 42, "shake", true, [], [{ intensity: 0.5 }]]) {
			expect(parseCameraImpulse("shake", raw)).toBeNull();
		}
	});

	it("clamps the shake intensity into 0..1", () => {
		expect(parseShake({ intensity: -1 }).intensity).toBe(CAMERA_IMPULSE_LIMITS.intensityMin);
		expect(parseShake({ intensity: 7 }).intensity).toBe(CAMERA_IMPULSE_LIMITS.intensityMax);
	});

	it("clamps the shake hz into 1..60", () => {
		expect(parseShake({ hz: 0 }).hz).toBe(CAMERA_IMPULSE_LIMITS.hzMin);
		expect(parseShake({ hz: 500 }).hz).toBe(CAMERA_IMPULSE_LIMITS.hzMax);
	});

	it("clamps the zoom factor into 0.5..2", () => {
		expect(parseZoom({ factor: 0.01 }).factor).toBe(CAMERA_IMPULSE_LIMITS.zoomFactorMin);
		expect(parseZoom({ factor: 12 }).factor).toBe(CAMERA_IMPULSE_LIMITS.zoomFactorMax);
	});

	it("clamps the punch strength into 0..2", () => {
		expect(parsePunch({ axis: "view", strength: -3 }).strength).toBe(
			CAMERA_IMPULSE_LIMITS.punchStrengthMin
		);
		expect(parsePunch({ axis: "view", strength: 9 }).strength).toBe(
			CAMERA_IMPULSE_LIMITS.punchStrengthMax
		);
	});

	it("keeps every duration strictly positive", () => {
		for (const kind of ["shake", "zoom", "punch"]) {
			expect(parseCameraImpulse(kind, { duration: -2 })?.duration).toBe(
				CAMERA_IMPULSE_LIMITS.durationMin
			);
			expect(parseCameraImpulse(kind, { duration: 0 })?.duration).toBe(
				CAMERA_IMPULSE_LIMITS.durationMin
			);
			expect(parseCameraImpulse(kind, { duration: -2 })?.duration).toBeGreaterThan(0);
		}
	});

	it("keeps the default for a non-finite field", () => {
		expect(parseShake({ intensity: Number.NaN }).intensity).toBe(
			CAMERA_IMPULSE_DEFAULTS.shake.intensity
		);
		expect(parseShake({ duration: Number.POSITIVE_INFINITY }).duration).toBe(
			CAMERA_IMPULSE_DEFAULTS.shake.duration
		);
		expect(parseShake({ hz: Number.NEGATIVE_INFINITY }).hz).toBe(CAMERA_IMPULSE_DEFAULTS.shake.hz);
		expect(parseZoom({ factor: Number.NaN }).factor).toBe(CAMERA_IMPULSE_DEFAULTS.zoom.factor);
		expect(parseZoom({ duration: Number.NaN }).duration).toBe(
			CAMERA_IMPULSE_DEFAULTS.zoom.duration
		);
		expect(parsePunch({ axis: "x", strength: Number.NaN }).strength).toBe(
			CAMERA_IMPULSE_DEFAULTS.punch.strength
		);
		expect(parsePunch({ axis: "x", duration: Number.NaN }).duration).toBe(
			CAMERA_IMPULSE_DEFAULTS.punch.duration
		);
	});

	it("keeps the default for a non-numeric field", () => {
		expect(parseShake({ intensity: "loud" }).intensity).toBe(
			CAMERA_IMPULSE_DEFAULTS.shake.intensity
		);
		expect(parseZoom({ factor: null }).factor).toBe(CAMERA_IMPULSE_DEFAULTS.zoom.factor);
		expect(parsePunch({ axis: "x", strength: {} }).strength).toBe(
			CAMERA_IMPULSE_DEFAULTS.punch.strength
		);
	});

	it("falls back to the view axis for an unknown axis", () => {
		for (const axis of ["sideways", "", 3, null, undefined, {}]) {
			expect(parsePunch({ axis }).axis).toBe("view");
		}
	});

	it("keeps a known axis", () => {
		for (const axis of ["view", "x", "y", "z"] as const) {
			expect(parsePunch({ axis }).axis).toBe(axis);
		}
	});

	it("never throws on hostile input", () => {
		const inputs: unknown[] = [
			null,
			{},
			{ intensity: {} },
			{ duration: [] },
			{ axis: () => 1 },
			{ nested: { intensity: 0.3 } }
		];
		for (const raw of inputs) {
			expect(() => parseCameraImpulse("shake", raw)).not.toThrow();
		}
	});
});

describe("shakeOffset", () => {
	it("is zero at the start and at the end", () => {
		expectAtRest(shakeOffset(SHAKE, 0));
		expectAtRest(shakeOffset(SHAKE, 1));
	});

	it("moves laterally only", () => {
		const offset = shakeOffset(SHAKE, 0.25);
		expect(offset.y).toBe(0);
		expect(offset.z).toBe(0);
	});

	it("stays within the intensity bound", () => {
		for (let step = 0; step <= 20; step += 1) {
			expect(Math.abs(shakeOffset(SHAKE, step / 20).x)).toBeLessThanOrEqual(1);
		}
	});

	it("is deterministic", () => {
		expect(shakeOffset(SHAKE, 0.4)).toEqual(shakeOffset(SHAKE, 0.4));
	});
});

describe("punchOffset", () => {
	it("is zero at the start and at the end", () => {
		for (const axis of ["view", "x", "y", "z"] as const) {
			expectAtRest(punchOffset(punchOn(axis), 0));
			expectAtRest(punchOffset(punchOn(axis), 1));
		}
	});

	it("pushes along the requested world axis", () => {
		expect(punchOffset(punchOn("x"), 0.15).x).toBeGreaterThan(0);
		expect(punchOffset(punchOn("y"), 0.15).y).toBeGreaterThan(0);
		expect(punchOffset(punchOn("z"), 0.15).z).toBeGreaterThan(0);
	});

	it("dollies toward the table on the view axis", () => {
		const offset = punchOffset(punchOn("view"), 0.15);
		expect(offset.y).toBeLessThan(0);
		expect(offset.z).toBeLessThan(0);
	});

	it("peaks inside the attack window", () => {
		const attacked = punchOffset(punchOn("x"), 0.3).x;
		expect(attacked).toBeGreaterThan(punchOffset(punchOn("x"), 0.1).x);
		expect(attacked).toBeGreaterThan(punchOffset(punchOn("x"), 0.6).x);
	});
});

describe("zoomFactorAt", () => {
	it("is neutral at the start and at the end", () => {
		expect(zoomFactorAt(ZOOM, 0)).toBe(1);
		expect(zoomFactorAt(ZOOM, 1)).toBe(1);
	});

	it("peaks at mid-progress", () => {
		expect(zoomFactorAt(ZOOM, 0.5)).toBeCloseTo(1.5, 10);
		expect(zoomFactorAt(ZOOM, 0.25)).toBeLessThan(1.5);
		expect(zoomFactorAt(ZOOM, 0.75)).toBeLessThan(1.5);
	});

	it("zooms out below 1", () => {
		const out: CameraZoom = { kind: "zoom", factor: 0.5, duration: 0.5 };
		expect(zoomFactorAt(out, 0.5)).toBeCloseTo(0.5, 10);
	});
});
