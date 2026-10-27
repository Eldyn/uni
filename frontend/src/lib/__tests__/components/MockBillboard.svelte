<script lang="ts">
	// Stand-in for Threlte's <Billboard>: DOM node so a mount test can see one
	// per live entity without WebGL. `ref` is bound by EntityInstance.
	let { ref = $bindable(), children } = $props();
</script>

<div data-testid="entity-visual">
	{#if children}
		{@render children()}
	{/if}
</div>
