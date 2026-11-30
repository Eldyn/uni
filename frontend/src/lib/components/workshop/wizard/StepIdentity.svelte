<!-- Step 2: the identity the bundle carries, with a local edit of the display
     fields. Edits preview what the author wants; the bundle's own manifest
     values are what this upload publishes. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { IDENTITY_LIMITS, type WizardIdentity } from "$lib/workshop/wizardBundle";

	let {
		draft,
		modId,
		version,
		needsIdentity = false,
		disabled = false,
		onchange
	}: {
		draft: WizardIdentity;
		modId: string;
		version: string;
		needsIdentity?: boolean;
		disabled?: boolean;
		onchange: (patch: Partial<WizardIdentity>) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	function count(text: string): number {
		return Array.from(text).length;
	}

	function clamp(text: string, max: number): string {
		return Array.from(text).slice(0, max).join("");
	}

	function patch(field: keyof WizardIdentity, value: string): void {
		onchange({ [field]: clamp(value, IDENTITY_LIMITS[field]) });
	}

	function counter(field: keyof WizardIdentity): string {
		return m.workshop_wizard_field_count(
			{ count: count(draft[field]), max: IDENTITY_LIMITS[field] },
			{ locale }
		);
	}
</script>

<div class="wizard-step wizard-identity">
	<p class="wizard-hint font-tiny">{m.workshop_wizard_identity_hint({}, { locale })}</p>

	{#if needsIdentity}
		<p class="wizard-note font-tiny">{m.workshop_wizard_needs_identity({}, { locale })}</p>
	{/if}

	<div class="wizard-field">
		<label class="wizard-label" for="wizard-name"
			>{m.workshop_wizard_field_name({}, { locale })}</label
		>
		<input
			id="wizard-name"
			class="wizard-control font-tiny"
			type="text"
			autocomplete="off"
			{disabled}
			value={draft.name}
			aria-describedby="wizard-name-count"
			oninput={(event) => patch("name", event.currentTarget.value)}
		/>
		<span id="wizard-name-count" class="wizard-count font-tiny">{counter("name")}</span>
	</div>

	<div class="wizard-field">
		<label class="wizard-label" for="wizard-summary"
			>{m.workshop_wizard_field_summary({}, { locale })}</label
		>
		<input
			id="wizard-summary"
			class="wizard-control font-tiny"
			type="text"
			autocomplete="off"
			{disabled}
			value={draft.summary}
			aria-describedby="wizard-summary-count"
			oninput={(event) => patch("summary", event.currentTarget.value)}
		/>
		<span id="wizard-summary-count" class="wizard-count font-tiny">{counter("summary")}</span>
	</div>

	<div class="wizard-field">
		<label class="wizard-label" for="wizard-description"
			>{m.workshop_wizard_field_description({}, { locale })}</label
		>
		<textarea
			id="wizard-description"
			class="wizard-control wizard-textarea font-tiny"
			rows="8"
			{disabled}
			value={draft.description}
			aria-describedby="wizard-description-count"
			oninput={(event) => patch("description", event.currentTarget.value)}></textarea>
		<span id="wizard-description-count" class="wizard-count font-tiny"
			>{counter("description")}</span
		>
	</div>

	<div class="wizard-field">
		<label class="wizard-label" for="wizard-credits"
			>{m.workshop_wizard_field_credits({}, { locale })}</label
		>
		<input
			id="wizard-credits"
			class="wizard-control font-tiny"
			type="text"
			autocomplete="off"
			{disabled}
			value={draft.credits}
			aria-describedby="wizard-credits-count wizard-author-note"
			oninput={(event) => patch("credits", event.currentTarget.value)}
		/>
		<span id="wizard-credits-count" class="wizard-count font-tiny">{counter("credits")}</span>
	</div>

	<p id="wizard-author-note" class="wizard-hint font-tiny">
		{m.workshop_wizard_field_author_you({}, { locale })}
	</p>

	<div class="wizard-field">
		<span class="wizard-label">{m.workshop_version({}, { locale })}</span>
		<p class="wizard-readonly font-tiny">{version}</p>
	</div>

	<section class="wizard-preview" aria-label={m.workshop_wizard_identity_preview({}, { locale })}>
		<h4 class="wizard-preview-title">{m.workshop_wizard_identity_preview({}, { locale })}</h4>
		<p class="wizard-preview-name">{draft.name || modId}</p>
		{#if draft.credits}
			<p class="wizard-preview-credits font-tiny">{draft.credits}</p>
		{/if}
		<p class="wizard-preview-text font-tiny">
			{draft.description || m.workshop_wizard_no_description({}, { locale })}
		</p>
	</section>
</div>

<style>
	.wizard-step {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.wizard-field {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		min-width: 0;
	}

	.wizard-label {
		font-family: var(--tiny);
		font-size: var(--text-small);
		font-weight: 700;
		color: var(--text-h);
	}

	.wizard-control {
		width: 100%;
		min-width: 0;
		min-height: 44px;
		padding: 0.4rem 0.5rem;
		border: 1px solid var(--surface);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.wizard-textarea {
		resize: vertical;
	}

	.wizard-count,
	.wizard-hint,
	.wizard-readonly {
		margin: 0;
		color: var(--text);
	}

	.wizard-note {
		margin: 0;
		padding: var(--space-2) var(--space-3);
		border-left: 3px solid var(--gold);
		background: var(--surface-deep);
		color: var(--gold);
	}

	.wizard-preview {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.wizard-preview-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.9rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.wizard-preview-name {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.wizard-preview-credits {
		margin: 0;
		color: var(--gold);
	}

	.wizard-preview-text {
		margin: 0;
		color: var(--text);
		white-space: pre-wrap;
		overflow-wrap: anywhere;
	}
</style>
