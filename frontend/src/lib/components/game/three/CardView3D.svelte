<!-- One card's render handle, mounted once per registry id: the read site for a
     card's pose, card, decoration and interaction values, and the card tree
     itself. Each prop reads its own registry field, so a card writes only the
     props whose value moved; the registry's per-category revision counters
     mark the four change categories for the flush probe.

     No board rotation is applied here: a card pose is board-local. -->
<script lang="ts">
	import CardMesh3D from "./CardMesh3D.svelte";
	import { cardRenderOrder } from "./renderOrder";
	import { packedCardId } from "./cardHandleId";
	import { useCardBus } from "../card-bus.svelte";
	import type { FlightHandle } from "../animation/cardRegistry.svelte";
	import { bumpFlush, flushProbeEnabled } from "../animation/flushProbe";
	import type { Texture } from "three";

	let {
		handle,
		shadowTexture = null
	}: {
		handle: FlightHandle;
		shadowTexture?: Texture | null;
	} = $props();

	const bus = useCardBus();

	const FLIGHT_SHADOW_OFFSET = 0.08;
	const FLIGHT_SHADOW_DROP_Z = 0.05;
	const FLIGHT_SHADOW_OPACITY = 0.35;

	// The idle shadow every flight card falls back to until its owner publishes
	// one. Rebuilt only when the silhouette texture arrives or changes.
	let flightShadow = $derived(
		shadowTexture
			? {
					texture: shadowTexture,
					offsetX: FLIGHT_SHADOW_OFFSET,
					dropZ: FLIGHT_SHADOW_DROP_Z,
					opacity: FLIGHT_SHADOW_OPACITY
				}
			: undefined
	);

	let isPendingPlayDrawn = $derived(handle.id === String(bus?.pendingLocalPlayDrawnId));

	// INFO: one count per change of any of this card's four revision categories,
	//       plus `poseSolves`, which counts pose RESOLUTIONS — one per pose
	//       revision, so a scale or turn change counts as well as a move. A
	//       production board subscribes to nothing here: with the probe off the
	//       effect returns before it reads.
	let reportedPoseRevision = -1;
	$effect(() => {
		if (!flushProbeEnabled()) return;
		const revisions = handle.revisions;
		const poseRevision = revisions.pose;
		void revisions.card;
		void revisions.decoration;
		void revisions.interaction;
		bumpFlush("cardViewRuns", handle.id);
		if (poseRevision !== reportedPoseRevision) {
			reportedPoseRevision = poseRevision;
			bumpFlush("poseSolves", handle.id);
		}
	});

	// The identity object CardMesh3D keys its face plan on. Rebuilt only when
	// the handle's card object is replaced, so a pose or hover change reuses the
	// same object and the face plan is never rebuilt for it.
	let card = $derived.by(() => {
		void handle.revisions.card;
		return {
			id: packedCardId(handle.id),
			type: handle.card.type as never,
			value: handle.card.value as never,
			kind: handle.card.kind,
			face: handle.card.face,
			members: handle.card.members,
			properties: handle.card.properties
		};
	});

	// Position reads the three fields it needs, not the whole pose revision: a
	// scale or flip change must not re-push an identical position.
	let position = $derived<[number, number, number]>([handle.pose.x, handle.pose.y, handle.pose.z]);
	let renderOrder = $derived(
		cardRenderOrder({ liftT: handle.pose.liftT, dragT: handle.pose.dragT }, isPendingPlayDrawn)
	);
	// The registry's interaction category plus the decoration's own hover spin:
	// both drive the same prop, so it is summed here rather than in the mesh.
	let hoverSpinDeg = $derived(
		(handle.decoration?.hoverSpinDeg ?? 0) + (handle.pose.hoverSpinDeg ?? 0)
	);
	let opacity = $derived(handle.decoration?.opacity ?? handle.pose.opacity);
</script>

<CardMesh3D
	{card}
	wildColor={handle.card.wildColor}
	turned={handle.pose.turned}
	{position}
	{renderOrder}
	spinDeg={handle.pose.spinDeg}
	flipDeg={handle.pose.flipDeg}
	flipAxis={handle.pose.flipAxis}
	scale={handle.pose.scale}
	{opacity}
	hovered={handle.decoration?.hovered}
	instant={handle.decoration?.instant}
	hoverPush={handle.decoration?.hoverPush}
	liftT={handle.pose.liftT}
	dragT={handle.pose.dragT ?? 0}
	pushX={handle.pose.pushX}
	{hoverSpinDeg}
	dimmed={handle.decoration?.dimmed}
	holdLifted={isPendingPlayDrawn}
	shadow={handle.decoration?.shadow ?? flightShadow}
	highlight={handle.decoration?.highlight}
	glint={handle.decoration?.glint}
	layerDepthFactor={handle.decoration?.layerDepthFactor}
	onclick={handle.decoration?.onSelect}
	oncontextmenu={handle.actions.inspect}
	onpointerdown={handle.actions.press}
/>
