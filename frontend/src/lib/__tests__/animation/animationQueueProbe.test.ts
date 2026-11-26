import { describe, it, expect, afterEach, afterAll, vi } from "vitest";
import { CardRegistry } from "$components/game/animation/cardRegistry.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import {
	disableFlushProbe,
	enableFlushProbe,
	flushProbeCounts,
	flushProbeSnapshot,
	recordBeatDuration,
	flushProbeLine,
	resetFlushProbe,
	setQueueDepth,
	setQueueEnqueued,
	setQueueInput,
	setQueueSpeed,
	setQueueTurn,
	startFlushProbeReporter
} from "$components/game/animation/flushProbe";

const MOVE = (target: string) => ({
	op: "move",
	target,
	payload: { to: "discard-pile" }
});

function enqueueMove(registry: CardRegistry, target: string): void {
	void registry.enqueue([[MOVE(target)]], () => [1, 0, 1]);
}

describe("animation queue probe", () => {
	afterEach(() => {
		disableFlushProbe();
		vi.useRealTimers();
		vi.restoreAllMocks();
	});

	it("counts depth, peak, enqueued and completed for a synthetic queue", () => {
		enableFlushProbe();
		resetFlushProbe();
		const registry = new CardRegistry();
		registry.setPoseProvider("a", () => [0, 0, 0]);
		registry.setPoseProvider("b", () => [0, 0, 0]);
		registry.setPoseProvider("c", () => [0, 0, 0]);

		enqueueMove(registry, "a");
		// The playing batch is not waiting.
		expect(flushProbeSnapshot().depth).toBe(0);

		enqueueMove(registry, "b");
		enqueueMove(registry, "c");

		const queued = flushProbeSnapshot();
		expect(queued.enqueued).toBe(3);
		expect(queued.depth).toBe(2);
		expect(queued.peakDepth).toBe(2);

		// Finish the first batch's only beat: the next head is taken, so two
		// waiting batches become one.
		registry.skipCurrent();
		expect(flushProbeSnapshot().depth).toBe(1);

		registry.flushImmediately();
		const drained = flushProbeSnapshot();
		expect(drained.depth).toBe(0);
		expect(drained.completed).toBe(3);
		// A fast-forward is a skip, and a skipped beat is not a measured beat.
		expect(drained.beats).toBe(0);
		registry.dispose();
	});

	it("counts a cap drop with its warn", () => {
		enableFlushProbe();
		resetFlushProbe();
		const registry = new CardRegistry();
		registry.setPoseProvider("a", () => [0, 0, 0]);

		for (let i = 0; i < storeFxBudget.queueMax + 2; i++) enqueueMove(registry, "a");

		expect(flushProbeCounts().queueDrops).toBeGreaterThanOrEqual(1);
		// One batch plays and the rest wait, so a full queue reads one short.
		expect(flushProbeSnapshot().depth).toBe(storeFxBudget.queueMax - 1);
		registry.dispose();
	});

	it("records the turn, the turn-change count, the input flag and the speed", () => {
		enableFlushProbe();
		resetFlushProbe();

		setQueueDepth(2);
		setQueueTurn("alice", "move-1");
		expect(flushProbeSnapshot().peakDepth).toBe(2);
		setQueueTurn("alice", "move-1");
		expect(flushProbeSnapshot().turnChanges).toBe(1);

		// A same-player extra turn is a new move, so it counts and starts a new
		// peak even though the username did not change.
		setQueueDepth(0);
		setQueueTurn("alice", "move-2");
		expect(flushProbeSnapshot().turnChanges).toBe(2);
		expect(flushProbeSnapshot().peakDepth).toBe(0);

		setQueueTurn("bob", "move-3");
		setQueueInput(true);
		setQueueSpeed(1.5);
		recordBeatDuration(120);
		recordBeatDuration(80);

		const snapshot = flushProbeSnapshot();
		expect(snapshot.beats).toBe(2);
		expect(snapshot.beatTotalMs).toBe(200);
		expect(snapshot.beatMaxMs).toBe(120);
		expect(snapshot.turn).toBe("bob");
		expect(snapshot.turnChanges).toBe(3);
		expect(snapshot.inputEnabled).toBe(true);
		expect(snapshot.speed).toBe(1.5);
	});

	it("prints one dev line per second while the reporter runs, and stops", () => {
		vi.useFakeTimers();
		const info = vi.spyOn(console, "info").mockImplementation(() => {});
		const lines = () => info.mock.calls.filter(([line]) => String(line).startsWith("[flush]"));
		enableFlushProbe();
		startFlushProbeReporter();
		vi.advanceTimersByTime(1000);
		expect(lines()).toHaveLength(1);
		vi.advanceTimersByTime(1000);
		expect(lines()).toHaveLength(2);
		expect(String(lines()[0][0])).toContain("depth=");
		expect(String(lines()[0][0])).toContain("drops=");
		expect(String(lines()[0][0])).toContain("speed=");

		disableFlushProbe();
		vi.advanceTimersByTime(3000);
		expect(lines()).toHaveLength(2);
	});

	it("reports the current numbers on demand", () => {
		enableFlushProbe();
		resetFlushProbe();
		setQueueDepth(3);
		setQueueTurn("bob", "move-1");
		const line = flushProbeLine();
		expect(line).toContain("depth=3");
		expect(line).toContain("turn=bob");
		expect(line).toContain("draws=0");
	});

	it("counts a watchdog fire", () => {
		vi.useFakeTimers();
		enableFlushProbe();
		resetFlushProbe();
		const registry = new CardRegistry();
		registry.setPoseProvider("a", () => [0, 0, 0]);
		enqueueMove(registry, "a");

		vi.advanceTimersByTime(storeFxBudget.stepTimeoutMs + 1);

		expect(flushProbeSnapshot().watchdogFires).toBe(1);
		registry.dispose();
	});

	it("publishes no depth once the queue is disposed", () => {
		enableFlushProbe();
		resetFlushProbe();
		const registry = new CardRegistry();
		registry.setPoseProvider("a", () => [0, 0, 0]);
		enqueueMove(registry, "a");
		enqueueMove(registry, "a");
		expect(flushProbeSnapshot().depth).toBe(1);

		registry.dispose();
		expect(flushProbeSnapshot().depth).toBe(0);
	});

	it("does not count a skipped beat towards the beat mean", () => {
		enableFlushProbe();
		resetFlushProbe();
		const registry = new CardRegistry();
		registry.setPoseProvider("a", () => [0, 0, 0]);
		enqueueMove(registry, "a");

		registry.skipCurrent();

		expect(flushProbeSnapshot().beats).toBe(0);
		registry.dispose();
	});

	it("records nothing while disabled", () => {
		disableFlushProbe();
		const registry = new CardRegistry();
		registry.setPoseProvider("a", () => [0, 0, 0]);

		setQueueDepth(7);
		setQueueEnqueued();
		setQueueTurn("alice", "move-1");
		setQueueInput(true);
		setQueueSpeed(4);
		enqueueMove(registry, "a");
		registry.flushImmediately();

		expect(flushProbeCounts()).toEqual({});
		const snapshot = flushProbeSnapshot();
		expect(snapshot.depth).toBe(0);
		expect(snapshot.peakDepth).toBe(0);
		expect(snapshot.enqueued).toBe(0);
		expect(snapshot.completed).toBe(0);
		expect(snapshot.beats).toBe(0);
		expect(snapshot.turn).toBeNull();
		expect(snapshot.turnChanges).toBe(0);
		expect(snapshot.inputEnabled).toBe(false);
		expect(snapshot.watchdogFires).toBe(0);
		registry.dispose();
	});
});
