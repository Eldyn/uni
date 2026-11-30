<!-- Step 5: everything about to be sent, then the send itself with its visible
     upload progress and the server's checking phase. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { formatBundleBytes } from "$lib/workshop/workshopFormat";
	import {
		MAX_GALLERY_PICTURES,
		type WizardBundlePreview,
		type WizardIdentity
	} from "$lib/workshop/wizardBundle";
	import type { WorkshopUploadProgress, WorkshopVisibility } from "$stores/workshopStore.svelte";

	let {
		file,
		preview,
		draft,
		visibility,
		names,
		progress,
		phase,
		elapsed
	}: {
		file: File | null;
		preview: WizardBundlePreview | null;
		draft: WizardIdentity;
		visibility: WorkshopVisibility;
		names: string[];
		progress: WorkshopUploadProgress | null;
		phase: "idle" | "uploading" | "checking" | "access";
		elapsed: number;
	} = $props();

	const locale = $derived(storeI18n.locale);

	function visibilityLabel(value: WorkshopVisibility): string {
		switch (value) {
			case "public":
				return m.workshop_visibility_public({}, { locale });
			case "friends":
				return m.workshop_visibility_friends({}, { locale });
			case "whitelist":
				return m.workshop_visibility_whitelist({}, { locale });
			default:
				return m.workshop_visibility_private({}, { locale });
		}
	}
</script>

<div class="wizard-step wizard-review">
	<p class="wizard-hint font-tiny">{m.workshop_wizard_review_hint({}, { locale })}</p>

	<dl class="wizard-review">
		<div>
			<dt class="font-tiny">{m.workshop_wizard_review_file({}, { locale })}</dt>
			<dd class="font-tiny">
				{file ? `${file.name} · ${formatBundleBytes(file.size)}` : "—"}
				{#if preview}
					<span class="wizard-review-id">{preview.modId} · {preview.version}</span>
				{/if}
			</dd>
		</div>
		<div>
			<dt class="font-tiny">{m.workshop_wizard_review_identity({}, { locale })}</dt>
			<dd class="font-tiny">
				<span class="wizard-review-name">{draft.name || preview?.modId || "—"}</span>
				{#if draft.credits}<span>{draft.credits}</span>{/if}
			</dd>
		</div>
		<div>
			<dt class="font-tiny">{m.workshop_wizard_review_art({}, { locale })}</dt>
			<dd class="font-tiny">
				{preview?.capsule
					? m.workshop_wizard_capsule_custom({}, { locale })
					: m.workshop_wizard_capsule_generated({}, { locale })}
				·
				{m.workshop_wizard_art_count(
					{ count: preview?.gallery.length ?? 0, max: MAX_GALLERY_PICTURES },
					{ locale }
				)}
			</dd>
		</div>
		<div>
			<dt class="font-tiny">{m.workshop_wizard_review_access({}, { locale })}</dt>
			<dd class="font-tiny">
				{visibilityLabel(visibility)}
				{#if names.length > 0}<span class="wizard-review-names">{names.join(", ")}</span>{/if}
			</dd>
		</div>
	</dl>

	{#if phase === "uploading" && progress}
		<div class="wizard-progress">
			<div
				class="wizard-progress-track"
				role="progressbar"
				aria-label={m.workshop_upload_progress({}, { locale })}
				aria-valuemin="0"
				aria-valuemax="100"
				aria-valuenow={progress.percent}
			>
				<span class="wizard-progress-fill" style:width="{progress.percent}%"></span>
			</div>
			<p class="wizard-hint font-tiny" aria-live="polite">
				{progress.percent}% · {formatBundleBytes(progress.loaded)} / {formatBundleBytes(
					progress.total
				)}
			</p>
		</div>
	{:else if phase === "checking"}
		<p class="wizard-waiting font-tiny" role="status" aria-live="polite">
			{m.workshop_wizard_checking({ seconds: elapsed }, { locale })}
		</p>
	{:else if phase === "access"}
		<p class="wizard-waiting font-tiny" role="status" aria-live="polite">
			{m.workshop_wizard_saving_access({}, { locale })}
		</p>
	{/if}

	<p class="wizard-hint font-tiny">{m.workshop_wizard_review_change_later({}, { locale })}</p>
</div>

<style>
	.wizard-step {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.wizard-hint {
		margin: 0;
		color: var(--text);
	}

	.wizard-review {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		margin: 0;
		padding: var(--space-3);
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.wizard-review div {
		display: flex;
		flex-direction: column;
		gap: 0.15rem;
		min-width: 0;
	}

	.wizard-review dt {
		margin: 0;
		color: var(--text);
		text-transform: uppercase;
		letter-spacing: 0.06em;
	}

	.wizard-review dd {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.wizard-review-id {
		color: var(--text);
	}

	.wizard-review-name {
		font-family: var(--pypx);
		font-weight: 800;
	}

	.wizard-review-names {
		color: var(--accent);
	}

	.wizard-progress {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
	}

	.wizard-progress-track {
		width: 100%;
		height: 14px;
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.wizard-progress-fill {
		display: block;
		height: 100%;
		background: var(--accent);
		transition: width 0.1s linear;
	}

	.wizard-waiting {
		margin: 0;
		color: var(--gold);
	}

	@media (prefers-reduced-motion: reduce) {
		.wizard-progress-fill {
			transition: none;
		}
	}
</style>
