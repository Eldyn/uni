<script lang="ts">
	// Stand-in for the glTF renderer: a DOM node so a mount test can see the
	// model branch without WebGL or a fetch.
	let props = $props();
	void props;
</script>

<div data-testid="entity-model"></div>
