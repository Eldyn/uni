<!-- The pictures of one mod: the capsule first, then the bundle's gallery. Arrow
     keys and the buttons move; nothing advances by itself. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopCapsule from "$components/workshop/WorkshopCapsule.svelte";

	let {
		modId,
		name,
		capsuleUrl,
		galleryUrls
	}: {
		modId: string;
		name: string;
		capsuleUrl: string | null;
		galleryUrls: string[];
	} = $props();

	const locale = $derived(storeI18n.locale);
	// INFO: slot 0 is the capsule, drawn by the generator when the bundle has none.
	const pictures = $derived<(string | null)[]>([capsuleUrl, ...galleryUrls]);
	let index = $state(0);
	const current = $derived(Math.min(index, pictures.length - 1));

	function go(delta: number): void {
		index = (current + delta + pictures.length) % pictures.length;
	}

	function onkeydown(event: KeyboardEvent): void {
		if (event.key === "ArrowRight") {
			event.preventDefault();
			go(1);
		} else if (event.key === "ArrowLeft") {
			event.preventDefault();
			go(-1);
		}
	}
</script>

<section class="workshop-gallery" aria-label={m.workshop_gallery_label({}, { locale })}>
	<!-- svelte-ignore a11y_no_noninteractive_tabindex, a11y_no_noninteractive_element_interactions -->
	<div class="workshop-gallery-main pixel-bordered" role="group" tabindex="0" {onkeydown}>
		{#if current === 0}
			<WorkshopCapsule {modId} {name} url={capsuleUrl} />
		{:else}
			<img
				class="workshop-gallery-image"
				src={pictures[current]}
				alt={m.workshop_gallery_alt({ name, n: current + 1, total: pictures.length }, { locale })}
			/>
		{/if}
	</div>

	{#if pictures.length > 1}
		<div class="workshop-gallery-controls">
			<button type="button" class="btn-secondary" onclick={() => go(-1)}>
				<i class="pia pixelart-icons-font-arrow-left" aria-hidden="true"></i>
				<span class="sr-only">{m.workshop_gallery_prev({}, { locale })}</span>
			</button>
			<ul class="workshop-gallery-thumbs">
				{#each pictures as _, thumb (thumb)}
					<li>
						<button
							type="button"
							class="workshop-gallery-thumb"
							aria-pressed={thumb === current}
							aria-label={m.workshop_gallery_thumb(
								{ n: thumb + 1, total: pictures.length },
								{ locale }
							)}
							onclick={() => (index = thumb)}
						>
							{thumb + 1}
						</button>
					</li>
				{/each}
			</ul>
			<button type="button" class="btn-secondary" onclick={() => go(1)}>
				<i class="pia pixelart-icons-font-arrow-right" aria-hidden="true"></i>
				<span class="sr-only">{m.workshop_gallery_next({}, { locale })}</span>
			</button>
		</div>
	{/if}
</section>

<style>
	.workshop-gallery {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-gallery-main {
		aspect-ratio: 16 / 9;
		overflow: hidden;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.workshop-gallery-main:focus-visible {
		--pc-border: var(--accent);
	}

	.workshop-gallery-image {
		display: block;
		width: 100%;
		height: 100%;
		object-fit: contain;
		image-rendering: pixelated;
	}

	.workshop-gallery-controls {
		display: flex;
		align-items: center;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-gallery-controls .btn-secondary {
		min-width: 44px;
		min-height: 44px;
	}

	.workshop-gallery-thumbs {
		display: flex;
		flex: 1;
		flex-wrap: wrap;
		justify-content: center;
		gap: var(--space-1);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-gallery-thumb {
		min-width: 44px;
		min-height: 44px;
		border: 1px solid var(--border);
		background: var(--surface-deep);
		color: var(--text);
		font-family: var(--pypx);
		cursor: pointer;
	}

	/* INFO: the current picture gets a double frame, not a colour change alone. */
	.workshop-gallery-thumb[aria-pressed="true"] {
		border: 3px double var(--accent);
		color: var(--text-h);
		font-weight: 800;
	}

	.sr-only {
		position: absolute;
		width: 1px;
		height: 1px;
		margin: -1px;
		padding: 0;
		overflow: hidden;
		clip-path: inset(50%);
		white-space: nowrap;
	}
</style>
