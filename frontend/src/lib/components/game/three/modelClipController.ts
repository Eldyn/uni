/**
 * @file modelClipController.ts
 * @brief One mixer per live model: play, crossfade, loop and speed.
 *
 * The controller holds no Svelte or Threlte state, so a synthetic mixer test
 * proves the transition rules. The component owns the model and calls play
 * when the runtime animation token changes.
 */

import {
	AnimationMixer,
	LoopOnce,
	LoopRepeat,
	type AnimationAction,
	type AnimationClip
} from "three";
import { selectClip, type ModelPlayback } from "./modelPlayback";

export class ModelClipController {
	#mixer: AnimationMixer;
	#clips: readonly AnimationClip[];
	#current: AnimationAction | null = null;

	constructor(mixer: AnimationMixer, clips: readonly AnimationClip[]) {
		this.#mixer = mixer;
		this.#clips = clips;
	}

	get currentAction(): AnimationAction | null {
		return this.#current;
	}

	play(name: string | undefined, playback: ModelPlayback): boolean {
		const clip = selectClip(this.#clips, name);
		if (clip === null) return false;
		const next = this.#mixer.clipAction(clip);
		next.reset();
		next.setLoop(playback.loop === "once" ? LoopOnce : LoopRepeat, Infinity);
		next.clampWhenFinished = playback.loop === "once";
		next.setEffectiveTimeScale(playback.speed);
		next.setEffectiveWeight(1);
		next.play();

		const previous = this.#current;
		if (previous !== null && previous !== next && playback.fade > 0) {
			previous.crossFadeTo(next, playback.fade, false);
		} else if (previous !== null && previous !== next) {
			previous.stop();
		}
		this.#current = next;
		return true;
	}

	update(delta: number): void {
		this.#mixer.update(delta);
	}

	stop(): void {
		this.#mixer.stopAllAction();
		this.#current = null;
	}
}
