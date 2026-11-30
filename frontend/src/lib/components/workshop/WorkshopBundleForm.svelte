<!-- The one upload form: pick a .json bundle, see its name and size, send it as
     opaque bytes with a fresh X-Request-Id, and watch the browser's own upload
     progress. The same form serves a first upload and a new version. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import {
		newRequestId,
		storeWorkshop,
		type WorkshopFailure,
		type WorkshopMod,
		type WorkshopUploadProgress
	} from "$stores/workshopStore.svelte";
	import { formatBundleBytes } from "$lib/workshop/workshopFormat";

	let {
		modId = null,
		note = "",
		ondone,
		oncancel = null
	}: {
		/** The mod a new version belongs to; null uploads a first version. */
		modId?: string | null;
		/** An extra warning above the picker, such as the public-draft rule. */
		note?: string;
		ondone: (mod: WorkshopMod) => void;
		oncancel?: (() => void) | null;
	} = $props();

	const locale = $derived(storeI18n.locale);

	let file = $state<File | null>(null);
	let requestId = $state("");
	let progress = $state<WorkshopUploadProgress | null>(null);
	let pending = $state(false);
	let failure = $state<WorkshopFailure | null>(null);

	function choose(event: Event): void {
		const input = event.currentTarget as HTMLInputElement;
		file = input.files?.[0] ?? null;
		failure = null;
		progress = null;
		requestId = "";
	}

	/** The server's own code, in the viewer's language. */
	function failureText(code: string): string {
		switch (code) {
			case "bad_json":
				return m.workshop_error_bad_json({}, { locale });
			case "request_id":
				return m.workshop_error_request_id({}, { locale });
			case "exists":
				return m.workshop_error_exists({}, { locale });
			case "official_id":
				return m.workshop_error_official_id({}, { locale });
			case "mod_id_mismatch":
				return m.workshop_error_mod_id_mismatch({}, { locale });
			case "quota":
				return m.workshop_error_quota({}, { locale });
			case "invalid_bundle":
			case "invalid_art":
				return m.workshop_error_invalid_bundle({}, { locale });
			case "unauthorized":
				return m.workshop_error_unauthorized({}, { locale });
			case "guest":
			case "forbidden":
				return m.workshop_error_guest({}, { locale });
			case "unavailable":
				return m.workshop_error_unavailable({}, { locale });
			case "storage":
				return m.workshop_error_storage({}, { locale });
			case "not_found":
				return m.workshop_error_not_found({}, { locale });
			default:
				return m.workshop_error_network({}, { locale });
		}
	}

	async function send(): Promise<void> {
		if (!file || pending) return;

		// INFO: every attempt gets its own idempotency key.
		requestId = newRequestId();
		pending = true;
		failure = null;
		progress = { loaded: 0, total: file.size, percent: 0 };

		const result =
			modId === null
				? await storeWorkshop.uploadWorkshopMod(file, requestId, (value) => (progress = value))
				: await storeWorkshop.uploadWorkshopVersion(modId, file, requestId, (value) => {
						progress = value;
					});

		pending = false;
		if (result.ok) {
			progress = { loaded: file.size, total: file.size, percent: 100 };
			ondone(result.data);
			return;
		}
		failure = result;
	}
</script>

<div class="workshop-upload">
	{#if note}
		<p class="workshop-note">{note}</p>
	{/if}

	<label class="workshop-picker pixel-bordered">
		<input
			class="workshop-file-input"
			type="file"
			accept=".json,application/json"
			disabled={pending}
			onchange={choose}
		/>
		<i class="pia pixelart-icons-font-upload" aria-hidden="true"></i>
		<span class="workshop-picker-label"
			>{file ? file.name : m.workshop_upload_no_file({}, { locale })}</span
		>
		{#if file}
			<span class="workshop-picker-size">{formatBundleBytes(file.size)}</span>
		{/if}
	</label>

	<p class="workshop-hint font-tiny">{m.workshop_upload_hint({}, { locale })}</p>

	{#if requestId}
		<p class="workshop-request font-tiny">
			{m.workshop_upload_request_id({}, { locale })}: <code>{requestId}</code>
		</p>
	{/if}

	{#if progress}
		<div class="workshop-progress">
			<div
				class="workshop-progress-track"
				role="progressbar"
				aria-label={m.workshop_upload_progress({}, { locale })}
				aria-valuemin="0"
				aria-valuemax="100"
				aria-valuenow={progress.percent}
			>
				<span class="workshop-progress-fill" style:width="{progress.percent}%"></span>
			</div>
			<p class="workshop-progress-text font-tiny" aria-live="polite">
				{progress.percent}% · {formatBundleBytes(progress.loaded)} / {formatBundleBytes(
					progress.total
				)}
			</p>
		</div>
	{/if}

	{#if pending}
		<p class="workshop-pending font-tiny" aria-live="polite">
			{m.workshop_upload_sending({}, { locale })}
		</p>
	{/if}

	{#if failure}
		<div class="workshop-errors pixel-bordered" role="alert">
			<p class="workshop-error-title">{failureText(failure.code)}</p>
			{#if failure.detail}
				<p class="workshop-error-detail font-tiny">
					{m.workshop_error_detail({}, { locale })}: {failure.detail}
				</p>
			{/if}
		</div>
	{/if}

	<div class="workshop-upload-actions">
		<button
			type="button"
			class="btn"
			disabled={!file || pending}
			aria-busy={pending}
			onclick={send}
		>
			{pending ? m.workshop_upload_sending({}, { locale }) : m.workshop_upload_send({}, { locale })}
		</button>
		{#if oncancel}
			<button type="button" class="btn-secondary" disabled={pending} onclick={oncancel}>
				{m.workshop_upload_cancel({}, { locale })}
			</button>
		{/if}
	</div>
</div>

<style>
	.workshop-upload {
		display: flex;
		flex-direction: column;
		gap: 0.75rem;
		max-width: 40rem;
	}

	.workshop-note {
		margin: 0;
		padding: var(--space-2) var(--space-3);
		border-left: 3px solid var(--gold);
		background: var(--surface-deep);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--gold);
	}

	.workshop-picker {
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

	.workshop-picker:hover,
	.workshop-picker:focus-within {
		--pc-border: var(--accent);
	}

	.workshop-file-input {
		position: absolute;
		width: 1px;
		height: 1px;
		overflow: hidden;
		opacity: 0;
	}

	.workshop-picker-label {
		min-width: 0;
		font-family: var(--pypx);
		font-weight: 800;
		overflow-wrap: anywhere;
	}

	.workshop-picker-size {
		font-family: var(--tiny);
		color: var(--text);
	}

	.workshop-hint,
	.workshop-request,
	.workshop-pending,
	.workshop-progress-text {
		margin: 0;
		color: var(--text);
	}

	.workshop-request code {
		font-family: var(--monogram);
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-progress {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
	}

	.workshop-progress-track {
		width: 100%;
		height: 14px;
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.workshop-progress-fill {
		display: block;
		height: 100%;
		background: var(--accent);
		transition: width 0.1s linear;
	}

	.workshop-errors {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
	}

	.workshop-error-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--danger);
	}

	.workshop-error-detail {
		margin: 0;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-upload-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}
</style>
