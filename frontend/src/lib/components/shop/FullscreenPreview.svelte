<!-- The fullscreen control of one preview stage. It does not mount a copy of
     the stage: the owner expands its own element with CSS while `open` is
     true, so a live game preview keeps its one canvas and its one lease.
     A click, Enter or Space toggles it; Esc closes it and gives focus back to
     the control that opened it. Decorative stages in tiles do not render it. -->
<script lang="ts" module>
	// INFO: one scroll lock for every open preview, so closing one of two
	//       never leaves the page locked.
	let locks = 0;
	let savedOverflow = "";

	function lockPage(): void {
		if (locks++ > 0) return;
		savedOverflow = document.documentElement.style.overflow;
		document.documentElement.style.overflow = "hidden";
	}

	function unlockPage(): void {
		if (locks === 0) return;
		locks -= 1;
		if (locks === 0) document.documentElement.style.overflow = savedOverflow;
	}
</script>

<script lang="ts">
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { storeI18n } from "$stores/i18n.svelte";

	let {
		open = $bindable(false),
		label
	}: {
		/** True while the owner's stage is expanded to the whole viewport. */
		open?: boolean;
		/** The accessible name of the stage, so the control is unique per page. */
		label: string;
	} = $props();

	// INFO: the stage owns the expanded box; the control only reports the
	//       state and handles the keys and the focus handoff.
	const FOCUSABLE =
		'a[href], button:not([disabled]), input:not([disabled]), select:not([disabled]), textarea:not([disabled]), [tabindex]:not([tabindex="-1"])';

	let button = $state<HTMLButtonElement | null>(null);
	/** The element that had focus when the stage opened. */
	let opener: HTMLElement | null = null;

	const locale = $derived(storeI18n.locale);
	const fullscreenLabel = $derived(shopItemText("shop_preview_fullscreen", "Fullscreen", locale));
	const closeLabel = $derived(
		shopItemText("shop_preview_fullscreen_close", "Close fullscreen", locale)
	);
	const actionLabel = $derived(open ? closeLabel : fullscreenLabel);

	function openStage(): void {
		const active = document.activeElement;
		opener =
			active instanceof HTMLElement &&
			active !== document.body &&
			active !== document.documentElement
				? active
				: button;
		open = true;
		button?.focus({ preventScroll: true });
	}

	function closeStage(): void {
		open = false;
		(opener ?? button)?.focus({ preventScroll: true });
	}

	function toggle(): void {
		if (open) closeStage();
		else openStage();
	}

	/** Keeps Tab inside the expanded stage, whose only tab stops are the
	 *  stage's own controls and this button. */
	function trapFocus(event: KeyboardEvent): void {
		const stage = button?.parentElement;
		if (!stage) return;
		const focusable = [...stage.querySelectorAll<HTMLElement>(FOCUSABLE)].filter(
			(element) => element.tabIndex >= 0 && !element.hidden
		);
		if (focusable.length === 0) {
			event.preventDefault();
			button?.focus();
			return;
		}
		const first = focusable[0];
		const last = focusable[focusable.length - 1];
		const active = document.activeElement;
		if (event.shiftKey && (active === first || !stage.contains(active))) {
			event.preventDefault();
			last.focus();
		} else if (!event.shiftKey && (active === last || !stage.contains(active))) {
			event.preventDefault();
			first.focus();
		}
	}

	function onKeydown(event: KeyboardEvent): void {
		if (!open) return;
		if (event.key === "Escape") {
			event.preventDefault();
			event.stopPropagation();
			closeStage();
			return;
		}
		if (event.key === "Tab") trapFocus(event);
	}

	$effect(() => {
		if (!open) return;
		const onWindowKeydown = (event: KeyboardEvent) => onKeydown(event);
		window.addEventListener("keydown", onWindowKeydown, true);
		return () => window.removeEventListener("keydown", onWindowKeydown, true);
	});

	// INFO: the page behind a full-viewport preview must not scroll under it.
	$effect(() => {
		if (!open) return;
		lockPage();
		return unlockPage;
	});
</script>

<button
	type="button"
	class="preview-expand pixel-bordered"
	data-open={open ? "true" : "false"}
	aria-label="{actionLabel}: {label}"
	aria-expanded={open}
	bind:this={button}
	onclick={toggle}
>
	<span class="pia pixelart-icons-font-{open ? 'close' : 'expand'}" aria-hidden="true"></span>
</button>

<style>
	.preview-expand {
		/* INFO: a stage pixel token, not a native control: notched border,
		   44px target, no rounding. */
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		position: absolute;
		top: 0.4rem;
		inset-inline-end: 0.4rem;
		z-index: 3;
		display: inline-flex;
		align-items: center;
		justify-content: center;
		width: 44px;
		height: 44px;
		padding: 0;
		border: none;
		background: transparent;
		color: var(--backdrop-text-h);
		font-size: 1.15rem;
		cursor: pointer;
	}

	.preview-expand[data-open="true"] {
		top: env(safe-area-inset-top, 0.4rem);
		inset-inline-end: env(safe-area-inset-right, 0.4rem);
		--pc-fill: var(--bg);
		--pc-border: var(--accent);
		color: var(--accent);
	}

	.preview-expand:hover {
		color: var(--accent);
	}

	/* INFO: the global inset accent ring is invisible on the accent-bordered
	   open state, so keyboard focus gets two rings in text and page colour. */
	.preview-expand:focus-visible {
		outline: none;
		box-shadow:
			inset 0 0 0 2px var(--text-h),
			inset 0 0 0 4px var(--bg);
	}

	@media (prefers-reduced-motion: reduce) {
		.preview-expand {
			transition: none;
		}
	}
</style>
