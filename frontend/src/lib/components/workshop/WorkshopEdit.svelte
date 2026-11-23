<!-- The owner's edit screen: visibility, the whitelist, a new version and
     withdrawal. A public mod with new bytes returns to draft for review, so
     the new-version form says so before the upload starts. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopBadge from "$components/workshop/WorkshopBadge.svelte";
	import WorkshopBundleForm from "$components/workshop/WorkshopBundleForm.svelte";
	import WorkshopDeleteDialog from "$components/workshop/WorkshopDeleteDialog.svelte";
	import WorkshopPanel from "$components/workshop/WorkshopPanel.svelte";
	import WorkshopVisibilityPicker from "$components/workshop/WorkshopVisibilityPicker.svelte";
	import { formatBundleBytes } from "$lib/workshop/workshopFormat";
	import {
		storeWorkshop,
		type WorkshopFailure,
		type WorkshopModDetail,
		type WorkshopVisibility
	} from "$stores/workshopStore.svelte";

	let {
		modId,
		onback,
		ondeleted
	}: {
		modId: string;
		onback: () => void;
		ondeleted: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);

	type EditStatus =
		"loading" | "ready" | "error" | "unavailable" | "not_found" | "guest" | "unauthorized";

	let mod = $state<WorkshopModDetail | null>(null);
	let status = $state<EditStatus>("loading");

	let visibilityPending = $state(false);
	let visibilityError = $state("");
	let visibilitySaved = $state(false);

	let userIds = $state<number[]>([]);
	let idInput = $state("");
	let whitelistPending = $state(false);
	let whitelistError = $state("");
	let whitelistSaved = $state(false);

	let versionSaved = $state("");
	let confirmOpen = $state(false);

	function failureStatus(value: WorkshopFailure): EditStatus {
		if (value.code === "unavailable") return "unavailable";
		if (value.code === "not_found") return "not_found";
		if (value.code === "guest" || value.code === "forbidden") return "guest";
		if (value.code === "unauthorized") return "unauthorized";
		return "error";
	}

	async function load(): Promise<void> {
		status = "loading";
		const result = await storeWorkshop.getWorkshopMod(modId);
		if (result.ok) {
			mod = result.data;
			status = "ready";
			return;
		}
		mod = null;
		status = failureStatus(result);
	}

	$effect(() => {
		void modId;
		void load();
	});

	async function changeVisibility(next: WorkshopVisibility): Promise<void> {
		if (!mod || visibilityPending || next === mod.visibility) return;
		visibilityPending = true;
		visibilityError = "";
		visibilitySaved = false;
		const result = await storeWorkshop.setWorkshopVisibility(mod.mod_id, next);
		visibilityPending = false;
		if (!result.ok) {
			visibilityError =
				result.code === "unavailable"
					? m.workshop_error_unavailable({}, { locale })
					: m.workshop_edit_visibility_failed({}, { locale });
			return;
		}
		visibilitySaved = true;
		await load();
	}

	function addUserId(): void {
		const raw = idInput.trim();
		const parsed = Number(raw);
		if (raw === "" || !Number.isInteger(parsed) || parsed <= 0) {
			whitelistError = m.workshop_edit_whitelist_invalid({}, { locale });
			return;
		}
		whitelistError = "";
		whitelistSaved = false;
		if (!userIds.includes(parsed)) userIds = [...userIds, parsed];
		idInput = "";
	}

	function removeUserId(id: number): void {
		userIds = userIds.filter((value) => value !== id);
		whitelistSaved = false;
	}

	async function saveWhitelist(): Promise<void> {
		if (!mod || whitelistPending) return;
		whitelistPending = true;
		whitelistError = "";
		whitelistSaved = false;
		const result = await storeWorkshop.setWorkshopAccess(mod.mod_id, userIds);
		whitelistPending = false;
		if (!result.ok) {
			whitelistError =
				result.code === "unavailable"
					? m.workshop_error_unavailable({}, { locale })
					: result.detail || m.workshop_edit_whitelist_failed({}, { locale });
			return;
		}
		whitelistSaved = true;
	}

	function versionUploaded(): void {
		versionSaved = m.workshop_edit_new_version_saved({}, { locale });
		void load();
	}
</script>

<div class="workshop-edit">
	<button type="button" class="workshop-back font-tiny" onclick={onback}>
		<i class="pia pixelart-icons-font-arrow-left" aria-hidden="true"></i>
		{m.workshop_detail_back({}, { locale })}
	</button>

	{#if status === "loading"}
		<WorkshopPanel title={m.workshop_loading({}, { locale })} />
	{:else if status === "unavailable"}
		<WorkshopPanel
			title={m.workshop_unavailable_title({}, { locale })}
			body={m.workshop_unavailable_body({}, { locale })}
		/>
	{:else if status === "not_found"}
		<WorkshopPanel
			title={m.workshop_not_found_title({}, { locale })}
			body={m.workshop_not_found_body({}, { locale })}
		/>
	{:else if status === "guest"}
		<WorkshopPanel
			title={m.workshop_guest_title({}, { locale })}
			body={m.workshop_guest_body({}, { locale })}
		/>
	{:else if status === "unauthorized"}
		<WorkshopPanel
			title={m.workshop_unauthorized_title({}, { locale })}
			body={m.workshop_unauthorized_body({}, { locale })}
		/>
	{:else if status === "error"}
		<WorkshopPanel title={m.workshop_error({}, { locale })} tone="danger">
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={load}>
					{m.workshop_retry({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else if mod}
		{#if !mod.owned}
			<WorkshopPanel
				title={m.workshop_edit_not_owner_title({}, { locale })}
				body={m.workshop_edit_not_owner_body({}, { locale })}
				tone="danger"
			/>
		{:else}
			<header class="workshop-edit-head">
				<div>
					<h2>{m.workshop_edit_title({}, { locale })}</h2>
					<p class="workshop-edit-id font-tiny">{mod.mod_id}</p>
				</div>
				<div class="workshop-edit-badges">
					<WorkshopBadge status={mod.status} visibility={mod.visibility} />
					<span class="workshop-edit-version font-tiny"
						>{m.workshop_version_value({ version: mod.version }, { locale })} ·
						{formatBundleBytes(mod.bundle_bytes)}</span
					>
				</div>
			</header>

			<section class="workshop-edit-section">
				<h3>{m.workshop_edit_visibility({}, { locale })}</h3>
				<WorkshopVisibilityPicker
					value={mod.visibility}
					pending={visibilityPending}
					onselect={changeVisibility}
				/>
				{#if visibilityError}
					<p class="workshop-inline-error" role="alert">{visibilityError}</p>
				{/if}
				{#if visibilitySaved}
					<p class="workshop-inline-ok" role="status">
						{m.workshop_edit_visibility_saved({}, { locale })}
					</p>
				{/if}
			</section>

			<section class="workshop-edit-section">
				<h3>{m.workshop_edit_whitelist({}, { locale })}</h3>
				<p class="workshop-muted font-tiny">{m.workshop_edit_whitelist_hint({}, { locale })}</p>
				<div class="workshop-whitelist-add">
					<input
						class="workshop-control font-tiny"
						type="text"
						inputmode="numeric"
						bind:value={idInput}
						placeholder={m.workshop_edit_whitelist_placeholder({}, { locale })}
						aria-label={m.workshop_edit_whitelist_placeholder({}, { locale })}
					/>
					<button type="button" class="btn-secondary" onclick={addUserId}>
						{m.workshop_edit_whitelist_add({}, { locale })}
					</button>
				</div>
				{#if userIds.length === 0}
					<p class="workshop-muted font-tiny">{m.workshop_edit_whitelist_empty({}, { locale })}</p>
				{:else}
					<ul class="workshop-whitelist">
						{#each userIds as id (id)}
							<li class="workshop-whitelist-entry pixel-bordered">
								<span class="font-tiny">{id}</span>
								<button
									type="button"
									class="workshop-whitelist-remove"
									aria-label="{m.workshop_edit_whitelist_remove({}, { locale })}: {id}"
									title={m.workshop_edit_whitelist_remove({}, { locale })}
									onclick={() => removeUserId(id)}
								>
									<i class="pia pixelart-icons-font-close" aria-hidden="true"></i>
								</button>
							</li>
						{/each}
					</ul>
				{/if}
				{#if whitelistError}
					<p class="workshop-inline-error" role="alert">{whitelistError}</p>
				{/if}
				{#if whitelistSaved}
					<p class="workshop-inline-ok" role="status">
						{m.workshop_edit_whitelist_saved({}, { locale })}
					</p>
				{/if}
				<button
					type="button"
					class="btn"
					disabled={whitelistPending}
					aria-busy={whitelistPending}
					onclick={saveWhitelist}
				>
					{whitelistPending
						? m.workshop_edit_whitelist_saving({}, { locale })
						: m.workshop_edit_whitelist_save({}, { locale })}
				</button>
			</section>

			<section class="workshop-edit-section">
				<h3>{m.workshop_edit_new_version({}, { locale })}</h3>
				<p class="workshop-muted font-tiny">{m.workshop_edit_new_version_hint({}, { locale })}</p>
				{#if mod.visibility === "public"}
					<p class="workshop-note">{m.workshop_draft_new_version({}, { locale })}</p>
				{/if}
				{#key mod.version}
					<WorkshopBundleForm modId={mod.mod_id} ondone={versionUploaded} />
				{/key}
				{#if versionSaved}
					<p class="workshop-inline-ok" role="status">{versionSaved}</p>
				{/if}
			</section>

			<section class="workshop-edit-section workshop-edit-danger">
				<h3>{m.workshop_edit_delete({}, { locale })}</h3>
				<button type="button" class="btn-danger" onclick={() => (confirmOpen = true)}>
					{m.workshop_edit_delete({}, { locale })}
				</button>
			</section>

			<WorkshopDeleteDialog bind:open={confirmOpen} modId={mod.mod_id} ondone={ondeleted} />
		{/if}
	{/if}
</div>

<style>
	.workshop-edit {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		max-width: 46rem;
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

	.workshop-edit-head {
		display: flex;
		flex-wrap: wrap;
		align-items: flex-start;
		justify-content: space-between;
		gap: var(--space-2);
	}

	.workshop-edit-head h2 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.35rem;
		letter-spacing: 0.04em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-edit-id {
		margin: 0.2rem 0 0;
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.workshop-edit-badges {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2);
	}

	.workshop-edit-version {
		color: var(--text);
	}

	.workshop-edit-section {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		padding: var(--space-3);
		border: 2px solid var(--border);
		background: var(--surface-deep);
	}

	.workshop-edit-section h3 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.95rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-edit-danger {
		border-color: color-mix(in srgb, var(--danger) 55%, var(--border));
	}

	.workshop-muted {
		margin: 0;
		color: var(--text);
	}

	.workshop-note {
		margin: 0;
		padding: var(--space-2) var(--space-3);
		border-left: 3px solid var(--gold);
		background: var(--surface);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--gold);
	}

	.workshop-whitelist-add {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.workshop-control {
		flex: 1 1 10rem;
		min-width: 0;
		min-height: 44px;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.workshop-whitelist {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-whitelist-entry {
		display: flex;
		align-items: center;
		gap: var(--space-2);
		padding: 0 var(--space-2);
		--pc-fill: var(--surface);
		--pc-border: var(--border);
	}

	.workshop-whitelist-remove {
		display: flex;
		align-items: center;
		justify-content: center;
		width: 36px;
		height: 36px;
		background: transparent;
		border: none;
		color: var(--danger);
		cursor: pointer;
	}

	.workshop-inline-error {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.workshop-inline-ok {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--success);
	}
</style>
