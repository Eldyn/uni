<script lang="ts">
	import { onDestroy } from "svelte";
	import { bump } from "./turnFlushProbe";

	let rest: Record<string, unknown> = $props();
	let armed = false;

	bump("CardMesh3D.mount");
	onDestroy(() => bump("CardMesh3D.destroy"));

	for (const key of Object.keys(rest)) {
		$effect(() => {
			void rest[key];
			if (armed) bump(`CardMesh3D.${key}`);
		});
	}
	$effect(() => {
		armed = true;
	});
</script>
