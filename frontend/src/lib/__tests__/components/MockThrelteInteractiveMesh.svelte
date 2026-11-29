<script lang="ts">
	let { children, onpointerenter, onpointerleave, onpointerdown } = $props();
</script>

<!-- The hand's hit zones are T.Mesh elements; this stands in for one so a test
     can drive the pointer gesture through them. -->
<div data-hand-zone role="presentation" {onpointerenter} {onpointerleave} {onpointerdown}>
	{#if children}
		{@render children()}
	{/if}
</div>
