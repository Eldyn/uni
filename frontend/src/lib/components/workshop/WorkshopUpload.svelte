<!-- The first-version upload screen: the five-step wizard. On success it
     opens the new mod's detail screen, which shows the status the server
     stored. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopWizard from "$components/workshop/WorkshopWizard.svelte";
	import type { WorkshopMod } from "$stores/workshopStore.svelte";

	let {
		onuploaded,
		onback
	}: {
		onuploaded: (mod: WorkshopMod) => void;
		onback: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
</script>

<div class="workshop-upload-screen">
	<button type="button" class="workshop-back font-tiny" onclick={onback}>
		<i class="pia pixelart-icons-font-arrow-left" aria-hidden="true"></i>
		{m.workshop_back_browse({}, { locale })}
	</button>

	<header class="workshop-upload-head">
		<h2>{m.workshop_upload_title({}, { locale })}</h2>
	</header>

	<WorkshopWizard ondone={onuploaded} oncancel={onback} />
</div>

<style>
	.workshop-upload-screen {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		max-width: 46rem;
		min-width: 0;
	}

	.workshop-back {
		display: inline-flex;
		align-items: center;
		gap: var(--space-2);
		align-self: flex-start;
		min-height: 44px;
		padding: 0 var(--space-2);
		background: transparent;
		border: none;
		color: var(--accent);
		cursor: pointer;
	}

	.workshop-upload-head h2 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.35rem;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}
</style>
