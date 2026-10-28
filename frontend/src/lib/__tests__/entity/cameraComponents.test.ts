import { describe, it, expect, vi } from "vitest";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { CameraImpulseSink } from "$components/game/entity/registry";
import {
	CAMERA_IMPULSE_DEFAULTS,
	parseCameraImpulse,
	type CameraImpulse
} from "$components/game/three/camera/cameraImpulse";
import { CAMERA_COMPONENT_NAMES } from "$components/game/entity/cameraComponents";

/** A sink that records every impulse it is handed, so the bridge is asserted
 *  without touching the real camera store. */
function recordingSink(): CameraImpulseSink & { fired: CameraImpulse[] } {
	const fired: CameraImpulse[] = [];
	return {
		fired,
		fire(impulse: CameraImpulse): void {
			fired.push(impulse);
		}
	};
}

describe("camera entity components", () => {
	it("fires exactly one parsed impulse per camera component", () => {
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		for (const name of CAMERA_COMPONENT_NAMES) {
			runtime.define(name, { components: { [name]: { duration: 0.2 } } });
			runtime.spawn(name);
		}

		expect(sink.fired).toEqual(
			CAMERA_COMPONENT_NAMES.map((name) => parseCameraImpulse(name, { duration: 0.2 }))
		);
		expect(sink.fired.map((impulse) => impulse.kind)).toEqual(["shake", "zoom", "punch"]);
	});

	it("fires exactly one parsed shake impulse when its entity spawns", () => {
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		runtime.define("shaker", {
			components: { "camera.shake": { intensity: 0.6, duration: 0.4, hz: 20 } }
		});

		runtime.spawn("shaker");

		expect(sink.fired).toEqual([{ kind: "shake", intensity: 0.6, duration: 0.4, hz: 20 }]);
	});

	it("fires a zoom impulse for camera.zoom", () => {
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		runtime.define("zoomer", {
			components: { "camera.zoom": { factor: 1.3, duration: 0.2 } }
		});

		runtime.spawn("zoomer");

		expect(sink.fired).toEqual([{ kind: "zoom", factor: 1.3, duration: 0.2 }]);
	});

	it("fires a punch impulse for camera.punch", () => {
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		runtime.define("puncher", {
			components: { "camera.punch": { axis: "x", strength: 0.5, duration: 0.25 } }
		});

		runtime.spawn("puncher");

		expect(sink.fired).toEqual([{ kind: "punch", axis: "x", strength: 0.5, duration: 0.25 }]);
	});

	it("defaults the omitted fields and clamps the out-of-range ones", () => {
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		runtime.define("shaker", { components: { "camera.shake": { intensity: 9 } } });
		runtime.define("zoomer", { components: { "camera.zoom": { factor: 9 } } });
		runtime.define("puncher", { components: { "camera.punch": { axis: "sideways" } } });

		runtime.spawn("shaker");
		runtime.spawn("zoomer");
		runtime.spawn("puncher");

		expect(sink.fired).toEqual([
			{
				kind: "shake",
				intensity: 1,
				duration: CAMERA_IMPULSE_DEFAULTS.shake.duration,
				hz: CAMERA_IMPULSE_DEFAULTS.shake.hz
			},
			{ kind: "zoom", factor: 2, duration: CAMERA_IMPULSE_DEFAULTS.zoom.duration },
			{
				kind: "punch",
				axis: CAMERA_IMPULSE_DEFAULTS.punch.axis,
				strength: CAMERA_IMPULSE_DEFAULTS.punch.strength,
				duration: CAMERA_IMPULSE_DEFAULTS.punch.duration
			}
		]);
	});

	it("warns once and fires nothing for unusable params", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		runtime.define("broken", { components: { "camera.shake": "very" } });

		expect(() => runtime.spawn("broken")).not.toThrow();

		expect(sink.fired).toEqual([]);
		expect(warn).toHaveBeenCalledTimes(1);
		expect(warn).toHaveBeenCalledWith(expect.stringContaining("camera.shake"));
		warn.mockRestore();
	});

	it("stays silent when the runtime has no camera sink", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		const runtime = new EntityRuntime();
		runtime.define("shaker", { components: { "camera.shake": { intensity: 0.5 } } });

		expect(() => runtime.spawn("shaker")).not.toThrow();

		expect(warn).not.toHaveBeenCalled();
		expect(runtime.liveCount).toBe(1);
		warn.mockRestore();
	});

	it("fires no impulse on a quiet spawn", () => {
		const sink = recordingSink();
		const runtime = new EntityRuntime({ impulses: sink });
		runtime.define("shaker", { components: { "camera.shake": { intensity: 0.5 } } });

		runtime.spawn("shaker", { quiet: true });

		expect(sink.fired).toEqual([]);
	});
});
