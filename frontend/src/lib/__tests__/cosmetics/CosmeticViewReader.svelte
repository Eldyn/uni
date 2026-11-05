<script lang="ts">
	import { useCosmeticView } from "$lib/cosmetics/cosmeticView.svelte";

	const view = useCosmeticView();
</script>

<span data-testid="look-card-face">{view.look.card_face ?? "default"}</span>
<span data-testid="look-playmat">{view.look.playmat ?? "default"}</span>
