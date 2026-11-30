<!-- The Workshop screen: browse, your files, detail, upload, edit and the
     operator's moderation queue as views of one screen. It owns the list query,
     sends every search, tag and sort to the server, and hands the contextual nav
     Browse, Your files and Upload, plus Moderation once the queue proved the
     account may review; Back closes a view before it leaves the Workshop. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeNavContext } from "$stores/navContext.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import {
		defaultWorkshopQuery,
		storeWorkshop,
		type WorkshopListQuery,
		type WorkshopListScope,
		type WorkshopMod
	} from "$stores/workshopStore.svelte";
	import { storeWorkshopModeration } from "$stores/workshopModerationStore.svelte";
	import { mergeQuery } from "$lib/workshop/workshopPager";
	import WorkshopBrowse from "$components/workshop/WorkshopBrowse.svelte";
	import WorkshopDetail from "$components/workshop/WorkshopDetail.svelte";
	import WorkshopEdit from "$components/workshop/WorkshopEdit.svelte";
	import WorkshopUpload from "$components/workshop/WorkshopUpload.svelte";
	import ModerationScreen from "$components/workshop/moderation/ModerationScreen.svelte";

	type WorkshopView =
		| { kind: "browse" }
		| { kind: "mine" }
		| { kind: "detail"; id: string }
		| { kind: "upload" }
		| { kind: "edit"; id: string }
		| { kind: "moderation" };

	const locale = $derived(storeI18n.locale);
	let view = $state<WorkshopView>({ kind: "browse" });

	// INFO: each list keeps its own query, so Your files does not reset Browse.
	let queries = $state<Record<WorkshopListScope, WorkshopListQuery>>({
		browse: defaultWorkshopQuery("browse"),
		mine: defaultWorkshopQuery("mine")
	});
	const scope = $derived<WorkshopListScope>(view.kind === "mine" ? "mine" : "browse");

	/**
	 * Reads the list for the current query. The server answers the last page
	 * when the asked one is past the end, so the query follows the answer; a
	 * query that changed while the call ran is left alone.
	 */
	async function loadList(): Promise<void> {
		const sent = queries[scope];
		const result = await storeWorkshop.listWorkshopMods(sent);
		if (result.ok && queries[scope] === sent && storeWorkshop.page !== sent.page) {
			queries[scope] = { ...sent, page: storeWorkshop.page };
		}
	}

	function refreshList(): void {
		void loadList();
		if (scope === "browse") {
			void storeWorkshop.loadWorkshopStrip();
			void storeWorkshop.loadWorkshopFeatured();
		}
	}

	function changeQuery(next: Partial<WorkshopListQuery>): void {
		queries[scope] = { ...mergeQuery(queries[scope], next), scope };
		void loadList();
	}

	function openBrowse(): void {
		view = { kind: "browse" };
		refreshList();
	}

	function openMine(): void {
		view = { kind: "mine" };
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
				id: "mine",
				label: m.workshop_nav_mine({}, { locale }),
				icon: "pixelart-icons-font-box",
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
				if (view.kind === "mine") return "mine";
				if (view.kind === "upload") return "upload";
				if (view.kind === "moderation") return "moderation";
				return null;
			},
			onSelect: (id) => {
				if (id === "upload") openUpload();
				else if (id === "moderation") openModeration();
				else if (id === "mine") openMine();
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
		{#if view.kind === "browse" || view.kind === "mine"}
			<WorkshopBrowse
				mods={storeWorkshop.mods}
				status={storeWorkshop.status}
				failure={storeWorkshop.failure}
				tags={storeWorkshop.tags}
				query={queries[scope]}
				total={storeWorkshop.total}
				pageCount={storeWorkshop.pageCount}
				strip={storeWorkshop.strip}
				featured={storeWorkshop.featured}
				onquery={changeQuery}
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
