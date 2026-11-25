<script lang="ts">
	import { bump, mountingName } from "./turnFlushProbe";

	let { children, ...rest }: { children?: import("svelte").Snippet; [key: string]: unknown } =
		$props();
	const name = mountingName();
	let armed = false;

	for (const key of Object.keys(rest)) {
		$effect(() => {
			void rest[key];
			if (armed) bump(`${name}.${key}`);
		});
	}
	$effect(() => {
		armed = true;
	});
</script>

{#if children}
	{@render children()}
{/if}
