<!-- Step 4: who may see the mod, and the players a whitelist names. The picker
     works in usernames only; no numeric id appears here. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopVisibilityPicker from "$components/workshop/WorkshopVisibilityPicker.svelte";
	import WorkshopUserPicker from "$components/workshop/WorkshopUserPicker.svelte";
	import { needsWhitelist, waitsForReview } from "$lib/workshop/wizardModel";
	import type { WorkshopVisibility } from "$stores/workshopStore.svelte";

	let {
		visibility,
		names,
		pending = false,
		onvisibility,
		onnames
	}: {
		visibility: WorkshopVisibility;
		names: string[];
		pending?: boolean;
		onvisibility: (visibility: WorkshopVisibility) => void;
		onnames: (names: string[]) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	function note(value: WorkshopVisibility): string {
		switch (value) {
			case "public":
				return m.workshop_wizard_access_public({}, { locale });
			case "friends":
				return m.workshop_wizard_access_friends({}, { locale });
			case "whitelist":
				return m.workshop_wizard_access_whitelist({}, { locale });
			default:
				return m.workshop_wizard_access_private({}, { locale });
		}
	}
</script>

<div class="wizard-step wizard-access">
	<div class="wizard-field">
		<h4 class="wizard-title">{m.workshop_edit_visibility({}, { locale })}</h4>
		<WorkshopVisibilityPicker value={visibility} {pending} onselect={onvisibility} />
	</div>

	<p class="wizard-hint font-tiny" role="status">{note(visibility)}</p>

	{#if waitsForReview(visibility)}
		<p class="wizard-note font-tiny">{m.workshop_wizard_review_note({}, { locale })}</p>
	{/if}

	{#if needsWhitelist(visibility)}
		<section class="wizard-whitelist">
			<h4 class="wizard-title">{m.workshop_wizard_whitelist_title({}, { locale })}</h4>
			<WorkshopUserPicker value={names} {pending} onchange={onnames} />
			{#if names.length === 0}
				<p class="wizard-hint font-tiny">{m.workshop_wizard_whitelist_need_one({}, { locale })}</p>
			{/if}
		</section>
	{/if}

	<p class="wizard-hint font-tiny">{m.workshop_wizard_access_hint({}, { locale })}</p>
</div>

<style>
	.wizard-step {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.wizard-field,
	.wizard-whitelist {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		min-width: 0;
		padding: var(--space-3);
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.wizard-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.9rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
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

	@media (max-width: 390px) {
		.wizard-field,
		.wizard-whitelist {
			padding: var(--space-2);
		}
	}
</style>
