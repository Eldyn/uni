<!-- Step 3: the art the bundle carries, the generated fallback, and the rules
     the server applies. The client checks here are hints only. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopCapsule from "$components/workshop/WorkshopCapsule.svelte";
	import { MAX_GALLERY_PICTURES } from "$lib/workshop/wizardBundle";
	import type { ArtCheck, ArtProblem } from "$lib/workshop/wizardArt";

	let {
		modId,
		name,
		capsuleUrl,
		galleryUrls,
		checks
	}: {
		modId: string;
		name: string;
		capsuleUrl: string | null;
		galleryUrls: string[];
		checks: ArtCheck[];
	} = $props();

	const locale = $derived(storeI18n.locale);

	function problemText(check: ArtCheck, problem: ArtProblem): string {
		switch (problem) {
			case "too_large":
				return m.workshop_wizard_art_too_large({}, { locale });
			case "not_png":
				return m.workshop_wizard_art_not_png({}, { locale });
			default:
				return m.workshop_wizard_art_wrong_size(
					{
						width: check.width ?? 0,
						height: check.height ?? 0,
						expected: `${check.expectedWidth}×${check.expectedHeight}`
					},
					{ locale }
				);
		}
	}

	const failing = $derived(checks.filter((check) => check.problems.length > 0));
</script>

<div class="wizard-step wizard-art">
	<section class="wizard-art-block">
		<h4 class="wizard-art-title">{m.workshop_wizard_art_capsule({}, { locale })}</h4>
		<div class="wizard-capsule-frame">
			{#if capsuleUrl}
				<img
					class="wizard-capsule-image"
					src={capsuleUrl}
					alt="{name}: {m.workshop_wizard_art_capsule({}, { locale })}"
				/>
			{:else}
				<WorkshopCapsule {modId} {name} url={null} />
			{/if}
		</div>
		{#if !capsuleUrl}
			<p class="wizard-note font-tiny">{m.workshop_wizard_art_none({}, { locale })}</p>
		{/if}
	</section>

	<section class="wizard-art-block">
		<h4 class="wizard-art-title">{m.workshop_wizard_art_gallery({}, { locale })}</h4>
		{#if galleryUrls.length === 0}
			<p class="wizard-hint font-tiny">{m.workshop_wizard_art_add({}, { locale })}</p>
		{:else}
			<ul class="wizard-gallery">
				{#each galleryUrls as url, index (url)}
					<li class="wizard-gallery-item">
						<img
							src={url}
							alt="{m.workshop_wizard_art_gallery({}, { locale })} {index + 1}"
							loading="lazy"
						/>
					</li>
				{/each}
			</ul>
			<p class="wizard-hint font-tiny">
				{m.workshop_wizard_art_count(
					{ count: galleryUrls.length, max: MAX_GALLERY_PICTURES },
					{ locale }
				)}
			</p>
		{/if}
	</section>

	<p class="wizard-hint font-tiny">{m.workshop_wizard_art_rules({}, { locale })}</p>

	{#if failing.length > 0}
		<ul class="wizard-art-problems">
			{#each failing as check (check.path)}
				{#each check.problems as problem (problem)}
					<li class="wizard-art-problem font-tiny" role="alert">
						<code>{check.path}</code>: {problemText(check, problem)}
					</li>
				{/each}
			{/each}
		</ul>
	{/if}

	<p class="wizard-hint font-tiny">{m.workshop_wizard_art_hint({}, { locale })}</p>
</div>

<style>
	.wizard-step {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.wizard-art-block {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		min-width: 0;
	}

	.wizard-art-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.9rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.wizard-capsule-frame {
		width: min(100%, 320px);
		aspect-ratio: 16 / 9;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		overflow: hidden;
	}

	.wizard-capsule-image {
		display: block;
		width: 100%;
		height: 100%;
		object-fit: contain;
		image-rendering: pixelated;
	}

	.wizard-gallery {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(140px, 1fr));
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.wizard-gallery-item {
		aspect-ratio: 16 / 9;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		overflow: hidden;
	}

	.wizard-gallery-item img {
		display: block;
		width: 100%;
		height: 100%;
		object-fit: contain;
		image-rendering: pixelated;
	}

	.wizard-hint {
		margin: 0;
		color: var(--text);
	}

	.wizard-note {
		margin: 0;
		padding: var(--space-2) var(--space-3);
		border-left: 3px solid var(--gold);
		background: var(--surface-deep);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--gold);
	}

	.wizard-art-problems {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		margin: 0;
		padding: var(--space-2) var(--space-3);
		list-style: none;
		border: 2px solid var(--danger);
		background: var(--surface-deep);
	}

	.wizard-art-problem {
		margin: 0;
		color: var(--danger);
		overflow-wrap: anywhere;
	}

	.wizard-art-problem code {
		font-family: var(--monogram);
		color: var(--text-h);
	}

	@media (max-width: 390px) {
		.wizard-gallery {
			grid-template-columns: 1fr;
		}
	}
</style>
