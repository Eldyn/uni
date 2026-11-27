<!-- Stands in for ShopBackdrop in shell tests: records each mount and unmount
     with its dim, so a screen swap that rebuilds the canvas is visible. -->
<script lang="ts">
	import { onDestroy } from "svelte";
	import { backdropProbe, type BackdropEntry } from "./backdropProbe";

	let { dim = 0 }: { dim?: number } = $props();

	const entry: BackdropEntry = {
		id: ++backdropProbe.nextId,
		get dim() {
			return dim;
		}
	};
	backdropProbe.mounts += 1;
	backdropProbe.live.push(entry);
	onDestroy(() => {
		backdropProbe.unmounts += 1;
		backdropProbe.live = backdropProbe.live.filter((other) => other !== entry);
	});
</script>

<div
	class="shop-backdrop"
	data-testid="shop-backdrop"
	data-instance={entry.id}
	data-dim={dim}
></div>
