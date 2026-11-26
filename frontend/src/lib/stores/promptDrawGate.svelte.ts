// INFO: a prompt sent with a draw must not mount, and its clock must not
//       start, until that draw's beat queue has drained. The store sees the
//       beats before the animation controller runs them, so both share this
//       gate rather than importing each other.

export const PROMPT_DRAW_GATE_CAP_MS = 3000;
export const PROMPT_DRAW_GRACE_PER_CARD_MS = 600;

type GateListener = () => void;

class PromptDrawGate {
	/** Sequence numbers of draw beats still waiting to land. */
	pending = $state<Set<number>>(new Set());

	#timers = new Map<number, ReturnType<typeof setTimeout>>();
	#listeners = new Set<GateListener>();

	/** True while a draw at or before `seq` can still hold that prompt. */
	hasBefore(seq: number): boolean {
		for (const pendingSeq of this.pending) {
			if (pendingSeq <= seq) return true;
		}
		return false;
	}

	hold(seq: number, capMs: number = PROMPT_DRAW_GATE_CAP_MS): void {
		if (this.pending.has(seq)) return;
		this.pending = new Set(this.pending).add(seq);
		this.#arm(seq, capMs);
		this.#notify();
	}

	/** Starts the cap when the beat actually begins, sized by its card count. */
	rearm(seq: number, capMs: number): void {
		if (!this.pending.has(seq)) return;
		this.#arm(seq, capMs);
	}

	release(seq: number): void {
		if (!this.pending.has(seq)) return;
		this.#disarm(seq);
		const next = new Set(this.pending);
		next.delete(seq);
		this.pending = next;
		this.#notify();
	}

	releaseAll(): void {
		for (const seq of [...this.#timers.keys()]) this.#disarm(seq);
		if (this.pending.size === 0) return;
		this.pending = new Set();
		this.#notify();
	}

	onChange(listener: GateListener): () => void {
		this.#listeners.add(listener);
		return () => {
			this.#listeners.delete(listener);
		};
	}

	#arm(seq: number, capMs: number): void {
		this.#disarm(seq);
		this.#timers.set(
			seq,
			setTimeout(() => this.release(seq), capMs)
		);
	}

	#disarm(seq: number): void {
		const timer = this.#timers.get(seq);
		if (timer !== undefined) clearTimeout(timer);
		this.#timers.delete(seq);
	}

	#notify(): void {
		for (const listener of [...this.#listeners]) listener();
	}
}

export const promptDrawGate = new PromptDrawGate();
