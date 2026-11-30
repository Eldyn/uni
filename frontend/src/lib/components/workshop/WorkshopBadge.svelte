<!-- One mod's review state, drawn with the shell's notched border. A public
     draft reads PENDING REVIEW, because the server keeps it in review until
     it is approved. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { statusBadgeKey } from "$lib/workshop/workshopFormat";
	import type { WorkshopStatus, WorkshopVisibility } from "$stores/workshopStore.svelte";

	let {
		status,
		visibility,
		size = "normal"
	}: {
		status: WorkshopStatus;
		visibility: WorkshopVisibility;
		size?: "normal" | "small";
	} = $props();

	const locale = $derived(storeI18n.locale);

	const label = $derived.by(() => {
		const key = statusBadgeKey({ status, visibility });
		if (key === "workshop_status_review") return m.workshop_status_review({}, { locale });
		if (key === "workshop_status_published") return m.workshop_status_published({}, { locale });
		if (key === "workshop_status_blocked") return m.workshop_status_blocked({}, { locale });
		if (key === "workshop_status_taken_down") return m.workshop_status_taken_down({}, { locale });
		return m.workshop_status_draft({}, { locale });
	});

	const tone = $derived(
		status === "published"
			? "published"
			: status === "blocked" || status === "taken_down"
				? "blocked"
				: "draft"
	);
</script>

<span class="workshop-badge pixel-bordered" data-tone={tone} data-size={size}>{label}</span>

<style>
	.workshop-badge {
		display: inline-flex;
		align-items: center;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
	}

	.workshop-badge[data-size="small"] {
		font-size: 0.62rem;
	}

	.workshop-badge[data-tone="draft"] {
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.workshop-badge[data-tone="published"] {
		--pc-border: var(--success);
		color: var(--success);
	}

	.workshop-badge[data-tone="blocked"] {
		--pc-border: var(--danger);
		color: var(--danger);
	}
</style>
