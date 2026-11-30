<!-- One operator decision: approve, reject or take down. Reject and take down
     require a reason; the server's error code becomes a localised sentence. -->
<script lang="ts">
	import Modal from "$components/common/Modal.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import {
		MODERATION_REASON_MAX_BYTES,
		isReasonValid,
		moderationFailureMessage,
		normaliseReason,
		reasonBytes
	} from "$lib/workshop/moderationFormat";
	import type {
		ModerationActionReply,
		ModerationFailure,
		ModerationResult
	} from "$stores/workshopModerationStore.svelte";

	let {
		open = $bindable(false),
		kind,
		itemName,
		onsubmit,
		ondone
	}: {
		open?: boolean;
		kind: "approve" | "reject" | "takedown";
		itemName: string;
		onsubmit: (reason: string) => Promise<ModerationResult<ModerationActionReply>>;
		ondone: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const needsReason = $derived(kind !== "approve");
	const title = $derived(
		kind === "approve"
			? m.workshop_mod_approve_title({}, { locale })
			: kind === "reject"
				? m.workshop_mod_reject_title({}, { locale })
				: m.workshop_mod_takedown_title({}, { locale })
	);
	const body = $derived(
		kind === "approve"
			? m.workshop_mod_approve_body({}, { locale })
			: kind === "reject"
				? m.workshop_mod_reject_body({}, { locale })
				: m.workshop_mod_takedown_body({}, { locale })
	);
	const confirmLabel = $derived(
		kind === "approve"
			? m.workshop_mod_approve({}, { locale })
			: kind === "reject"
				? m.workshop_mod_reject({}, { locale })
				: m.workshop_mod_takedown({}, { locale })
	);
	const reasonLabel = $derived(
		kind === "takedown"
			? m.workshop_mod_takedown_reason_label({}, { locale })
			: m.workshop_mod_reject_reason_label({}, { locale })
	);

	let reason = $state("");
	let pending = $state(false);
	let failure = $state<ModerationFailure | null>(null);
	let validation = $state<"required" | "too_long" | null>(null);

	const reasonCount = $derived(reasonBytes(reason));

	function reset(): void {
		reason = "";
		failure = null;
		validation = null;
	}

	function close(): void {
		if (pending) return;
		open = false;
		reset();
	}

	async function submit(): Promise<void> {
		if (pending) return;
		validation = null;
		failure = null;

		const value = needsReason ? normaliseReason(reason) : "";
		if (needsReason && value === "") {
			validation = "required";
			return;
		}
		if (needsReason && !isReasonValid(value)) {
			validation = "too_long";
			return;
		}

		pending = true;
		const result = await onsubmit(value);
		pending = false;
		if (result.ok) {
			open = false;
			reset();
			ondone();
			return;
		}
		failure = result;
	}
</script>

<Modal
	bind:open
	onclose={close}
	ariaLabel={title}
	contentClass="workshop-mod-dialog"
	dismissible={!pending}
>
	<h2 class="workshop-mod-dialog-title">{title}</h2>
	<p class="workshop-mod-dialog-item font-tiny">{itemName}</p>
	<p class="workshop-mod-dialog-body">{body}</p>

	{#if needsReason}
		<label class="workshop-mod-dialog-field">
			<span class="workshop-mod-dialog-label font-tiny">{reasonLabel}</span>
			<textarea
				class="workshop-mod-dialog-reason font-tiny"
				bind:value={reason}
				rows="4"
				disabled={pending}
				aria-invalid={validation !== null || failure !== null}
				aria-describedby="workshop-mod-reason-help"></textarea>
		</label>
		<p class="workshop-mod-dialog-help font-tiny" id="workshop-mod-reason-help">
			{m.workshop_mod_reason_counter(
				{ count: reasonCount, max: MODERATION_REASON_MAX_BYTES },
				{ locale }
			)}
		</p>
	{/if}

	{#if validation === "required"}
		<p class="workshop-mod-dialog-error" role="alert">
			{m.workshop_mod_reason_required({}, { locale })}
		</p>
	{:else if validation === "too_long"}
		<p class="workshop-mod-dialog-error" role="alert">
			{m.workshop_mod_reason_too_long({ max: MODERATION_REASON_MAX_BYTES }, { locale })}
		</p>
	{:else if failure}
		<p class="workshop-mod-dialog-error" role="alert">
			{moderationFailureMessage(failure.code, locale)}
		</p>
	{/if}

	<div class="workshop-mod-dialog-actions">
		<button
			type="button"
			class={kind === "approve" ? "btn" : "btn-danger"}
			disabled={pending}
			aria-busy={pending}
			onclick={submit}
		>
			{pending ? m.workshop_mod_sending({}, { locale }) : confirmLabel}
		</button>
		<button type="button" class="btn-secondary" disabled={pending} onclick={close}>
			{m.workshop_mod_cancel({}, { locale })}
		</button>
	</div>
</Modal>

<style>
	.workshop-mod-dialog-title {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.2rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-mod-dialog-item {
		margin: 0 0 var(--space-2);
		color: var(--gold);
		overflow-wrap: anywhere;
	}

	.workshop-mod-dialog-body {
		margin: 0 1.5rem var(--space-3) 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.workshop-mod-dialog-field {
		display: flex;
		flex-direction: column;
		gap: 0.25rem;
		margin-bottom: var(--space-1);
	}

	.workshop-mod-dialog-label {
		color: var(--text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.workshop-mod-dialog-reason {
		width: 100%;
		min-width: 0;
		padding: 0.45rem 0.55rem;
		border: 1px solid var(--surface-deep);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
		resize: vertical;
	}

	.workshop-mod-dialog-help {
		margin: 0 0 var(--space-2);
		color: var(--text);
		text-align: right;
	}

	.workshop-mod-dialog-error {
		margin: 0 0 var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.workshop-mod-dialog-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin-top: var(--space-3);
	}

	.workshop-mod-dialog-actions .btn,
	.workshop-mod-dialog-actions .btn-secondary,
	.workshop-mod-dialog-actions .btn-danger {
		min-height: 44px;
	}
</style>
