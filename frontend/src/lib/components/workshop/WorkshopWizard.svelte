<!-- The five-step Workshop upload wizard: bundle, identity, art, access and
     review. Back and next keep every choice; a refusal jumps to the step it
     belongs to and keeps the chosen file. -->
<script lang="ts">
	import { tick } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import {
		newRequestId,
		storeWorkshop,
		type WorkshopMod,
		type WorkshopUploadProgress,
		type WorkshopVisibility
	} from "$stores/workshopStore.svelte";
	import {
		readBundlePreview,
		type WizardBundleErrorCode,
		type WizardBundlePreview,
		type WizardIdentity
	} from "$lib/workshop/wizardBundle";
	import { inspectBundleArt, type ArtCheck } from "$lib/workshop/wizardArt";
	import {
		DEFAULT_WIZARD_VISIBILITY,
		WIZARD_STEPS,
		canEnterStep,
		nextStep,
		needsWhitelist,
		previousStep,
		stepForFailure,
		type WizardStepId
	} from "$lib/workshop/wizardModel";
	import { failureMessageKey, type WizardFailureMessageKey } from "$lib/workshop/wizardErrors";
	import StepBundle from "$components/workshop/wizard/StepBundle.svelte";
	import StepIdentity from "$components/workshop/wizard/StepIdentity.svelte";
	import StepArt from "$components/workshop/wizard/StepArt.svelte";
	import StepAccess from "$components/workshop/wizard/StepAccess.svelte";
	import StepReview from "$components/workshop/wizard/StepReview.svelte";

	let {
		modId = null,
		note = "",
		ondone,
		oncancel
	}: {
		/** The mod a new version belongs to; null uploads a first version. */
		modId?: string | null;
		/** An extra warning above the stepper, such as the public-draft rule. */
		note?: string;
		ondone: (mod: WorkshopMod) => void;
		oncancel: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	let step = $state<WizardStepId>("bundle");
	let file = $state<File | null>(null);
	let parseState = $state<"empty" | "reading" | "invalid" | "ready">("empty");
	let parseError = $state<WizardBundleErrorCode | null>(null);
	let preview = $state<WizardBundlePreview | null>(null);
	let identity = $state<WizardIdentity | null>(null);
	let visibility = $state<WorkshopVisibility>(DEFAULT_WIZARD_VISIBILITY);
	let names = $state<string[]>([]);

	let pending = $state(false);
	let phase = $state<"idle" | "uploading" | "checking" | "access">("idle");
	let progress = $state<WorkshopUploadProgress | null>(null);
	let elapsed = $state(0);
	let failure = $state<{ code: string; detail: string; step: WizardStepId } | null>(null);
	let uploaded = $state<WorkshopMod | null>(null);
	let leaveOpen = $state(false);

	let capsuleUrl = $state<string | null>(null);
	let galleryUrls = $state<string[]>([]);
	let artChecks = $state<ArtCheck[]>([]);

	let stepHeading = $state<HTMLElement | null>(null);
	let chooseSeq = 0;
	let elapsedStarted = 0;

	const hasBundle = $derived(parseState === "ready" && preview !== null);
	const blocked = $derived(needsWhitelist(visibility) && names.length === 0 && hasBundle);
	const dirty = $derived(
		file !== null || names.length > 0 || visibility !== DEFAULT_WIZARD_VISIBILITY
	);

	function stepLabel(id: WizardStepId): string {
		switch (id) {
			case "bundle":
				return m.workshop_wizard_step_bundle({}, { locale });
			case "identity":
				return m.workshop_wizard_step_identity({}, { locale });
			case "art":
				return m.workshop_wizard_step_art({}, { locale });
			case "access":
				return m.workshop_wizard_step_access({}, { locale });
			default:
				return m.workshop_wizard_step_review({}, { locale });
		}
	}

	function failureText(code: string): string {
		const key: WizardFailureMessageKey = failureMessageKey(code);
		switch (key) {
			case "workshop_error_bad_json":
				return m.workshop_error_bad_json({}, { locale });
			case "workshop_error_request_id":
				return m.workshop_error_request_id({}, { locale });
			case "workshop_error_request_id_reused":
				return m.workshop_error_request_id_reused({}, { locale });
			case "workshop_error_exists":
				return m.workshop_error_exists({}, { locale });
			case "workshop_error_official_id":
				return m.workshop_error_official_id({}, { locale });
			case "workshop_error_mod_id_mismatch":
				return m.workshop_error_mod_id_mismatch({}, { locale });
			case "workshop_error_quota":
				return m.workshop_error_quota({}, { locale });
			case "workshop_error_invalid_bundle":
				return m.workshop_error_invalid_bundle({}, { locale });
			case "workshop_error_invalid_art":
				return m.workshop_error_invalid_art({}, { locale });
			case "workshop_error_too_many":
				return m.workshop_error_too_many({}, { locale });
			case "workshop_error_unauthorized":
				return m.workshop_error_unauthorized({}, { locale });
			case "workshop_error_guest":
				return m.workshop_error_guest({}, { locale });
			case "workshop_error_unavailable":
				return m.workshop_error_unavailable({}, { locale });
			case "workshop_error_storage":
				return m.workshop_error_storage({}, { locale });
			case "workshop_error_not_found":
				return m.workshop_error_not_found({}, { locale });
			case "workshop_error_network":
				return m.workshop_error_network({}, { locale });
			default:
				return m.workshop_error_server({}, { locale });
		}
	}

	function objectUrl(bytes: Uint8Array): string | null {
		if (typeof URL.createObjectURL !== "function") return null;
		try {
			return URL.createObjectURL(new Blob([bytes], { type: "image/png" }));
		} catch {
			return null;
		}
	}

	function releaseArt(): void {
		if (capsuleUrl && typeof URL.revokeObjectURL === "function") {
			URL.revokeObjectURL(capsuleUrl);
		}
		for (const url of galleryUrls) {
			if (typeof URL.revokeObjectURL === "function") URL.revokeObjectURL(url);
		}
		capsuleUrl = null;
		galleryUrls = [];
		artChecks = [];
	}

	function showArt(next: WizardBundlePreview): void {
		capsuleUrl = next.capsule ? objectUrl(next.capsule.bytes) : null;
		galleryUrls = next.gallery
			.map((art) => objectUrl(art.bytes))
			.filter((url): url is string => url !== null);
		artChecks = inspectBundleArt(next.capsule, next.gallery);
	}

	async function choose(next: File | null): Promise<void> {
		if (pending) return;
		const seq = ++chooseSeq;
		releaseArt();
		file = next;
		preview = null;
		identity = null;
		uploaded = null;
		failure = null;
		progress = null;
		phase = "idle";

		if (!next) {
			parseState = "empty";
			parseError = null;
			return;
		}

		parseState = "reading";
		parseError = null;
		const result = await readBundlePreview(next);
		if (seq !== chooseSeq) return;
		if (!result.ok) {
			parseState = "invalid";
			parseError = result.code;
			return;
		}
		preview = result.preview;
		identity = { ...result.preview.identity };
		showArt(result.preview);
		parseState = "ready";
	}

	function patchIdentity(patch: Partial<WizardIdentity>): void {
		if (!identity) return;
		identity = { ...identity, ...patch };
	}

	async function goTo(next: WizardStepId): Promise<void> {
		if (pending || !canEnterStep(next, hasBundle)) return;
		step = next;
		await tick();
		stepHeading?.focus();
	}

	function requestLeave(): void {
		if (pending) return;
		if (dirty) {
			leaveOpen = true;
			return;
		}
		oncancel();
	}

	function fail(code: string, detail: string): void {
		const target = stepForFailure(code);
		failure = { code, detail, step: target };
		if (target !== step) void goTo(target);
	}

	async function submit(): Promise<void> {
		if (!file || !preview || pending || blocked) return;

		pending = true;
		failure = null;
		progress = null;
		elapsed = 0;
		phase = "uploading";

		let mod = uploaded;
		if (!mod) {
			const requestId = newRequestId();
			const report = (value: WorkshopUploadProgress): void => {
				progress = value;
				if (value.percent >= 100) phase = "checking";
			};
			progress = { loaded: 0, total: file.size, percent: 0 };
			const result =
				modId === null
					? await storeWorkshop.uploadWorkshopMod(file, requestId, report)
					: await storeWorkshop.uploadWorkshopVersion(modId, file, requestId, report);
			if (!result.ok) {
				pending = false;
				phase = "idle";
				fail(result.code, result.detail);
				return;
			}
			mod = result.data;
			uploaded = mod;
		}

		phase = "access";
		if (visibility !== mod.visibility) {
			const changed = await storeWorkshop.setWorkshopVisibility(mod.mod_id, visibility);
			if (!changed.ok) {
				pending = false;
				phase = "idle";
				fail(changed.code, changed.detail);
				return;
			}
		}

		if (needsWhitelist(visibility)) {
			const access = await storeWorkshop.setWorkshopAccess(mod.mod_id, names);
			if (!access.ok) {
				pending = false;
				phase = "idle";
				fail(access.code, access.detail);
				return;
			}
		}

		pending = false;
		phase = "idle";
		ondone({ ...mod, visibility });
	}

	$effect(() => {
		if (phase !== "checking") return;
		elapsedStarted = Date.now();
		elapsed = 0;
		const timer = setInterval(() => {
			elapsed = Math.floor((Date.now() - elapsedStarted) / 1000);
		}, 1000);
		return () => clearInterval(timer);
	});

	$effect(() => {
		return () => releaseArt();
	});
</script>

<div class="wizard" data-step={step}>
	{#if note}
		<p class="wizard-note font-tiny">{note}</p>
	{/if}

	<nav class="wizard-steps" aria-label={m.workshop_wizard_steps({}, { locale })}>
		<ol>
			{#each WIZARD_STEPS as id, index (id)}
				<li>
					<button
						type="button"
						class="wizard-step-button"
						aria-current={step === id ? "step" : undefined}
						disabled={pending || !canEnterStep(id, hasBundle)}
						onclick={() => goTo(id)}
					>
						<span class="wizard-step-number" aria-hidden="true">{index + 1}</span>
						<span class="wizard-step-label">{stepLabel(id)}</span>
						{#if failure?.step === id}
							<span class="wizard-step-flag" aria-hidden="true"></span>
						{/if}
					</button>
				</li>
			{/each}
		</ol>
	</nav>

	<div class="wizard-head">
		<h3 class="wizard-heading" tabindex="-1" bind:this={stepHeading}>{stepLabel(step)}</h3>
		<p class="wizard-position font-tiny" aria-live="polite">
			{m.workshop_wizard_step_position(
				{ current: WIZARD_STEPS.indexOf(step) + 1, total: WIZARD_STEPS.length },
				{ locale }
			)}
		</p>
	</div>

	{#if failure}
		<div class="wizard-failure pixel-bordered" role="alert">
			<p class="wizard-failure-title">{failureText(failure.code)}</p>
			{#if failure.detail}
				<p class="wizard-failure-body font-tiny">
					{m.workshop_error_detail({}, { locale })}: {failure.detail}
				</p>
			{/if}
			<p class="wizard-failure-body font-tiny">
				{m.workshop_wizard_failure_step({}, { locale })}
			</p>
			<button
				type="button"
				class="btn-secondary"
				disabled={pending}
				aria-busy={pending}
				onclick={submit}
			>
				{pending
					? m.workshop_wizard_publishing({}, { locale })
					: m.workshop_wizard_failure_retry({}, { locale })}
			</button>
		</div>
	{/if}

	{#if step === "bundle"}
		<StepBundle
			{file}
			state={parseState}
			error={parseError}
			{preview}
			disabled={pending}
			onchoose={choose}
		/>
	{:else if step === "identity" && identity && preview}
		<StepIdentity
			draft={identity}
			modId={preview.modId}
			version={preview.version}
			needsIdentity={preview.needsIdentity}
			disabled={pending}
			onchange={patchIdentity}
		/>
	{:else if step === "art" && preview}
		<StepArt
			modId={preview.modId}
			name={identity?.name || preview.modId}
			{capsuleUrl}
			{galleryUrls}
			checks={artChecks}
		/>
	{:else if step === "access"}
		<StepAccess
			{visibility}
			{names}
			{pending}
			onvisibility={(value) => (visibility = value)}
			onnames={(value) => (names = value)}
		/>
	{:else if step === "review" && preview && identity}
		<StepReview
			{file}
			{preview}
			draft={identity}
			{visibility}
			{names}
			{progress}
			{phase}
			{elapsed}
		/>
	{/if}

	{#if leaveOpen}
		<div
			class="wizard-leave pixel-bordered"
			role="alertdialog"
			aria-labelledby="wizard-leave-title"
		>
			<p id="wizard-leave-title" class="wizard-leave-title">
				{m.workshop_wizard_leave_title({}, { locale })}
			</p>
			<p class="wizard-leave-body font-tiny">{m.workshop_wizard_leave_body({}, { locale })}</p>
			<div class="wizard-leave-actions">
				<button type="button" class="btn-danger" onclick={oncancel}>
					{m.workshop_wizard_leave_confirm({}, { locale })}
				</button>
				<button type="button" class="btn-secondary" onclick={() => (leaveOpen = false)}>
					{m.workshop_wizard_leave_cancel({}, { locale })}
				</button>
			</div>
		</div>
	{/if}

	<div class="wizard-actions">
		<button type="button" class="btn-secondary" disabled={pending} onclick={requestLeave}>
			{m.workshop_upload_cancel({}, { locale })}
		</button>
		{#if step !== "bundle"}
			<button
				type="button"
				class="btn-secondary"
				disabled={pending}
				onclick={() => goTo(previousStep(step))}
			>
				{m.workshop_wizard_back({}, { locale })}
			</button>
		{/if}
		{#if step === "review"}
			<button
				type="button"
				class="btn"
				disabled={pending || blocked}
				aria-busy={pending}
				onclick={submit}
			>
				{pending
					? m.workshop_wizard_publishing({}, { locale })
					: m.workshop_wizard_submit({}, { locale })}
			</button>
		{:else}
			<button
				type="button"
				class="btn"
				disabled={pending || !canEnterStep(nextStep(step), hasBundle)}
				onclick={() => goTo(nextStep(step))}
			>
				{m.workshop_wizard_next({}, { locale })}
			</button>
		{/if}
	</div>

	{#if step === "bundle" && !hasBundle}
		<p class="wizard-hint font-tiny">{m.workshop_wizard_need_bundle({}, { locale })}</p>
	{:else if step === "review" && blocked}
		<p class="wizard-hint font-tiny">{m.workshop_wizard_whitelist_need_one({}, { locale })}</p>
	{/if}
</div>

<style>
	.wizard {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
		max-width: 46rem;
	}

	.wizard-note {
		margin: 0;
		padding: var(--space-2) var(--space-3);
		border-left: 3px solid var(--gold);
		background: var(--surface-deep);
		color: var(--gold);
	}

	.wizard-steps ol {
		display: flex;
		gap: var(--space-2);
		margin: 0;
		padding: 0 0 var(--space-1);
		list-style: none;
		overflow-x: auto;
		scrollbar-width: thin;
	}

	.wizard-steps li {
		flex: 0 0 auto;
	}

	.wizard-step-button {
		position: relative;
		display: flex;
		align-items: center;
		gap: var(--space-2);
		min-height: 44px;
		padding: 0 var(--space-3);
		background: var(--surface-deep);
		border: 2px solid var(--border);
		color: var(--text);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.72rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		cursor: pointer;
	}

	.wizard-step-button:hover:not(:disabled),
	.wizard-step-button:focus-visible {
		border-color: var(--accent);
		color: var(--text-h);
	}

	.wizard-step-button[aria-current="step"] {
		border-color: var(--accent);
		color: var(--accent);
	}

	.wizard-step-button:disabled {
		opacity: 0.55;
		cursor: not-allowed;
	}

	.wizard-step-number {
		display: flex;
		align-items: center;
		justify-content: center;
		width: 1.5rem;
		height: 1.5rem;
		border: 1px solid currentColor;
		font-family: var(--tiny);
	}

	.wizard-step-flag {
		width: 0.5rem;
		height: 0.5rem;
		background: var(--danger);
	}

	.wizard-head {
		display: flex;
		flex-wrap: wrap;
		align-items: baseline;
		justify-content: space-between;
		gap: var(--space-2);
	}

	.wizard-heading {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.15rem;
		letter-spacing: 0.05em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.wizard-heading:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: 3px;
	}

	.wizard-position {
		margin: 0;
		color: var(--text);
	}

	.wizard-failure {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--danger);
	}

	.wizard-failure-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--danger);
	}

	.wizard-failure-body {
		margin: 0;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.wizard-failure button {
		align-self: flex-start;
	}

	.wizard-leave {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--gold);
	}

	.wizard-leave-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--gold);
	}

	.wizard-leave-body {
		margin: 0;
		color: var(--text-h);
	}

	.wizard-leave-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.wizard-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.wizard-hint {
		margin: 0;
		color: var(--text);
	}

	@media (max-width: 390px) {
		.wizard-actions {
			flex-direction: column;
		}

		.wizard-actions button {
			width: 100%;
		}

		.wizard-step-button {
			padding: 0 var(--space-2);
		}
	}
</style>
