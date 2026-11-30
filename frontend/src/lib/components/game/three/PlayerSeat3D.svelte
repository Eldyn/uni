<!-- One opponent seat in the Threlte board: a flat ring of turned card-backs
     (computeHandRingSlots) laid out around the seat's world position, an
     avatar sprite floating above it, and an arc-text name-label sprite beyond
     the ring's far edge so it clears the circled cards.
     Everything is parented to a single group positioned/rotated by
     seatLayout3D.ts's SeatPosition3D, so ring-slot coordinates stay in the
     seat's own local frame: local +Z already points toward the playmat center.

     Avatar and label are native scene objects (a tinted/stepped sprite and a
     canvas-text texture sprite), not HTML overlays: DOM overlays kept their
     CSS-pixel size while the world-space avatar shrank on mobile, and they sat
     outside the WebGL render-order system entirely (hence the drag-vs-name-tag
     z-fight). Sizing the label texture through seatWorldPerPx ties it to the
     avatar's world size instead.

     The avatar sits exactly at the ring's own center (no offset) — anything
     else drifts the two apart the moment a hand closes into a full circle,
     where there's no "front" gap left to hide the mismatch in. The ring's
     radius is derived from the avatar's actual on-screen size instead of a
     fixed constant, so it's always just big enough to clear the icon,
     whatever avatarPx Scene3D is currently asking for. -->
<script lang="ts">
	import { onDestroy, untrack } from "svelte";
	import { SvelteSet } from "svelte/reactivity";
	import { T, useTask } from "@threlte/core";
	import { CanvasTexture, Color, NearestFilter, SRGBColorSpace, type Texture } from "three";
	import { storeGame, type GamePlayer } from "$stores/game.svelte";
	import { resolveSeatIsBot } from "$stores/director.svelte";
	import type { SeatPosition3D } from "../layout/seatLayout3D";
	import type { CameraRig } from "../layout/cameraRig";
	import type { ViewportInfo } from "../layout/seatLayout";
	import {
		computeHandRingSlots,
		ringSlotWorldPose,
		ringRadialScale,
		RING_STACK_STEP
	} from "../layout/handRing";
	import { computeOpponentRingPoses, computeSeatMarkerOffset } from "../layout/seatRingPerspective";
	import { useCardBus } from "../card-bus.svelte";
	import { useCardRegistry } from "../animation/cardRegistry.svelte";
	import { bumpFlush } from "../animation/flushProbe";
	import { MOVE_DURATION_S } from "../animation/stepRenderers/move";
	import { storeAnimation } from "$stores/animation.svelte";
	import { storeTurnSkip } from "$stores/turnSkip.svelte";
	import { storeTheme } from "$stores/theme.svelte";
	import type { HandMorph } from "$stores/tableSpin.svelte";
	import { gsap } from "gsap";
	import { FRAME_COUNT, FRAME_MS } from "$lib/avatar/types";
	import { avatarTextureKey, loadAvatarTexture } from "./avatarTexture";
	import { opponentAvatarTint } from "./avatarTint";
	import {
		computeSeatLabelLayout,
		drawSeatLabel,
		formatSeatName,
		seatOverheadRadiusPx,
		seatWorldPerPx
	} from "./seatLabel";
	import { RENDER_ORDER } from "./renderOrder";
	import SkipMark3D from "./SkipMark3D.svelte";

	let {
		player,
		seat,
		isTurn = false,
		isValidTarget = false,
		isArmed = false,
		isViewable = false,
		isDebtTarget = false,
		color,
		onSelect,
		cardScale = 0.55,
		avatarPx = 56,
		avatarWorld = 0.78,
		labelEm = 1.15,
		hasHoldingCard = false,
		ringMorph = null,
		inheritProgress = 1,
		ringCardsHidden = false,
		rig = null,
		viewport = null
	}: {
		player: GamePlayer;
		seat: SeatPosition3D;
		isTurn?: boolean;
		isValidTarget?: boolean;
		/** A target seat picked once and awaiting its confirming second tap. */
		isArmed?: boolean;
		/** Spectator mode: clicking this seat switches the viewed POV to the
		 *  player, so the click must fire even though no card asks for a target. */
		isViewable?: boolean;
		/** True when this seat is targeted by draw debt. */
		isDebtTarget?: boolean;
		color: string;
		onSelect?: (pointerType: string) => void;
		/** Ring-card size; Scene3D shrinks it as the landscape table fills. */
		cardScale?: number;
		/** Avatar box edge in px — small on portrait, where the card fan is the
		 *  seat's focus and the icon is just a marker. Kept for world-space
		 *  sizing of the avatar frame and derived label, not CSS layout. */
		avatarPx?: number;
		/** The drawn figure's world height (avatarPx is its FRAME, padding
		 *  included — see boardPlacement's AVATAR_SPRITE_FILL). The ring clears
		 *  the figure, so it's this one that sets the radius. */
		avatarWorld?: number;
		/** Name label font size, em. */
		labelEm?: number;
		/** If true, the player has 1 drawn card in front awaiting play decision. */
		hasHoldingCard?: boolean;
		/** Spectator POV spin, inherit phase: the outgoing POV player's hand
		 *  snapshot to morph into this seat's ring. Set only for the seat whose
		 *  username matches the outgoing POV; null in every other case. */
		ringMorph?: HandMorph | null;
		/** Inherit-phase progress, 0 → 1. Blends a morphed card from its
		 *  `ringMorph` seed pose to its normal ring pose. */
		inheritProgress?: number;
		/** Registers/renders no ring cards. Used for the outgoing POV seat
		 *  during the spectator spin: its cards are the hand row, so drawing a
		 *  ring too would double them. Defaults false — full ring. */
		ringCardsHidden?: boolean;
		/** Shared camera rig + viewport, used to solve the ring and the
		 *  avatar/name anchor in screen space (see seatRingPerspective.ts).
		 *  Optional only so isolated component tests can render without the
		 *  full scene — the app always wires them from Scene3D. */
		rig?: CameraRig | null;
		viewport?: ViewportInfo | null;
	} = $props();
	// CardMesh3D's own layered planes sit up to 0.004 world units apart; a
	// per-card step smaller than that lets one card's layers interleave with
	// its neighbor's (z-fighting) — 0.02 clears that with margin.
	const AVATAR_HEIGHT = 0.9;
	// The strip/GIF frame is 96px but the figure only fills 68px of it; scaling
	// the sprite by frame/figure keeps the drawn figure `avatarWorld` tall.
	const AVATAR_FRAME_RATIO = 96 / 68;
	const FRAME_DURATION = FRAME_MS / 1000;
	const TARGET_HIGHLIGHT_PERIOD_S = 0.8;
	const TARGET_HIGHLIGHT_MAX_MIX = 0.65;

	const bus = useCardBus();
	const cardRegistry = useCardRegistry();
	let inFlightDrawCount = $derived(bus?.getInFlightDrawCount(player.username) ?? 0);
	let inFlightPlayCount = $derived(bus?.getInFlightPlayCount(player.username) ?? 0);
	// INFO: an in-flight draw can briefly outrun the server's snapshot. Hold
	//       the last count while that draw is live; release it when the draw
	//       count falls, the hand changes, or one draw flight's duration has
	//       passed, so a real decrease is never hidden behind a stale count.
	const RING_HOLD_MS = MOVE_DURATION_S * 1000;
	let lastStable: { username: string; count: number } | null = null;
	let ringHold: {
		username: string;
		count: number;
		drawCount: number;
		hand: GamePlayer["hand"];
		released: boolean;
		release: () => void;
	} | null = null;
	let holdId = $state(0);
	let cardCount = $state(0);
	$effect(() => {
		const username = player.username;
		const hand = player.hand;
		const drawn = inFlightDrawCount;
		const played = inFlightPlayCount;
		const held = hasHoldingCard;
		const total = player.card_count ?? 0;
		untrack(() => {
			const computed = total - (held ? 1 : 0) - drawn + played;
			const faces = hand?.length ?? 0;
			if (faces === 0 || computed >= faces) {
				ringHold = null;
				lastStable = { username, count: Math.max(0, computed) };
				cardCount = lastStable.count;
				return;
			}
			const active = ringHold?.username === username ? ringHold : null;
			if (active?.released) {
				cardCount = Math.max(0, computed);
				return;
			}
			if (active && (drawn < active.drawCount || hand !== active.hand)) {
				ringHold = null;
				lastStable = null;
				cardCount = Math.max(0, computed, faces);
				return;
			}
			bumpFlush("ringClamps");
			if (active) {
				cardCount = Math.max(0, active.count, faces);
				return;
			}
			const count = Math.max(0, lastStable?.username === username ? lastStable.count : 0, faces);
			ringHold = {
				username,
				count,
				drawCount: drawn,
				hand,
				released: false,
				release: () => {
					cardCount = Math.max(0, computed);
				}
			};
			holdId += 1;
			cardCount = count;
		});
	});
	$effect(() => {
		const id = holdId;
		const active = ringHold;
		if (!id || !active || active.released) return;
		const timer = setTimeout(() => {
			if (ringHold !== active) return;
			active.released = true;
			active.release();
		}, RING_HOLD_MS);
		return () => clearTimeout(timer);
	});
	let ringSlots = $derived(computeHandRingSlots(cardCount));
	// Faces the server actually sent for this player. A spectator receives the
	// hand of every non-private player (bots by default, humans without
	// streamer/privacy mode); a normal player's opponents always arrive with
	// `hand` omitted, so their ring stays card backs. The presence of `hand` IS
	// the permission — faces are never inferred from card_count.
	let handCards = $derived(player.hand ?? []);
	let visibleFaceCount = $derived(handCards.length > 0 ? Math.min(cardCount, handCards.length) : 0);
	let isBot = $derived(resolveSeatIsBot(player));

	// handRing.ts's slots are unit directions authored at its own fixed
	// RING_RADIUS_EM; ringRadialScale repoints them at the world radius the
	// avatar actually needs. Only the fallback path uses it — with a camera rig
	// the ring is solved in screen space instead (seatRingPerspective.ts).
	let radialScale = $derived(ringRadialScale(avatarWorld, cardScale));

	// Perspective-correct placement. With a rig, the ring is authored as a
	// screen-space circle around the seat and unprojected onto the table, and
	// the lifted avatar/name sprite is nudged along the camera ray so it lands
	// back on the seat's ground point — both of which the orthographic camera
	// never needed. Without a rig (isolated tests) the legacy world-space ring
	// is used unchanged.
	let ringPoses = $derived(
		rig && viewport
			? computeOpponentRingPoses(rig, viewport, seat, avatarWorld, cardScale, cardCount)
			: null
	);
	let markerOffset = $derived<[number, number]>(
		rig && viewport ? computeSeatMarkerOffset(rig, viewport, seat, AVATAR_HEIGHT) : [0, 0]
	);

	// Names are shown on demand, not always. At a full table a permanent label
	// per seat is a wall of text that nothing on the board can outrank, and the
	// name only actually matters when it's that player's turn, when you're
	// choosing them as a target, or when you deliberately point at them.
	let hovered = $state(false);
	let showLabel = $derived(isTurn || isValidTarget || isDebtTarget || hovered || isArmed);
	// Darkening every OTHER seat is a material colour multiply (white times 0.45)
	let dimmed = $derived(!isTurn && !isValidTarget && !isDebtTarget);
	let isActive = $derived(isTurn || isValidTarget || isDebtTarget);
	let displayName = $derived(formatSeatName(player.username));

	let avatarTexture = $state<Texture | null>(null);
	let labelTexture = $state<Texture | null>(null);
	let labelCanvasSize = $state(0);
	let labelOpacity = $state(0);
	let currentFrame = 0;
	let frameElapsed = 0;
	let pulsePhase = 0;
	let pulseScale = $state(1);
	let highlightPhase = 0;
	let highlightMix = $state(0);
	let targetHighlightActive = $derived(isValidTarget && (hovered || isArmed));

	let arcAnchorPos = $derived<[number, number, number]>([
		markerOffset[0],
		AVATAR_HEIGHT,
		markerOffset[1]
	]);
	let overheadRadius = $derived(seatOverheadRadiusPx(avatarPx));
	// The label texture is drawn in CSS px, then scaled into the world through
	// the same px→world ratio the avatar's frame came from — so it stays
	// proportional to the avatar at every viewport instead of DOM-CSS-fixed.
	let worldPerPx = $derived(seatWorldPerPx(avatarWorld, avatarPx));
	let labelLayout = $derived(computeSeatLabelLayout(displayName, overheadRadius, labelEm));
	let avatarSpriteSize = $derived(avatarWorld * AVATAR_FRAME_RATIO);
	let avatarScale = $derived(avatarSpriteSize * pulseScale);
	let labelWorldSize = $derived(labelCanvasSize * worldPerPx);
	let tintColor = $derived(
		opponentAvatarTint(
			dimmed,
			highlightMix,
			isDebtTarget,
			new Color(storeTheme.palette.targetHighlight),
			storeTheme.palette.neutral
		)
	);

	// Skip mark: this seat is losing its turn, so stamp an X over the avatar.
	let skipActive = $derived(storeTurnSkip.marks.includes(player.username));
	let skipToken = $derived(storeTurnSkip.token);
	let skipMarkSize = $derived(avatarSpriteSize * 1.2);

	// Only re-load the strip when the look changes, not on every new snapshot.
	let avatarKey = $derived(avatarTextureKey(player.loadout, isBot));

	$effect(() => {
		let cancelled = false;
		void avatarKey;
		const bot = untrack(() => isBot);
		const loadout = untrack(() => player.loadout);
		// The bot sheet carries the bot's own colours (tinted white below);
		// every human strip is baked from the loadout.
		loadAvatarTexture(loadout, bot)
			.then((texture) => {
				if (cancelled) {
					texture.dispose();
					return;
				}
				// Swap in the new strip and retire the one it replaces, so a
				// loadout change never leaks a CanvasTexture.
				avatarTexture?.dispose();
				avatarTexture = texture;
			})
			.catch(() => {
				// WARN: a failed load keeps the previous strip (or none).
			});
		return () => {
			cancelled = true;
		};
	});

	$effect(() => {
		const canvas = drawSeatLabel(
			displayName,
			labelLayout,
			overheadRadius,
			color,
			isActive,
			storeTheme.palette.seatInk,
			storeTheme.palette.seatHalo
		);
		if (!canvas) {
			labelTexture = null;
			return;
		}
		const texture = new CanvasTexture(canvas);
		texture.colorSpace = SRGBColorSpace;
		texture.magFilter = NearestFilter;
		texture.minFilter = NearestFilter;
		labelTexture = texture;
		labelCanvasSize = canvas.width;
		return () => {
			texture.dispose();
		};
	});

	useTask((delta) => {
		if (avatarTexture) {
			frameElapsed += delta;
			if (frameElapsed >= FRAME_DURATION) {
				frameElapsed %= FRAME_DURATION;
				currentFrame = (currentFrame + 1) % FRAME_COUNT;
				avatarTexture.offset.x = currentFrame / FRAME_COUNT;
			}
		}

		// Targetable seats pulse 1→1.05 once per 1.5s, the mesh equivalent of
		// the old CSS @keyframes pulseTarget.
		pulsePhase = (pulsePhase + delta) % 1.5;
		pulseScale =
			isValidTarget || isDebtTarget
				? 1 + (isDebtTarget ? 0.04 : 0.025) * (1 - Math.cos((pulsePhase / 1.5) * 2 * Math.PI))
				: 1;

		if (targetHighlightActive) {
			highlightPhase = (highlightPhase + delta) % TARGET_HIGHLIGHT_PERIOD_S;
			const wave = 0.5 - 0.5 * Math.cos((highlightPhase / TARGET_HIGHLIGHT_PERIOD_S) * 2 * Math.PI);
			highlightMix = TARGET_HIGHLIGHT_MAX_MIX * (0.35 + 0.65 * wave);
		} else if (highlightMix !== 0) {
			highlightPhase = 0;
			highlightMix = 0;
		}

		const targetOpacity = showLabel ? 1 : 0;
		if (labelOpacity !== targetOpacity) {
			labelOpacity += (targetOpacity - labelOpacity) * Math.min(1, delta * 12);
			if (Math.abs(labelOpacity - targetOpacity) < 0.01) labelOpacity = targetOpacity;
		}
	});

	function handleSelect(event: unknown) {
		if (!isValidTarget && !isViewable) return;
		const pointerType = (event as { nativeEvent?: PointerEvent }).nativeEvent?.pointerType;
		onSelect?.(pointerType ?? "mouse");
	}

	const displacementTweens = new Map<string, gsap.core.Tween>();
	// Reactive so the interaction effect below re-runs when a slot appears or
	// leaves, instead of only when a hover/target flag moves.
	let registeredKeys = new SvelteSet<string>();
	// Which player's morph (if any) the previous effect run saw. Used to detect
	// the morph ending (or switching player) and release the transit flags.
	let prevMorphUsername: string | null = null;

	// The probe counts a real ring solve, not the run that built it nor a
	// re-run whose inputs are identical.
	let layoutArmed = false;
	let lastLayoutKey = "";
	let lastSeat: SeatPosition3D | null = null;
	let lastRingPoses: ReturnType<typeof computeOpponentRingPoses> | null = null;
	$effect(() => {
		if (!cardRegistry) return;

		const username = player.username;
		const rotY = seat.rotationY;
		const baseSpinDeg = (rotY * 180) / Math.PI + 180;

		// Spectator POV spin, inherit phase. When this seat is the outgoing POV
		// player, its cards seed at ringMorph's snapshot poses (the old local
		// hand row) and blend to the ring pose over inheritProgress, turning
		// from face (the row) to back (the ring) across the same blend.
		// ringMorph is only ever non-null for the matching seat.
		const morph = ringMorph !== null && ringMorph.username === player.username ? ringMorph : null;
		const morphProgress = morph ? inheritProgress : 1;
		const slots = ringCardsHidden ? [] : ringSlots;

		// INFO: a transit flip is the only signal for a foreign pose write, so it
		//       is part of the key: the ring re-solves once when a card enters or
		//       leaves a flight, and never merely because a snapshot arrived.
		const transitKey = slots
			.map((_, i) => (cardRegistry.isInTransit(`ring:${username}:${i}`) ? "1" : "0"))
			.join("");
		const layoutKey = [
			username,
			rotY,
			ringCardsHidden,
			cardCount,
			visibleFaceCount,
			cardScale,
			avatarWorld,
			morph?.username ?? "-",
			morphProgress,
			slots.length,
			transitKey
		].join("|");
		const seatChanged = lastSeat !== seat;
		const ringPosesChanged = lastRingPoses !== ringPoses;
		// INFO: a still seat solves nothing — the ring poses, the faces and the
		//       slot count all arrive again, unchanged, in a repeated snapshot.
		if (layoutKey === lastLayoutKey && !seatChanged && !ringPosesChanged) return;
		lastLayoutKey = layoutKey;
		lastSeat = seat;
		lastRingPoses = ringPoses;
		if (layoutArmed) bumpFlush("layoutRuns");

		// Deterministic morph-end release. The controller sets inheritProgress
		// to 1 and clears `transition` (whence ringMorph is derived) in the same
		// synchronous update, so no flush ever observes progress 1 with a
		// non-null morph — the release-at-progress-1 inside the loop below never
		// fires. Releasing here, the moment the morph goes inactive, is what
		// actually clears `inTransit`: otherwise the card is still in-transit
		// with no displacement tween (morph killed it), making
		// `isFlightTransit` true and permanently skipping the idle re-sync.
		const morphUsername = morph?.username ?? null;
		if (prevMorphUsername !== null && prevMorphUsername !== morphUsername) {
			for (const key of registeredKeys) {
				if (!key.startsWith(`ring:${prevMorphUsername}:`)) continue;
				// The morph killed any displacement tween, so there's normally
				// none to clobber; guard anyway so a live tween keeps ownership
				// of the pose and clears the flag itself on completion.
				if (!displacementTweens.has(key)) cardRegistry.markInTransit(key, false);
			}
		}
		prevMorphUsername = morphUsername;

		const currentKeys = new Set<string>();
		for (const [i, slot] of slots.entries()) {
			const key = `ring:${username}:${i}`;
			currentKeys.add(key);

			// Perspective-solved slot (screen-space ring unprojected onto the
			// table); falls back to the legacy world-space ring without a rig.
			const solved = ringPoses?.[i];
			const [worldX, worldY, worldZ] = solved
				? solved.position
				: ringSlotWorldPose(seat, slot, i, radialScale, RING_STACK_STEP);
			const spinDeg = solved ? solved.spinDeg : baseSpinDeg + slot.rotateDeg;
			const slotScale = solved ? solved.scale : cardScale;
			const morphSource: [number, number, number] | null = morph ? (morph.poses[i] ?? null) : null;
			// A face-up slot only ever renders a card when its real meta is
			// registered too, so a withheld hand can never be inspected.
			const candidate = i < visibleFaceCount ? (handCards[i] ?? null) : null;
			const faceCard = i < visibleFaceCount ? (handCards[i] ?? null) : null;
			const faceMeta = faceCard
				? cardRegistry.cardMetaFor(key, storeGame.withCardState(faceCard))
				: null;

			const pose = cardRegistry.ensureEntry(
				key,
				{
					x: worldX,
					y: worldY,
					z: worldZ,
					spinDeg,
					flipDeg: 0,
					scale: slotScale,
					turned: faceCard === null,
					opacity: 1
				},
				faceMeta
			);

			cardRegistry.setPoseProvider(key, () => {
				const [tx, ty, tz] = solved
					? solved.position
					: ringSlotWorldPose(seat, slot, i, radialScale, RING_STACK_STEP);
				if (!morphSource) return [tx, ty, tz];
				return [
					morphSource[0] + (tx - morphSource[0]) * morphProgress,
					morphSource[1] + (ty - morphSource[1]) * morphProgress,
					morphSource[2] + (tz - morphSource[2]) * morphProgress
				];
			});

			if (morph) {
				// Drive the blend straight off the provider's progress every
				// frame. The displacement tween would otherwise fight it (both
				// write pose.x/y/z from a different target), so kill it once and
				// stay in-transit until the blend lands — that also stops the
				// idle re-sync from snapping the card to its ring pose early.
				displacementTweens.get(key)?.kill();
				displacementTweens.delete(key);

				const [sx, sy, sz] = morphSource ?? [worldX, worldY, worldZ];
				// Outgoing hand row → ring: in-plane spin eases from the row's
				// 0 to the ring slot's own orientation, and the card turns from
				// face (flipDeg 0) to back (180) across the same blend, rather
				// than snapping texture at a threshold. `turned: false` keeps
				// the face as the front texture so that flip is a real turn.
				cardRegistry.setPose(key, {
					x: sx + (worldX - sx) * morphProgress,
					y: sy + (worldY - sy) * morphProgress,
					z: sz + (worldZ - sz) * morphProgress,
					spinDeg: spinDeg * morphProgress,
					flipDeg: 180 * morphProgress,
					turned: false,
					scale: slotScale
				});
				cardRegistry.markInTransit(key, morphProgress < 1);
				continue;
			}

			if (!untrack(() => cardRegistry.isInTransit(key))) {
				cardRegistry.setPose(key, {
					scale: slotScale,
					turned: faceCard === null,
					// Clear any flip left by a morph that has since ended; the
					// ring rests flat whichever way it faces up.
					flipDeg: 0
				});
			}

			// INFO: measured untracked. This effect writes pose.x/z through its
			//       own displacement tween, so reading them reactively made every
			//       tween frame re-run the layout, kill the tween and start it
			//       over — a resizing window crawled the ring card instead of
			//       easing it. Every legitimate foreign move also changes a
			//       reactive input (rig, seat, ring poses), so the untrack hides
			//       only the write this effect itself caused.
			const dx = untrack(() => Math.hypot(pose.x - worldX, pose.z - worldZ));
			const dSpin = untrack(() => Math.abs(pose.spinDeg - spinDeg));
			const isFlightTransit =
				untrack(() => cardRegistry.isInTransit(key)) && !displacementTweens.has(key);

			if (!isFlightTransit) {
				if (dx > 0.01 || dSpin > 0.5) {
					displacementTweens.get(key)?.kill();
					const duration = storeAnimation.enabled
						? 0.22 / Math.max(0.1, storeAnimation.speedMultiplier)
						: 0;
					if (duration === 0) {
						cardRegistry.setPose(key, { x: worldX, y: worldY, z: worldZ, spinDeg });
						cardRegistry.markInTransit(key, false);
						displacementTweens.delete(key);
					} else {
						cardRegistry.markInTransit(key, true);
						const tween = gsap.to(pose, {
							x: worldX,
							y: worldY,
							z: worldZ,
							spinDeg,
							duration,
							ease: "power2.out",
							onUpdate: () => cardRegistry.bumpPose(key),
							onComplete: () => {
								displacementTweens.delete(key);
								cardRegistry.markInTransit(key, false);
								cardRegistry.applyIdlePoseIfNotInTransit(key);
							}
						});
						displacementTweens.set(key, tween);
					}
				} else if (!untrack(() => cardRegistry.isInTransit(key))) {
					cardRegistry.applyIdlePoseIfNotInTransit(key);
				}
			}
		}

		for (const prevKey of [...registeredKeys]) {
			if (!currentKeys.has(prevKey)) {
				displacementTweens.get(prevKey)?.kill();
				displacementTweens.delete(prevKey);
				registeredKeys.delete(prevKey);
				cardRegistry.removeEntry(prevKey);
			}
		}
		for (const key of currentKeys) registeredKeys.add(key);
	});

	// Face identity rides its own effect, so a snapshot that rebuilds every card
	// object updates the meta without re-solving a single ring pose.
	$effect(() => {
		if (!cardRegistry) return;
		const slots = ringCardsHidden ? [] : ringSlots;
		for (let i = 0; i < Math.min(visibleFaceCount, slots.length); i++) {
			const card = handCards[i];
			if (!card) continue;
			const key = `ring:${player.username}:${i}`;
			cardRegistry.registerCardMeta(
				key,
				cardRegistry.cardMetaFor(key, storeGame.withCardState(card))
			);
		}
	});

	$effect(() => {
		layoutArmed = true;
	});

	onDestroy(() => {
		avatarTexture?.dispose();
		for (const tween of displacementTweens.values()) {
			tween.kill();
		}
		displacementTweens.clear();
		if (!cardRegistry) return;
		for (const key of registeredKeys) {
			cardRegistry.removeEntry(key);
		}
		registeredKeys.clear();
	});

	// Hover, dim and target state are the only decorations a ring slot carries.
	// They move far more often than the ring, so they are published only when
	// their own signature changes — a repeated snapshot writes nothing.
	const decorationSignatures = new Map<string, string>();
	$effect(() => {
		if (!cardRegistry) return;
		const highlight = targetHighlightActive
			? { color: storeTheme.palette.targetHighlight, pulse: true }
			: isDebtTarget
				? { color: "#ff4a3a", pulse: true }
				: undefined;
		const onSelect = isValidTarget || isViewable ? handleSelect : undefined;
		const signature = `${dimmed ? 1 : 0}|${highlight?.color ?? "-"}|${onSelect ? 1 : 0}`;
		for (const key of registeredKeys) {
			if (decorationSignatures.get(key) === signature) continue;
			decorationSignatures.set(key, signature);
			cardRegistry.setDecoration(key, { dimmed, highlight, onSelect });
		}
		for (const key of decorationSignatures.keys()) {
			if (!registeredKeys.has(key)) decorationSignatures.delete(key);
		}
	});
</script>

<T.Group position.x={seat.x} position.z={seat.z} rotation.y={seat.rotationY}>
	{#if avatarTexture}
		<T.Sprite
			position={arcAnchorPos}
			scale={avatarScale}
			renderOrder={RENDER_ORDER.seatSprite}
			onclick={handleSelect}
			onpointerenter={() => (hovered = true)}
			onpointerleave={() => (hovered = false)}
		>
			<T.SpriteMaterial
				map={avatarTexture}
				color={tintColor}
				transparent
				alphaTest={0.05}
				depthWrite={false}
				toneMapped={false}
			/>
		</T.Sprite>
	{/if}

	<SkipMark3D position={arcAnchorPos} size={skipMarkSize} active={skipActive} token={skipToken} />

	{#if labelTexture && labelWorldSize > 0}
		<T.Sprite
			position={arcAnchorPos}
			scale={labelWorldSize}
			renderOrder={RENDER_ORDER.seatSprite}
			onpointerenter={() => (hovered = true)}
			onpointerleave={() => (hovered = false)}
		>
			<T.SpriteMaterial
				map={labelTexture}
				transparent
				depthWrite={false}
				toneMapped={false}
				opacity={labelOpacity}
			/>
		</T.Sprite>
	{/if}
</T.Group>
