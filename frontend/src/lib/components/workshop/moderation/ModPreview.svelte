<!-- The preview of the selected queue item: identity, the description as plain
     text, the capsule, the bundle size and the version history, with the three
     operator actions. Nothing here reads HTML from the bundle. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopCapsule from "$components/workshop/WorkshopCapsule.svelte";
	import WorkshopPanel from "$components/workshop/WorkshopPanel.svelte";
	import { formatBundleBytes, formatWorkshopTime } from "$lib/workshop/workshopFormat";
	import {
		hasPendingVersion,
		hasPublishedVersion,
		moderationStatusLabel
	} from "$lib/workshop/moderationFormat";
	import type { ModerationPreview } from "$stores/workshopModerationStore.svelte";

	let {
		preview,
		status,
		onretry,
		onapprove,
		onreject,
		ontakedown
	}: {
		preview: ModerationPreview | null;
		status: "idle" | "loading" | "ready" | "error" | "not_found";
		onretry: () => void;
		onapprove: () => void;
		onreject: () => void;
		ontakedown: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const canDecide = $derived(preview !== null && hasPendingVersion(preview));
	const canTakeDown = $derived(preview !== null && hasPublishedVersion(preview));
</script>

<section class="workshop-mod-preview" aria-labelledby="workshop-mod-preview-title">
	<h3 class="workshop-mod-preview-title" id="workshop-mod-preview-title">
		{m.workshop_mod_preview_title({}, { locale })}
	</h3>

	{#if status === "idle"}
		<p class="workshop-mod-muted font-tiny">{m.workshop_mod_preview_empty({}, { locale })}</p>
	{:else if status === "loading"}
		<WorkshopPanel title={m.workshop_mod_preview_loading({}, { locale })}>
			<div class="workshop-mod-loading-bar" aria-hidden="true"></div>
		</WorkshopPanel>
	{:else if status === "not_found"}
		<WorkshopPanel
			title={m.workshop_mod_preview_gone_title({}, { locale })}
			body={m.workshop_mod_preview_gone_body({}, { locale })}
		>
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={onretry}>
					{m.workshop_mod_retry({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else if status === "error" || !preview}
		<WorkshopPanel title={m.workshop_mod_preview_error({}, { locale })} tone="danger">
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={onretry}>
					{m.workshop_mod_retry({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else}
		<header class="workshop-mod-preview-head">
			<span class="workshop-mod-preview-thumb">
				<WorkshopCapsule modId={preview.mod_id} name={preview.name} url={preview.art_url} />
			</span>
			<div class="workshop-mod-preview-identity">
				<p class="workshop-mod-preview-name">{preview.name}</p>
				{#if preview.author}
					<p class="workshop-mod-muted font-tiny">
						{m.workshop_card_by({ author: preview.author }, { locale })}
					</p>
				{/if}
				<p class="workshop-mod-preview-id font-tiny">{preview.mod_id}</p>
				<span class="workshop-mod-status pixel-bordered" data-tone={preview.status}>
					{moderationStatusLabel(preview.status, locale)}
				</span>
			</div>
		</header>

		<dl class="workshop-mod-facts">
			<div class="workshop-mod-fact">
				<dt>{m.workshop_version({}, { locale })}</dt>
				<dd>{preview.version}</dd>
			</div>
			<div class="workshop-mod-fact">
				<dt>{m.workshop_mod_bundle_size({}, { locale })}</dt>
				<dd>{formatBundleBytes(preview.bundle_bytes)}</dd>
			</div>
			<div class="workshop-mod-fact">
				<dt>{m.workshop_updated({}, { locale })}</dt>
				<dd>{formatWorkshopTime(preview.updated_s, locale)}</dd>
			</div>
		</dl>

		<section class="workshop-mod-section">
			<h4>{m.workshop_mod_description({}, { locale })}</h4>
			{#if preview.description.trim() === ""}
				<p class="workshop-mod-muted font-tiny">{m.workshop_mod_no_description({}, { locale })}</p>
			{:else}
				<p class="workshop-mod-description">{preview.description}</p>
			{/if}
		</section>

		<section class="workshop-mod-section">
			<h4>{m.workshop_mod_art({}, { locale })}</h4>
			{#if !preview.art_available && !preview.art_url}
				<p class="workshop-mod-muted font-tiny">{m.workshop_mod_no_art({}, { locale })}</p>
			{:else}
				<p class="workshop-mod-availability font-tiny">
					{m.workshop_mod_art_available({}, { locale })}
				</p>
			{/if}
		</section>

		<section class="workshop-mod-section">
			<h4>{m.workshop_mod_versions({}, { locale })}</h4>
			{#if preview.versions.length === 0}
				<p class="workshop-mod-muted font-tiny">{m.workshop_mod_no_versions({}, { locale })}</p>
			{:else}
				<ol class="workshop-mod-versions">
					{#each preview.versions as version (version.version)}
						<li class="workshop-mod-version pixel-bordered">
							<span class="workshop-mod-version-name">{version.version}</span>
							<span class="workshop-mod-status" data-tone={version.status}>
								{moderationStatusLabel(version.status, locale)}
							</span>
							<span class="workshop-mod-version-meta font-tiny">
								{formatBundleBytes(version.bundle_bytes)} ·
								{formatWorkshopTime(version.created_s, locale)}
							</span>
						</li>
					{/each}
				</ol>
			{/if}
		</section>

		<div class="workshop-mod-actions">
			{#if canDecide}
				<button type="button" class="btn" onclick={onapprove}>
					<i class="pia pixelart-icons-font-check" aria-hidden="true"></i>
					{m.workshop_mod_approve({}, { locale })}
				</button>
				<button type="button" class="btn-secondary" onclick={onreject}>
					{m.workshop_mod_reject({}, { locale })}
				</button>
			{/if}
			{#if canTakeDown}
				<button type="button" class="btn-danger" onclick={ontakedown}>
					{m.workshop_mod_takedown({}, { locale })}
				</button>
			{/if}
		</div>
	{/if}
</section>

<style>
	.workshop-mod-preview {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
		padding: var(--space-3);
		background: var(--surface-deep);
		border: 1px solid var(--border);
	}

	.workshop-mod-preview-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-mod-preview-head {
		display: flex;
		gap: var(--space-3);
		align-items: flex-start;
		min-width: 0;
	}

	.workshop-mod-preview-thumb {
		flex: 0 0 96px;
		width: 96px;
		min-width: 0;
		overflow: hidden;
	}

	.workshop-mod-preview-identity {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.workshop-mod-preview-name {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-mod-preview-id {
		margin: 0;
		opacity: 0.7;
		overflow-wrap: anywhere;
	}

	.workshop-mod-status {
		display: inline-flex;
		align-self: flex-start;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface);
		--pc-border: var(--border);
		color: var(--text);
	}

	.workshop-mod-status[data-tone="pending"] {
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.workshop-mod-status[data-tone="published"] {
		--pc-border: var(--accent);
		color: var(--accent);
	}

	.workshop-mod-status[data-tone="rejected"],
	.workshop-mod-status[data-tone="taken_down"] {
		--pc-border: var(--danger);
		color: var(--danger);
	}

	.workshop-mod-facts {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(8rem, 1fr));
		gap: var(--space-2);
		margin: 0;
	}

	.workshop-mod-fact {
		display: flex;
		flex-direction: column;
		gap: 0.15rem;
		min-width: 0;
	}

	.workshop-mod-fact dt {
		font-family: var(--tiny);
		font-size: 0.72rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
	}

	.workshop-mod-fact dd {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-mod-section {
		display: flex;
		flex-direction: column;
		gap: var(--space-1);
		min-width: 0;
	}

	.workshop-mod-section h4 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.8rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-mod-description {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		line-height: 1.5;
		color: var(--text);
		white-space: pre-wrap;
		overflow-wrap: anywhere;
	}

	.workshop-mod-versions {
		display: flex;
		flex-direction: column;
		gap: 0.4rem;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-mod-version {
		display: grid;
		grid-template-columns: minmax(0, 1fr) auto;
		gap: 0.15rem var(--space-2);
		padding: var(--space-2);
		--pc-fill: var(--surface);
		--pc-border: var(--border);
	}

	.workshop-mod-version-name {
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-mod-version-meta {
		grid-column: 1 / -1;
		color: var(--text);
	}

	.workshop-mod-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.workshop-mod-actions .btn,
	.workshop-mod-actions .btn-secondary,
	.workshop-mod-actions .btn-danger {
		display: inline-flex;
		align-items: center;
		gap: var(--space-2);
		min-height: 44px;
	}

	.workshop-mod-muted {
		margin: 0;
		color: var(--text);
	}

	.workshop-mod-availability {
		margin: 0;
		color: var(--accent);
	}

	.workshop-mod-success {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--accent);
	}

	.workshop-mod-loading-bar {
		width: 100%;
		height: 6px;
		background: repeating-linear-gradient(90deg, var(--accent) 0 8px, var(--surface) 8px 16px);
		animation: workshop-mod-loading 1s steps(8, end) infinite;
	}

	@keyframes workshop-mod-loading {
		to {
			background-position: 16px 0;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.workshop-mod-loading-bar {
			animation: none;
		}
	}
</style>
