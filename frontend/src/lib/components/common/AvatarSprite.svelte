<script module lang="ts">
	import { FRAME_COUNT, FRAME_MS } from "$lib/avatar/types";

	export const BOB_LOOP_MS = FRAME_COUNT * FRAME_MS;

	// INFO: A negative delay starts every sprite at the frame the shared
	// clock is already on, so avatars mounted at different times stay in sync.
	export function bobDelayMs(nowMs: number): number {
		return -(((nowMs % BOB_LOOP_MS) + BOB_LOOP_MS) % BOB_LOOP_MS);
	}
</script>

<script lang="ts">
	type AvatarSpriteSize = 16 | 32 | 48 | 64 | 96 | 192 | 288 | 384;

	let { url, size, label }: { url: string; size: AvatarSpriteSize; label?: string } = $props();

	const delayMs = bobDelayMs(Date.now());
</script>

<div
	class="avatar-sprite"
	role={label ? "img" : undefined}
	aria-label={label}
	aria-hidden={label ? undefined : "true"}
	style="
		--avatar-frames: {FRAME_COUNT};
		width: {size}px;
		height: {size}px;
	"
>
	<div
		class="avatar-sprite-strip"
		style="
			background-image: url('{url}');
			animation: avatar-bob {BOB_LOOP_MS}ms steps({FRAME_COUNT}) infinite;
			animation-delay: {delayMs}ms;
		"
	></div>
</div>

<style>
	/* INFO: The box shows one frame; the sheet inside is the full strip and
	   only its own translate moves, so a step re-composites without a repaint. */
	.avatar-sprite {
		overflow: hidden;
		contain: paint;
	}

	.avatar-sprite-strip {
		width: calc(var(--avatar-frames) * 100%);
		height: 100%;
		background-repeat: no-repeat;
		background-size: 100% 100%;
		image-rendering: pixelated;
		will-change: transform;
	}

	@keyframes -global-avatar-bob {
		from {
			translate: 0 0;
		}
		to {
			translate: -100% 0;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.avatar-sprite-strip {
			animation: none !important;
		}
	}
</style>
