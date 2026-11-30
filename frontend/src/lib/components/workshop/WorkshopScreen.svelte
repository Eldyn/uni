<!-- The Workshop screen: browse, detail, upload, edit and the operator's
     moderation queue as views of one screen. It owns the list load and hands
     the contextual nav Browse and Upload, plus Moderation once the queue
     proved the account may review; Back closes a view before it leaves. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeWorkshop, type WorkshopMod } from "$stores/workshopStore.svelte";
	import { storeWorkshopModeration } from "$stores/workshopModerationStore.svelte";
	import WorkshopBrowse from "$components/workshop/WorkshopBrowse.svelte";
	import WorkshopDetail from "$components/workshop/WorkshopDetail.svelte";
	import WorkshopEdit from "$components/workshop/WorkshopEdit.svelte";
	import WorkshopUpload from "$components/workshop/WorkshopUpload.svelte";
	import ModerationScreen from "$components/workshop/moderation/ModerationScreen.svelte";

	type WorkshopView =
		| { kind: "browse" }
		| { kind: "detail"; id: string }
		| { kind: "upload" }
		| { kind: "edit"; id: string }
		| { kind: "moderation" };

	const locale = $derived(storeI18n.locale);
	let view = $state<WorkshopView>({ kind: "browse" });

	function refreshList(): void {
		void storeWorkshop.listWorkshopMods();
	}

	function openBrowse(): void {
		view = { kind: "browse" };
		refreshList();
	}

	function openDetail(id: string): void {
		view = { kind: "detail", id };
	}

	function openUpload(): void {
		view = { kind: "upload" };
	}

	function openEdit(id: string): void {
		view = { kind: "edit", id };
	}

	function openModeration(): void {
		view = { kind: "moderation" };
	}

	function uploaded(mod: WorkshopMod): void {
		refreshList();
		openDetail(mod.mod_id);
	}

	function deleted(): void {
		openBrowse();
	}

	function goBack(): void {
		if (view.kind === "browse") {
			storeNavigation.back();
			return;
		}
		if (view.kind === "edit") {
			openDetail(view.id);
			return;
		}
		openBrowse();
	}

	/** Edit's Back lands on the same mod's detail, not on the list. */
	function backFromEdit(): void {
		if (view.kind === "edit") openDetail(view.id);
		else openBrowse();
	}

	$effect(() => {
		storeShopSpace.remember("workshop");
		const items = [
			{
				id: "browse",
				label: m.workshop_nav_browse({}, { locale }),
				icon: "pixelart-icons-font-grid-3x3",
				color: "var(--accent)"
			},
			{
				id: "upload",
				label: m.workshop_nav_upload({}, { locale }),
				icon: "pixelart-icons-font-upload",
				color: "var(--accent)"
			}
		];
		// INFO: the tab exists only after the queue proved this account may review.
		if (storeWorkshopModeration.operator === true) {
			items.push({
				id: "moderation",
				label: m.workshop_mod_tab({}, { locale }),
				icon: "pixelart-icons-font-check",
				color: "var(--accent)"
			});
		}
		storeNavContext.current = {
			items,
			get activeId() {
				if (view.kind === "browse") return "browse";
				if (view.kind === "upload") return "upload";
				if (view.kind === "moderation") return "moderation";
				return null;
			},
			onSelect: (id) => {
				if (id === "upload") openUpload();
				else if (id === "moderation") openModeration();
				else openBrowse();
			},
			onBack: goBack
		};
		return () => (storeNavContext.current = undefined);
	});

	onMount(() => {
		refreshList();
		if (storeAuth.isLoggedIn) void storeWorkshopModeration.probeOperator();
	});
</script>

<div class="workshop-screen">
	<main class="workshop-main">
		{#if view.kind === "browse"}
			<WorkshopBrowse
				mods={storeWorkshop.mods}
				status={storeWorkshop.status}
				failure={storeWorkshop.failure}
				onretry={refreshList}
				onupload={openUpload}
				onopen={openDetail}
			/>
		{:else if view.kind === "detail"}
			<WorkshopDetail modId={view.id} onback={openBrowse} onedit={openEdit} ondeleted={deleted} />
		{:else if view.kind === "upload"}
			<WorkshopUpload onuploaded={uploaded} onback={openBrowse} />
		{:else if view.kind === "moderation"}
			<ModerationScreen />
		{:else}
			<WorkshopEdit modId={view.id} onback={backFromEdit} ondeleted={deleted} />
		{/if}
	</main>
</div>

<style>
	.workshop-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.workshop-main {
		position: relative;
		z-index: 1;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
		min-height: 0;
	}
</style>
