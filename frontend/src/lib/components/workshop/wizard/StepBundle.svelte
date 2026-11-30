<!-- Step 1: choose the bundle and read it for the preview. The file is kept on
     every failure, so a rejected bundle is one retry away, not a re-pick. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { formatBundleBytes } from "$lib/workshop/workshopFormat";
	import type { WizardBundleErrorCode, WizardBundlePreview } from "$lib/workshop/wizardBundle";

	let {
		file,
		state,
		error,
		preview,
		disabled = false,
		onchoose
	}: {
		file: File | null;
		state: "empty" | "reading" | "invalid" | "ready";
		error: WizardBundleErrorCode | null;
		preview: WizardBundlePreview | null;
		disabled?: boolean;
		onchoose: (file: File | null) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	function choose(event: Event): void {
		const input = event.currentTarget as HTMLInputElement;
		const chosen = input.files?.[0] ?? null;
		// INFO: clearing the input lets the author pick the same file again.
		input.value = "";
		onchoose(chosen);
	}

	function errorText(code: WizardBundleErrorCode): string {
		switch (code) {
			case "too_large":
				return m.workshop_wizard_bundle_error_too_large({}, { locale });
			case "not_bundle":
				return m.workshop_wizard_bundle_error_not_bundle({}, { locale });
			case "no_manifest":
				return m.workshop_wizard_bundle_error_no_manifest({}, { locale });
			default:
				return m.workshop_wizard_bundle_error_not_json({}, { locale });
		}
	}
</script>

<div class="wizard-step wizard-bundle">
	<label class="wizard-picker pixel-bordered">
		<input
			class="wizard-file-input"
			type="file"
			accept=".json,application/json"
			{disabled}
			onchange={choose}
		/>
		<i class="pia pixelart-icons-font-upload" aria-hidden="true"></i>
		<span class="wizard-picker-name"
			>{file ? file.name : m.workshop_upload_no_file({}, { locale })}</span
		>
		{#if file}
			<span class="font-tiny wizard-picker-size">{formatBundleBytes(file.size)}</span>
		{/if}
	</label>

	<p class="wizard-hint font-tiny">{m.workshop_upload_hint({}, { locale })}</p>

	{#if state === "reading"}
		<p class="wizard-status font-tiny" role="status" aria-live="polite">
			{m.workshop_wizard_bundle_reading({}, { locale })}
		</p>
	{:else if state === "invalid" && error}
		<div class="wizard-error pixel-bordered" role="alert">
			<p class="wizard-error-title">{errorText(error)}</p>
			<p class="wizard-error-body font-tiny">
				{m.workshop_wizard_bundle_keep_file({}, { locale })}
			</p>
		</div>
	{:else if state === "ready" && preview}
		<dl class="wizard-facts">
			<div>
				<dt class="font-tiny">{m.workshop_wizard_fact_mod_id({}, { locale })}</dt>
				<dd class="font-tiny">{preview.modId}</dd>
			</div>
			<div>
				<dt class="font-tiny">{m.workshop_version({}, { locale })}</dt>
				<dd class="font-tiny">{preview.version}</dd>
			</div>
			<div>
				<dt class="font-tiny">{m.workshop_wizard_fact_files({}, { locale })}</dt>
				<dd class="font-tiny">{preview.fileCount}</dd>
			</div>
			<div>
				<dt class="font-tiny">{m.workshop_size({}, { locale })}</dt>
				<dd class="font-tiny">{formatBundleBytes(preview.bytes)}</dd>
			</div>
		</dl>
		<p class="wizard-status font-tiny" role="status">
			{m.workshop_wizard_bundle_ready({}, { locale })}
		</p>
	{/if}
</div>

<style>
	.wizard-step {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.wizard-picker {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-3);
		min-height: 56px;
		padding: var(--space-3);
		color: var(--text-h);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.wizard-picker:hover,
	.wizard-picker:focus-within {
		--pc-border: var(--accent);
	}

	.wizard-file-input {
		position: absolute;
		width: 1px;
		height: 1px;
		overflow: hidden;
		opacity: 0;
	}

	.wizard-picker-name {
		min-width: 0;
		font-family: var(--pypx);
		font-weight: 800;
		overflow-wrap: anywhere;
	}

	.wizard-picker-size {
		color: var(--text);
	}

	.wizard-hint,
	.wizard-status {
		margin: 0;
		color: var(--text);
	}

	.wizard-error {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
	}

	.wizard-error-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--danger);
	}

	.wizard-error-body {
		margin: 0;
		color: var(--text-h);
	}

	.wizard-facts {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(8rem, 1fr));
		gap: var(--space-2);
		margin: 0;
		padding: var(--space-3);
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.wizard-facts dt {
		margin: 0;
		color: var(--text);
	}

	.wizard-facts dd {
		margin: 0;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}
</style>
