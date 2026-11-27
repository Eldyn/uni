<!-- Real accumulating discard pile: renders the client-side discardHistory
     (card-bus.svelte.ts) as a scattered stack at the playmat
     center, each card keeping its fixed seeded rotation/jitter (see
     layout/discardPile.ts), newest on top. A card id the POV hand is holding is
     left out (visiblePile) — that id belongs to the hand. Every card also drops
     a soft black drop shadow — without it, same-colored cards visually merge
     into one blob as they stack. No decorative base card — an empty history
     means an honestly empty pile, matching the "render ALL cards, none faked"
     rule the rest of the board follows. -->
<script lang="ts">
	import { T } from "@threlte/core";
	import {
		discardStackZ,
		discardCardOffset,
		discardStepFor,
		cardLayerDepthFactor,
		visiblePile,
		type DiscardEntry
	} from "../layout/discardPile";
	import { heldCardIds, resolvePovPlayer } from "../layout/spectatorPov";
	import { useCardRegistry } from "../animation/cardRegistry.svelte";
	import { bumpFlush } from "../animation/flushProbe";
	import { useCardBus } from "../card-bus.svelte";
	import { loadTexture } from "./textures";
	import { CARD_WIDTH, CARD_HEIGHT } from "./units";
	import type { BoardPlacement } from "../layout/boardPlacement";
	import { storeCardDetail } from "$stores/cardDetail.svelte";
	import { storeMatchIntro } from "$stores/matchIntro.svelte";
	import { storeGame } from "$stores/game.svelte";
	import { storeSpectator } from "$stores/spectator.svelte";

	let {
		history,
		placement,
		armed = false,
		onConfirm
	}: {
		history: DiscardEntry[];
		placement: BoardPlacement;
		/** A card in the local hand is picked and waiting to be committed here. */
		armed?: boolean;
		onConfirm?: () => void;
	} = $props();

	// Shared with discardPile.ts's previewDiscardLanding, so a card's flight
	// lands at exactly the height it's about to statically render at here.
	let scale = $derived(placement.centerScale);

	// INFO: card ids recycle (see discardPile.ts) and the history outlives a
	//       state reset, so an id in the pile can also be held in a hand — the
	//       shop preview's loop reset does exactly that with the card it played.
	//       One registry entry is shared per id, and LocalHand3D claims a real id
	//       only for the POV player's hand, so that is the hand this pile yields
	//       to. The flight anchors read the same filter, so a landing depth and
	//       the rendered stack cannot differ.
	const heldIds = $derived(
		heldCardIds(
			resolvePovPlayer(
				storeGame.localPlayer,
				storeGame.isSpectator,
				storeGame.state?.players ?? [],
				storeSpectator.viewedUsername,
				storeGame.state?.current_turn
			)
		)
	);
	let pileHistory = $derived(visiblePile(history, heldIds));

	// The shadow reuses the card background texture as a silhouette (rounded
	// corners included) tinted black, the same recipe the hand uses. It sits
	// just below its own card but above the card beneath: half the pile's step
	// down still clears the previous card's top layer. Drawn through
	// CardMesh3D's own `shadow` decoration (rather than a second, separately
	// offset mesh here), so there is one shadow per card — the duplicate mesh
	// was the visible "double shadow" — and its offset stays world-fixed as the
	// card's seed rotation spins it. The offset is deliberately small and the
	// silhouette scaled past the card: a wide directional offset read as the
	// whole pile hovering above its own shadow, while a 6% rim hugs every edge
	// as a contact shadow that still separates same-coloured neighbours.
	const SHADOW_OFFSET = 0.03;
	const SHADOW_SCALE = 1.06;
	const SHADOW_OPACITY = 0.22;
	// Half the pile's CURRENT (compressed) step, not the comfortable baseline:
	// once a tall pile compresses its step below the baseline, a baseline-sized
	// drop would sink the shadow under the card beneath it.
	const pileStep = $derived(discardStepFor(pileHistory.length));
	let shadowDropY = $derived(pileStep / 2);

	// A pile card's own layers must fit inside the step below the next card, or
	// its 0.007 border draws through that card's face. Hand and flight cards
	// have no such neighbour and keep their full layer offsets.
	let layerDepthFactor = $derived(cardLayerDepthFactor(pileStep));

	// The halo hugs the top card so the pile reads as "tap this one", and the tap
	// target is a plain plane over it — big enough to hit with a thumb, and above
	// the whole stack so no individual card can swallow the raycast. An empty
	// pile still has to be tappable (the opening play lands on nothing).
	const CONFIRM_TARGET_Y = 1;
	const CONFIRM_TARGET_SCALE = 1.6;
	let topIndex = $derived(pileHistory.length - 1);

	const cardRegistry = useCardRegistry();
	const bus = useCardBus();
	// A card picked up in the hand and dragged over the pile counts as armed
	// too, so the same "tap here" pulse becomes the drop cue. LocalHand3D owns
	// whether the drop would actually be accepted (legal card, player's turn).
	// `bus` is absent when this pile is mounted standalone (tests), hence the
	// optional read.
	let dropArmed = $derived(armed || bus?.draggingOverDiscard === true);

	let shadowTexture = $state<import("three").Texture | null>(null);
	$effect(() => {
		let cancelled = false;
		loadTexture("/assets/cards/background.png").then((t) => {
			if (!cancelled) shadowTexture = t;
		});
		return () => {
			cancelled = true;
		};
	});

	// One registry entry per discard-pile card, kept idle at this pile's own
	// jitter/rotation/stack pose whenever it isn't mid-flight — mirrors
	// LocalHand3D's own registration effect (Task A10) for the exact same
	// "no separate flight identity" reason.
	// INFO: rebuilt on every run, never accumulated. The intro-hidden branch
	//       below deletes what this list names, and the hand may have taken an
	//       id back since the pile owned it — a stale list would delete the
	//       hand's entry.
	let registeredIds = new Set<string>();
	// The probe counts a real pile solve, never the run that built it.
	let layoutArmed = false;
	// INFO: a pile card's decoration moves only with the silhouette, the stack
	//       step and the armed halo, so it is published per signature.
	const decorationSignatures = new Map<string, string>();
	// INFO: the loop re-derives every card's metadata and provider. A reconnect
	//       rebuilds the history and the placement objects with the same values,
	//       so the loop is gated on what it actually reads; a repeated history
	//       then does nothing at all.
	let lastPileKey = "";
	let lastPilePlacement: BoardPlacement | null = null;
	let lastPileShadow: import("three").Texture | null = null;
	$effect(() => {
		if (storeMatchIntro.discardHidden) {
			for (const id of registeredIds) cardRegistry.removeEntry(id);
			registeredIds = new Set();
			decorationSignatures.clear();
			// INFO: the gate below compares against the last shown history, so a
			//       show with the same history would look like "nothing to do".
			lastPileKey = "";
			lastPilePlacement = null;
			lastPileShadow = null;
			return;
		}
		const pileKey =
			pileHistory
				.map(
					(entry) =>
						`${entry.card.id}:${entry.seq}:${entry.rotationDeg}:${entry.jitter[0]}:${entry.jitter[1]}:${entry.wildColor ?? ""}`
				)
				.join(",") + `|${scale}|${dropArmed ? 1 : 0}|${topIndex}`;
		const shadowChanged = lastPileShadow !== shadowTexture;
		if (pileKey === lastPileKey && lastPilePlacement === placement && !shadowChanged) return;
		lastPileKey = pileKey;
		lastPilePlacement = placement;
		lastPileShadow = shadowTexture;
		if (layoutArmed) bumpFlush("layoutRuns");
		const currentIds = new Set<string>();
		for (const [i, entry] of pileHistory.entries()) {
			const idString = String(entry.card.id);
			currentIds.add(idString);
			const offset = discardCardOffset(placement.discardX, placement.discardZ, entry, scale);
			const base = cardRegistry.cardMetaFor(idString, storeGame.withCardState(entry.card));
			const meta = entry.wildColor === undefined ? base : { ...base, wildColor: entry.wildColor };
			const pose = cardRegistry.ensureEntry(
				idString,
				{
					x: offset.x,
					y: discardStackZ(i, pileHistory.length),
					z: offset.z,
					spinDeg: entry.rotationDeg,
					flipDeg: 0,
					scale,
					turned: false,
					opacity: 1
				},
				meta
			);
			cardRegistry.setPoseProvider(idString, () => {
				const p = discardCardOffset(placement.discardX, placement.discardZ, entry, scale);
				return [p.x, discardStackZ(i, pileHistory.length), p.z];
			});
			// ensureEntry is idempotent, so a pile card created before a resize
			// keeps its draw-time scale forever unless this re-syncs it — the bug
			// that left already-played cards oversized after a resolution change.
			// Mirrors LocalHand3D/PlayerSeat3D; skipped mid-flight so a flight's
			// own tween owns the scale.
			if (!cardRegistry.isInTransit(idString)) {
				cardRegistry.setPose(idString, { scale });
			}
			cardRegistry.applyIdlePoseIfNotInTransit(idString);
			const signature = [
				shadowTexture ? 1 : 0,
				shadowDropY,
				layerDepthFactor,
				dropArmed && i === topIndex ? 1 : 0
			].join("|");
			if (decorationSignatures.get(idString) === signature) continue;
			decorationSignatures.set(idString, signature);
			cardRegistry.setDecoration(idString, {
				shadow: shadowTexture
					? {
							texture: shadowTexture,
							offsetX: SHADOW_OFFSET,
							dropZ: shadowDropY,
							opacity: SHADOW_OPACITY,
							scale: SHADOW_SCALE
						}
					: undefined,
				highlight: dropArmed && i === topIndex ? { pulse: true } : undefined,
				layerDepthFactor
			});
		}
		registeredIds = currentIds;
		for (const id of decorationSignatures.keys()) {
			if (!currentIds.has(id)) decorationSignatures.delete(id);
		}
	});

	$effect(() => {
		layoutArmed = true;
	});
</script>

{#if armed && !storeMatchIntro.discardHidden}
	<T.Mesh
		position.y={CONFIRM_TARGET_Y}
		rotation.x={-Math.PI / 2}
		onclick={() => {
			// A long-press on the pile inspected a card; don't also commit the play.
			if (storeCardDetail.consumeLongPress()) return;
			onConfirm?.();
		}}
	>
		<T.PlaneGeometry
			args={[CARD_WIDTH * scale * CONFIRM_TARGET_SCALE, CARD_HEIGHT * scale * CONFIRM_TARGET_SCALE]}
		/>
		<T.MeshBasicMaterial transparent opacity={0} depthWrite={false} />
	</T.Mesh>
{/if}
