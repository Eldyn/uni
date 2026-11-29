<script lang="ts">
	/**
	 * @file WorkshopCapsule.svelte
	 * @brief The picture of one Workshop mod: the bundle capsule when it has
	 * one, else the generated capsule drawn from the id and the name.
	 */
	import {
		CAPSULE_HEIGHT,
		CAPSULE_WIDTH,
		DITHER_SIZE,
		capsuleSpec,
		ditherCells
	} from "$lib/workshop/workshopThumb";

	interface Props {
		modId: string;
		name: string;
		/** The capsule route of the mod, or null for the generated one. */
		url: string | null;
	}

	let { modId, name, url }: Props = $props();

	const spec = $derived(capsuleSpec(modId, name));
	const cells = $derived(ditherCells(spec.pattern));
	const patternId = $derived(`capsule-dither-${spec.seed}`);

	// INFO: the card silhouette sits in the middle, the initials on its face.
	const CARD_WIDTH = 40;
	const CARD_HEIGHT = 58;
	const cardX = (CAPSULE_WIDTH - CARD_WIDTH) / 2;
	const cardY = (CAPSULE_HEIGHT - CARD_HEIGHT) / 2;
</script>

{#if url}
	<img class="workshop-capsule" src={url} alt="" width={CAPSULE_WIDTH} height={CAPSULE_HEIGHT} />
{:else}
	<svg
		class="workshop-capsule workshop-capsule-generated"
		viewBox="0 0 {CAPSULE_WIDTH} {CAPSULE_HEIGHT}"
		shape-rendering="crispEdges"
		aria-hidden="true"
		data-pattern={spec.pattern}
		data-initials={spec.initials}
	>
		<defs>
			<pattern
				id={patternId}
				width={DITHER_SIZE}
				height={DITHER_SIZE}
				patternUnits="userSpaceOnUse"
			>
				{#each cells as [x, y] (`${x}-${y}`)}
					<rect {x} {y} width="1" height="1" fill="var({spec.foreground})" fill-opacity="0.45" />
				{/each}
			</pattern>
		</defs>
		<rect width={CAPSULE_WIDTH} height={CAPSULE_HEIGHT} fill="var({spec.background})" />
		<rect width={CAPSULE_WIDTH} height={CAPSULE_HEIGHT} fill="url(#{patternId})" />
		<rect
			x={cardX + 3}
			y={cardY + 3}
			width={CARD_WIDTH}
			height={CARD_HEIGHT}
			fill="var(--pixel-shadow)"
		/>
		<rect x={cardX} y={cardY} width={CARD_WIDTH} height={CARD_HEIGHT} fill="var(--table)" />
		<rect
			x={cardX + 3}
			y={cardY + 3}
			width={CARD_WIDTH - 6}
			height={CARD_HEIGHT - 6}
			fill="var({spec.foreground})"
		/>
		<text
			x={CAPSULE_WIDTH / 2}
			y={CAPSULE_HEIGHT / 2}
			text-anchor="middle"
			dominant-baseline="central"
			font-family="Pixel"
			font-size="24"
			fill="var(--table)">{spec.initials}</text
		>
	</svg>
{/if}

<style>
	.workshop-capsule {
		display: block;
		width: 100%;
		height: 100%;
		image-rendering: pixelated;
		object-fit: contain;
	}
</style>
