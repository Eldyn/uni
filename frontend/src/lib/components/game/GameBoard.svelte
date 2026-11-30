<script lang="ts" module>
	import type { MatchEventBeat } from "$stores/matchEventMap";

	/** A scripted beat source. With it set, the board is a view only: no input,
	 *  no overlays, no intro and no subscription to the live match feeds. */
	export interface GameBoardPreview {
		subscribeBeats: (cb: (beat: MatchEventBeat) => void) => () => void;
	}
</script>

<script lang="ts">
	import { untrack } from "svelte";
	import { Canvas } from "@threlte/core";
	import { storeGame, type GamePlayer } from "$stores/game.svelte";
	import { storeGameLoader } from "$stores/gameLoader.svelte";
	import { storeAnimation } from "$stores/animation.svelte";
	import { storeAffliction } from "$stores/affliction.svelte";
	import { storeFxBudget } from "$stores/fxBudget.svelte";
	import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";
	import { seatColorFor } from "$lib/palette";
	import { storeTheme } from "$stores/theme.svelte";
	import { createCardBus } from "./card-bus.svelte";
	import { createCardRegistry } from "./animation/cardRegistry.svelte";
	import {
		disableFlushProbe,
		enableFlushProbeDev,
		flushProbeBuildAllowed,
		flushProbeEnabled,
		flushProbeSnapshot,
		setQueueInput,
		setQueueTurn
	} from "./animation/flushProbe";
	import { EntityRuntime } from "./entity/entityRuntime.svelte";
	import { createMatchEventBeatController } from "./animation/matchEventController.svelte";
	import { createMatchIntroController } from "./animation/matchIntroController.svelte";
	import { shouldStartMatchIntro } from "./animation/matchIntroGate";
	import { storeMatchIntro } from "$stores/matchIntro.svelte";
	import { createGameLayoutContext, useGameLayoutContext } from "./game-layout-context.svelte";
	import Scene3D from "./three/Scene3D.svelte";
	import PostStack from "./three/post/PostStack.svelte";
	import DrawStackIndicator from "./DrawStackIndicator.svelte";
	import HeldDrawCard from "./HeldDrawCard.svelte";
	import TableBackdrop from "./TableBackdrop.svelte";
	import AccessibleHandControls from "./AccessibleHandControls.svelte";
	import { resetImpactEffects } from "./animation/impactReset";
	import { storeDamageFx } from "$stores/damageFx.svelte";
	import { storeWebglCapability } from "$stores/webglCapability.svelte";
	import { computeSceneGeometry } from "./layout/sceneGeometry";
	import { isPhoneLayout } from "./layout/seatLayout";
	import { devFixturePreset } from "../../dev/devFixturePreset.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeRenderSettings } from "$stores/renderSettings.svelte";
	import { storeSpectator } from "$stores/spectator.svelte";
	import { director } from "$stores/director.svelte";
	import { storeTableSpin, type HandMorph } from "$stores/tableSpin.svelte";
	import { storeTurnSkip } from "$stores/turnSkip.svelte";
	import { storeDirectionRing } from "$stores/directionRing.svelte";
	import {
		resolveViewedPlayer,
		rotatedOpponentsFor,
		hiddenBackCountFor
	} from "./layout/spectatorPov";
	import { boardRotationFor } from "./layout/boardRotation";
	import { handSlotPose } from "./layout/handSlotPose";
	import { worldToScreenPercent } from "./layout/screenProjection";
	import { drawPileTopPose } from "./layout/drawPile";
	import { DRAW_HOVER_LIFT } from "./animation/baseBeats.svelte";
	import { storeBoardCamera } from "$stores/boardCamera.svelte";
	import type { BoardPlacement } from "./layout/boardPlacement";
	import type { SeatPosition3D } from "./layout/seatLayout3D";
	import {
		RING_STACK_STEP,
		ringRadialScale,
		computeHandRingSlots,
		ringSlotWorldPose,
		opponentFrontWorldPose
	} from "./layout/handRing";
	import { computeOpponentRingPoses } from "./layout/seatRingPerspective";
	import {
		resolveTargetSeat,
		targetSeatAnchor,
		targetSeatRotationDeg,
		type TargetResolution
	} from "./layout/targetAnchor";
	import { storeAuth } from "$stores/auth.svelte";
	import { useCosmeticView } from "$lib/cosmetics/cosmeticView.svelte";
	import { createWinFxLatch, didLocalPlayerWin, fireCosmeticFx } from "$lib/cosmetics/fxHooks";
	import { BindingRegistry } from "$lib/presentation/eventBindings";

	let { preview }: { preview?: GameBoardPreview } = $props();
	const previewSource = untrack(() => preview);
	const isPreview = previewSource !== undefined;

	const cosmeticView = useCosmeticView();
	const bus = createCardBus();
	// One shared entity runtime: the step renderers spawn into the exact
	// instance the entity renderer will observe and tick. Its cap
	// comes from the runtime budget store, not a hardcoded default, and the
	// camera owner receives the impulses the `camera.*` components fire.
	const entityRuntime = new EntityRuntime({
		maxEntities: storeFxBudget.maxEntities,
		impulses: storeCameraImpulse
	});
	const cardRegistry = createCardRegistry(entityRuntime);
	// the affliction subsystem bootstraps from the `defs` packet's
	// entities/presentations and drives the read-only face-override channel the
	// card renderer consults. Disposed on match teardown via the effect below.
	const disposeAffliction = isPreview
		? () => {}
		: storeAffliction.bind(entityRuntime, (cb) => storeGame.onMatchEvent(cb), storeGame.lastDefs);
	$effect(() => {
		storeAffliction.enabled = storeAnimation.enabled;
	});
	$effect(() => disposeAffliction);
	const layout = useGameLayoutContext() ?? createGameLayoutContext();

	// Creeping tension vignette: while local victim sits in response window waiting on
	// draw debt, the red vignette creeps darker, thicker, and pulses faster as the deadline nears.
	let debtTimer = $derived(storeGame.isDebtVictim ? storeGame.activeTimer : null);
	let debtNow = $state(Date.now());

	$effect(() => {
		if (debtTimer === null) return;
		debtNow = Date.now();
		const interval = storeWebglCapability.reducedMotion ? 250 : 50;
		const id = setInterval(() => (debtNow = Date.now()), interval);
		return () => clearInterval(id);
	});

	let tensionProgress = $derived.by(() => {
		if (!debtTimer || debtTimer.durationMs <= 0) return 0;
		const raw = Math.min(
			1,
			Math.max(0, 1 - (debtTimer.deadlineAt - debtNow) / debtTimer.durationMs)
		);
		return storeWebglCapability.reducedMotion ? Math.floor(raw * 5) / 5 : raw;
	});

	let vignetteStyle = $derived.by(() => {
		if (!storeGame.isDebtVictim) return undefined;
		const inner = 45 - tensionProgress * 30; // 45% -> 15%
		const mid = 75 - tensionProgress * 30; // 75% -> 45%
		const midAlpha = 0.35 + tensionProgress * 0.4; // 0.35 -> 0.75
		const edgeAlpha = 0.75 + tensionProgress * 0.2; // 0.75 -> 0.95
		const pulseSpeed = 2 - tensionProgress * 1.3; // 2s -> 0.7s

		return [
			`--vignette-inner: ${inner.toFixed(1)}%`,
			`--vignette-mid: ${mid.toFixed(1)}%`,
			`--vignette-mid-alpha: ${midAlpha.toFixed(2)}`,
			`--vignette-edge-alpha: ${edgeAlpha.toFixed(2)}`,
			`--vignette-pulse-duration: ${pulseSpeed.toFixed(2)}s`
		].join("; ");
	});

	// On touch, playing is a two-step gesture: pick a card in the hand, then tap
	// the discard pile to commit it; on keyboard, Enter does the same two steps.
	// The selection lives here, above both Scene3D (the hand + pile) and
	// AccessibleHandControls (the keyboard path), because all three need to
	// agree on what's picked. Hover devices skip it entirely and play on click,
	// so the selection simply stays null there.
	let selectedCardId = $state<number | null>(devFixturePreset.selectId);
	// The keyboard-focused card, from AccessibleHandControls — threaded down
	// into the 3D hand so Tab/Arrow navigation lifts/highlights a card the same
	// way a mouse hover does.
	let keyboardFocusId = $state<number | null>(null);

	function handleSelectionChange(id: number | null) {
		selectedCardId = id;
		if (id !== null && storeRenderSettings.syncCursorOnClick) {
			keyboardFocusId = id;
		}
	}

	// Nothing stays picked across a turn boundary; coming back to your turn with a
	// stale card already armed is how you play a card you never meant to. A
	// response window is the exception: its responders act out of turn.
	$effect(() => {
		const isLocalTurn = storeGame.state?.current_turn === storeGame.localPlayer?.username;
		if (!isLocalTurn && !storeGame.isWindowResponder) selectedCardId = null;
	});

	// INFO: the animation-queue probe reports the backlog against the turn it
	//       built up under, and whether the player could act while it drained.
	//       The reads below are behind the probe check, so a normal board pays
	//       one boolean per run and subscribes to nothing new while it is off.
	$effect(() => {
		if (!flushProbeEnabled()) return;
		const state = storeGame.state;
		// INFO: a turn is a move, not a player: a skip, a reverse or a
		//       two-player game gives the same player another turn without the
		//       username ever changing, so the marker carries the table state
		//       that moved.
		setQueueTurn(
			state?.current_turn ?? null,
			state
				? [
						state.current_turn,
						state.top_card?.id ?? -1,
						state.discard_pile_size ?? 0,
						state.pending_draws,
						state.play_direction
					].join("|")
				: null
		);
		setQueueInput(
			!isPreview &&
				!storeGame.isSpectator &&
				!storeGame.isActionPending &&
				(state?.current_turn === storeGame.localPlayer?.username || storeGame.isWindowResponder)
		);
	});

	// INFO: the only way to turn the probe on in the app is deliberate: load
	//       the board with ?flush=1, or call window.__uniProbe.enable() from the
	//       console. Unmount stops a probe this board started, so the report
	//       interval cannot outlive the route.
	$effect(() => {
		if (!flushProbeBuildAllowed()) return;
		let startedHere = false;
		const hook = {
			enable: () => {
				startedHere = true;
				enableFlushProbeDev();
			},
			disable: disableFlushProbe,
			snapshot: flushProbeSnapshot
		};
		const scope = window as unknown as { __uniProbe?: typeof hook };
		scope.__uniProbe = hook;
		if (new URLSearchParams(window.location.search).get("flush") === "1") hook.enable();
		return () => {
			if (scope.__uniProbe === hook) delete scope.__uniProbe;
			if (startedHere) disableFlushProbe();
		};
	});

	function play(cardId: number) {
		if (isPreview || storeGame.isActionPending) return;
		storeGame.playCard(cardId);
		selectedCardId = null;
	}

	// The camera's aspect ratio must match the canvas's actual rendered box,
	// not the raw window — GameScreen.svelte's HUD row shrinks
	// .game-board-container below window.innerHeight, and the mismatch
	// otherwise clips content (the local hand) at the true bottom edge.
	let sceneWidth = $state(0);
	let sceneHeight = $state(0);
	let sceneViewport = $derived({
		width: sceneWidth || layout.viewport.width,
		height: sceneHeight || layout.viewport.height,
		orientation: layout.viewport.orientation
	});

	// Seat-position color, not a UNO card color: cycles through the 4 game
	// colors regardless of player count. Dropped in favor of a real
	// player-picked character color in a future pass.
	function colorFor(username: string | undefined): string {
		const idx = storeGame.state?.players?.findIndex((p) => p.username === username) ?? -1;
		return seatColorFor(idx, storeTheme.scheme);
	}

	// Rotate the player list so opponents read in turn order starting right
	// after the POV player (yourself normally, or the viewed player as a
	// spectator), then hand that list + the current viewport to the Threlte
	// scene's own seat solver (layout/seatLayout3D.ts). Anchoring the spectator
	// ring on the viewed player is what makes their POV read as a rotation: the
	// viewed player occupies the local seat, and their true neighbours stay to
	// either side, instead of the ring keeping the server's raw order (which
	// looks like the viewed and previously-viewed players simply swapped).
	// Spectator POV comes from the spin controller's committed `renderPov`, so
	// the ring only re-anchors once a spin has actually landed on the new seat.
	const povUsername = $derived(
		storeGame.isSpectator ? storeTableSpin.renderPov : (storeGame.localPlayer?.username ?? null)
	);
	let mappedOpponents = $derived.by(() =>
		rotatedOpponentsFor(storeGame.state?.players ?? [], povUsername)
			.filter((player) => !$director.hidePlayers.includes(player.username))
			.map((player) => ({ player }))
	);

	// Single source of truth for the scene's camera/seat/pile geometry — Scene3D
	// draws from this same object (passed down as a prop below), so the pile
	// anchors below and the actual WebGL scene can never disagree about where
	// the piles really sit (see layout/sceneGeometry.ts's file doc).
	// INFO: keyed on the seat count, not the array: every snapshot builds a new
	//       `mappedOpponents`, and a new geometry object rebuilds every plane and
	//       moves the camera on each turn.
	const opponentCount = $derived(mappedOpponents.length);
	let geometry = $derived(computeSceneGeometry(sceneViewport, opponentCount));
	$effect(() => {
		layout.geometry = geometry;
	});

	// The owner's parked drawn card, playable by pointer through a DOM hit
	// target laid over it (HeldDrawCard). The card id only ever reaches its
	// owner, so its presence already means "this client is the chooser".
	let heldDrawCardId = $derived.by(() => {
		const pending = storeGame.state?.pendingPlayDrawn;
		if (!pending || pending.card === undefined) return null;
		if (pending.player !== storeGame.localPlayer?.username) return null;
		return pending.card;
	});

	let sceneLayerEl = $state<HTMLDivElement | null>(null);
	// How close (in viewport percent) a released drag must be to the discard
	// pile's projected centre to count as dropped on it.
	const DISCARD_SCREEN_RADIUS_PERCENT = 12;

	// Screen position of the parked card, projected from the same draw-pile top
	// the controller parks its pose at. Null until the scene camera exists.
	let heldDrawScreen = $derived.by(() => {
		const cardId = heldDrawCardId;
		const camera = storeBoardCamera.camera;
		if (cardId === null || !camera) return null;
		const pileSize = Math.max((storeGame.state?.draw_pile_size ?? 0) + 1, 1);
		const [x, y, z] = drawPileTopPose(
			geometry.placement,
			pileSize,
			storeRenderSettings.drawPileThickness,
			bus.getDrawPileHoverDipZ()
		);
		return worldToScreenPercent(camera, x, y + DRAW_HOVER_LIFT, z);
	});

	/** True when a pointer released at `(clientX, clientY)` is over the discard
	 *  pile. Falls back to true without a camera (headless/tests), so a drag is
	 *  still treated as a play. */
	function heldDropOverDiscard(clientX: number, clientY: number): boolean {
		const camera = storeBoardCamera.camera;
		const rect = sceneLayerEl?.getBoundingClientRect();
		if (!camera || !rect || rect.width === 0 || rect.height === 0) return true;
		const discard = worldToScreenPercent(
			camera,
			geometry.placement.discardX,
			0,
			geometry.placement.discardZ
		);
		const xPercent = ((clientX - rect.left) / rect.width) * 100;
		const yPercent = ((clientY - rect.top) / rect.height) * 100;
		return (
			Math.hypot(xPercent - discard.leftPercent, yPercent - discard.topPercent) <=
			DISCARD_SCREEN_RADIUS_PERCENT
		);
	}

	// The incoming POV's hand arc, as it reads once their seat has swept down
	// to the bottom pivot: the same ring/radial sizing Scene3D draws a seat with,
	// but anchored on the local avatar pose. `open` only when a spectator can
	// actually see the faces (not a bot, and nothing withheld by the server).
	function buildIncomingMorph(
		players: readonly GamePlayer[],
		username: string,
		bottomPose: SeatPosition3D,
		opponentCardScale: number,
		opponentAvatarWorld: number
	): HandMorph | null {
		const player = players.find((p) => p.username === username);
		if (!player) return null;
		const count = player.card_count;
		if (count <= 0) return null;
		const radial = ringRadialScale(opponentAvatarWorld, opponentCardScale);
		const slots = computeHandRingSlots(count);
		const poses = slots.map((slot, i) => {
			const [x, y, z] = ringSlotWorldPose(bottomPose, slot, i, radial, RING_STACK_STEP);
			return [x, y, z] as [number, number, number];
		});
		// The ring slot's own spin is what PlayerSeat3D would give these cards;
		// the incoming hand blends from it to the row's 0. The bottom pivot is
		// the local avatar pose, whose rotationY is 0 — hence the 180 base.
		const baseSpinDeg = (bottomPose.rotationY * 180) / Math.PI + 180;
		const spinDegs = slots.map((slot) => baseSpinDeg + slot.rotateDeg);
		return { username, poses, spinDegs, open: !player.is_bot && hiddenBackCountFor(player) === 0 };
	}

	// The outgoing POV's hand is the local hand row as currently laid out; its
	// morph target is that same row's slot poses, so the controller can fly
	// those cards out to wherever the ring sends them.
	function buildOutgoingMorph(
		players: readonly GamePlayer[],
		username: string,
		placement: BoardPlacement
	): HandMorph | null {
		const player = players.find((p) => p.username === username);
		if (!player) return null;
		const count = player.card_count;
		if (count <= 0) return null;
		const snapshot = bus.localHandSnapshot ?? {
			orderIds: [],
			scrollEm: 0,
			maxHalfSpanEm: Infinity
		};
		const poses = Array.from({ length: count }, (_, i) =>
			handSlotPose(i, count, snapshot, placement)
		);
		return { username, poses, open: false };
	}

	// Roster/viewport guard: a spin is choreographed against the ring it started
	// with, so a roster change or a viewport re-orientation mid-flight leaves its
	// from/to geometry stale. Settle instantly on the target instead. The
	// previous roster/seat-count/orientation live in local state so only an
	// actual change (not this effect's own re-runs) trips the guard: the first
	// run records the current values, and `cancelAndCommit` clears `active`, so
	// the follow-up run sees `active === false` and cannot retrigger itself. The
	// syncTarget effect below turns the resulting renderPov commit into a no-op.
	let guardRosterKey = "";
	let guardSeatCount = 0;
	let guardPhoneLayout = isPhoneLayout(sceneViewport);
	$effect(() => {
		const players = storeGame.state?.players ?? [];
		const rosterKey = players.map((p) => p.username).join("\u0000");
		const seatCount = players.length;
		const phoneLayout = isPhoneLayout(sceneViewport);
		const changed =
			rosterKey !== guardRosterKey ||
			seatCount !== guardSeatCount ||
			phoneLayout !== guardPhoneLayout;
		guardRosterKey = rosterKey;
		guardSeatCount = seatCount;
		guardPhoneLayout = phoneLayout;
		if (changed && storeTableSpin.active) storeTableSpin.cancelAndCommit();
	});

	// Drives the spectator table-spin controller from the resolved POV. The
	// outgoing arrangement is `renderPov` (what is actually on screen); the
	// target is resolved fresh. `targetGeometry` is recomputed here from the
	// target rather than read off the renderPov-derived `geometry` above, so
	// this effect does not depend on its own output. Committing a new renderPov
	// re-runs the effect exactly once, and the controller's `target === renderPov`
	// guard turns that re-run into a no-op.
	$effect(() => {
		const players = storeGame.state?.players ?? [];
		const target = storeGame.isSpectator
			? (resolveViewedPlayer(players, storeSpectator.viewedUsername, storeGame.state?.current_turn)
					?.username ?? null)
			: (storeGame.localPlayer?.username ?? null);

		const from = storeTableSpin.transition?.to ?? storeTableSpin.renderPov ?? target;
		if (from === null || target === null) {
			storeTableSpin.syncTarget(target, target ? [target] : [], 0, null, null);
			return;
		}
		const fromOpponents = rotatedOpponentsFor(players, from);
		const order = [from, ...fromOpponents.map((p) => p.username)];
		const targetGeometry = computeSceneGeometry(sceneViewport, order.length - 1);
		const placement = targetGeometry.placement;
		const bottomPose = { x: 0, z: placement.localAvatarZ, rotationY: 0 };
		// The whole table turns by the incoming seat's own bearing to the bottom
		// pivot — the seat's world position swings down to where the local seat
		// sits. No per-seat orbital math any more; see boardRotation.ts.
		const toIndex = order.indexOf(target);
		const toSeat = toIndex > 0 ? targetGeometry.seats3D[toIndex - 1] : undefined;
		const spinAngle = toSeat ? boardRotationFor(toSeat, bottomPose) : 0;

		const incoming = buildIncomingMorph(
			players,
			target,
			bottomPose,
			targetGeometry.opponentCardScale,
			targetGeometry.opponentAvatarWorld
		);
		const outgoing = buildOutgoingMorph(players, from, placement);

		storeTableSpin.syncTarget(target, order, spinAngle, incoming, outgoing);
	});

	// Shared animation resolvers — the live event controller and the match-intro
	// controller both read placement/opponent geometry through these, so a
	// played card and a dealt card can never disagree about where a seat is.
	const getPlacement = () => geometry.placement;
	const getOpponentCardScale = () => geometry.opponentCardScale;
	// One resolver for every seat-targeting helper. Only the seat anchor warns,
	// as before; the other helpers fall back silently for a genuinely unknown
	// name so one bad beat does not emit four copies of the same warning.
	const resolveTarget = (username: string, warn = false): TargetResolution =>
		resolveTargetSeat(
			username,
			mappedOpponents,
			geometry.seats3D,
			geometry.placement,
			storeGame.localPlayer?.username,
			warn
				? (name) =>
						console.warn(
							`GameBoard: no seat found for opponent "${name}" — falling back to discard pile.`
						)
				: undefined
		);
	const getOpponentSeatRotationDeg = (username: string) =>
		targetSeatRotationDeg(resolveTarget(username));
	const getOpponentCardPose = (username: string, cardCount: number, slotIndex: number) => {
		const target = resolveTarget(username);
		if (target.kind === "local") {
			// A self-target belongs on the local hand row. Cards in that row
			// lie flat, so the slot's pose is the landing pose (spin 0).
			const snapshot = bus.localHandSnapshot ?? {
				orderIds: [],
				scrollEm: 0,
				maxHalfSpanEm: Infinity
			};
			return {
				position: handSlotPose(slotIndex, cardCount, snapshot, geometry.placement),
				spinDeg: 0
			};
		}
		if (target.kind === "opponent") {
			const seat = target.seat;
			// Must match PlayerSeat3D's own ring placement exactly, or a card
			// flying to an opponent's hand lands beside it: same perspective-
			// solved screen-space ring (seatRingPerspective.ts).
			const poses = computeOpponentRingPoses(
				geometry.rig,
				sceneViewport,
				seat,
				geometry.opponentAvatarWorld,
				geometry.opponentCardScale,
				cardCount
			);
			const pose = poses[Math.min(poses.length - 1, Math.max(0, slotIndex))];
			if (!pose) {
				return { position: [0, 0, 0] as [number, number, number], spinDeg: 0 };
			}
			return { position: pose.position, spinDeg: pose.spinDeg };
		}
		return { position: targetSeatAnchor(target), spinDeg: 0 };
	};

	const controller = createMatchEventBeatController({
		bus,
		cardRegistry,
		getPlacement,
		subscribeDesync: isPreview ? undefined : (cb) => storeGame.onDesync(cb),
		subscribeTail: isPreview ? undefined : (cb) => storeGame.onTail(cb),
		getOpponentCardScale,
		getOpponentSeatAnchor: (username) => targetSeatAnchor(resolveTarget(username, true)),
		getOpponentSeatRotationDeg,
		getOpponentCardPose,
		getOpponentFrontPose: (username) => {
			const target = resolveTarget(username);
			if (target.kind === "opponent") {
				return opponentFrontWorldPose(
					target.seat,
					geometry.opponentAvatarWorld,
					geometry.opponentCardScale
				);
			}
			if (target.kind === "local") {
				// The local front pose sits at the avatar marker, facing the mat
				// like an opponent's front pose (their seat rotation is 0).
				return {
					position: [0, 0.05, geometry.placement.localAvatarZ] as [number, number, number],
					spinDeg: 180
				};
			}
			return { position: targetSeatAnchor(target), spinDeg: 0 };
		},
		subscribeBeats: previewSource
			? previewSource.subscribeBeats
			: (cb) => storeGame.onMatchEventBeat(cb),
		onLocalDraw: (beat) => fireCosmeticFx("draw", cosmeticView, { beat }),
		// INFO: an empty registry keeps a preview silent and out of the play
		//       log, even when stale bindings of an old match remain.
		bindings: isPreview ? new BindingRegistry() : undefined
	});

	// INFO: a preview fires its win fx from its own script, never from here.
	if (!isPreview) {
		const updateWinFx = createWinFxLatch(() => fireCosmeticFx("win", cosmeticView));
		$effect(() => {
			const won = didLocalPlayerWin(storeGame.state, storeAuth.username, storeGame.raceOutcome);
			untrack(() => updateWinFx(won));
		});
	}

	const introController = createMatchIntroController({
		bus,
		cardRegistry,
		getPlacement,
		getOpponentCardScale,
		getOpponentCardPose
	});

	const disposeController = controller.dispose;
	$effect(() => disposeController);

	// INFO: the store cannot reach Svelte context; mirror every live card
	//       state delta into the registry so existing flight handles redraw.
	$effect(() =>
		storeGame.onCardState((card) =>
			cardRegistry.updateCardState(String(card.id), card.members ?? {}, card.properties ?? {})
		)
	);

	// INFO: kill the registry's GSAP timelines on board teardown too — a
	//       teardown mid-flight would otherwise leave them ticking.
	$effect(() => () => cardRegistry.dispose());

	$effect(() => () => introController.dispose());

	// INFO: a fresh `match_start` sets `matchIntroPending`, but the cinematic
	// only starts once the server's ready barrier opens (`matchBegun`) AND the
	// loading screen has unmounted — the loader keeps covering the board until
	// its minimum cycle finishes, so starting on `introReady` alone plays the
	// deal where the player cannot see it. Reading `storeGameLoader.shown`
	// makes this effect re-run to start the intro once the loader hides.
	// Consume-and-clear the pending flag here so a re-run can never start it
	// twice.
	$effect(() => {
		if (isPreview) return;
		const state = storeGame.state;
		if (
			shouldStartMatchIntro({
				hasState: state !== null,
				introReady: storeGame.introReady,
				loaderShown: storeGameLoader.shown
			}) &&
			state
		) {
			storeGame.matchIntroPending = false;
			// A fresh match reuses this same mounted controller — drop any wild
			// ripple still waiting on a colour pick from the match that just
			// ended, so it can never fire against the new match's geometry.
			controller.resetPendingWildRipple();
			controller.resetPlayLog();
			controller.resetTurnMotion();
			storeDirectionRing.set(state.play_direction);
			introController.start(state).catch((err) => {
				console.error("GameBoard: match-intro cinematic failed", err);
			});
		}
	});

	// INFO: non-beat state sync (active type, in-flight decoration, initial
	// discard seed) runs on every snapshot; the beats themselves are drained by
	// the store after the snapshot is applied.
	$effect(() => {
		storeGame.state;
		controller.syncState();
	});

	// INFO: a match_event seq gap means a beat was missed; flush the queue to
	// its end state instead of animating a stale backlog. Also snaps the ring
	// and turn pulse, and resyncs the ring's direction from the live snapshot.
	$effect(() => {
		if (isPreview) return;
		return storeGame.onDesync(() =>
			controller.settleBoardAnimations(storeGame.state?.play_direction ?? 1)
		);
	});

	// Escape toggles the mini settings modal from the gamescreen.
	$effect(() => {
		if (isPreview) return;
		function onWindowKeydown(event: KeyboardEvent) {
			if (event.target instanceof HTMLInputElement) return;
			if (event.key === "Escape") {
				if (storeNavigation.isSettingsOpen) {
					storeNavigation.closeSettings();
				} else {
					storeNavigation.openSettings();
				}
			}
		}
		window.addEventListener("keydown", onWindowKeydown);
		return () => window.removeEventListener("keydown", onWindowKeydown);
	});

	function skipAnimations() {
		if (storeMatchIntro.active) {
			introController.skip();
			return;
		}
		cardRegistry.skipCurrent();
		storeTableSpin.skip();
		storeTurnSkip.skip();
	}

	// INFO: a board torn down mid-impact must not leave the camera punched.
	$effect(() => resetImpactEffects);

	// A backgrounded tab still receives state updates (and so still queues
	// beats) while nobody is watching. Flush on both transitions: hiding
	// drains what's already queued, and returning drains anything that
	// queued up *after* that first flush while still backgrounded — without
	// the second flush, that backlog plays through the moment focus returns.
	$effect(() => {
		function onVisibilityChange() {
			controller.settleBoardAnimations(storeGame.state?.play_direction ?? 1);
		}
		document.addEventListener("visibilitychange", onVisibilityChange);
		return () => document.removeEventListener("visibilitychange", onVisibilityChange);
	});
</script>

{#if !isPreview}
	<DrawStackIndicator />
{/if}
{#if !isPreview && !storeGame.isSpectator}
	<AccessibleHandControls
		{bus}
		selectedId={selectedCardId}
		onSelectionChange={handleSelectionChange}
		onPlay={play}
		focusedId={keyboardFocusId}
		onFocusChange={(id) => (keyboardFocusId = id)}
	/>
{/if}

<div class="game-field" class:portrait={isPhoneLayout(layout.viewport)}>
	<!-- svelte-ignore a11y_no_static_element_interactions -->
	<div
		class="scene-layer"
		class:preview={isPreview}
		inert={isPreview}
		bind:this={sceneLayerEl}
		bind:clientWidth={sceneWidth}
		bind:clientHeight={sceneHeight}
		onpointerdown={isPreview ? undefined : skipAnimations}
		oncontextmenu={(event) => event.preventDefault()}
	>
		<TableBackdrop />
		<Canvas autoRender={false}>
			<Scene3D
				{mappedOpponents}
				viewport={sceneViewport}
				{geometry}
				{colorFor}
				selectedId={selectedCardId}
				onSelectionChange={handleSelectionChange}
				onPlay={play}
				focusedId={keyboardFocusId}
				onPointerHover={() => (keyboardFocusId = null)}
				{entityRuntime}
				readOnly={isPreview}
				releaseContext={isPreview}
			/>
			<PostStack />
		</Canvas>
		<div
			class="screen-vignette"
			class:debt-danger={storeGame.isDebtVictim}
			style={vignetteStyle}
			aria-hidden="true"
		></div>
		{#if storeDamageFx.flashOpacity > 0}
			<div
				class="damage-overlay"
				style:opacity={storeDamageFx.flashOpacity}
				style:--flash-rgb={storeDamageFx.flashColor}
				style:--flash-inner-rgb={storeDamageFx.flashInnerColor}
				style:--flash-edge-rgb={storeDamageFx.flashEdgeColor}
				aria-hidden="true"
			></div>
		{/if}
		{#if !isPreview && heldDrawCardId !== null && heldDrawScreen}
			<HeldDrawCard
				cardId={heldDrawCardId}
				leftPercent={heldDrawScreen.leftPercent}
				topPercent={heldDrawScreen.topPercent}
				isOverDiscard={heldDropOverDiscard}
				onPlay={play}
			/>
		{/if}
	</div>
</div>

<style>
	:root {
		--cardSize: 5em;
		--shadowColor: rgba(0, 0, 0, 0.16);
	}

	/* Shrink cards on narrow/short viewports so the ring/rails and hand never
	   outgrow the screen; seatLayout.ts + PlayerHand's overlap step already
	   handle count-based fitting, this handles viewport-based fitting. */
	@media (max-width: 640px), (max-height: 480px) {
		:root {
			--cardSize: 3.2em;
		}
	}

	.game-field {
		position: relative;
		z-index: 2;
		width: 100%;
		height: 100%;
		-webkit-user-select: none;
		user-select: none;
	}

	.scene-layer {
		position: absolute;
		inset: 0;
		touch-action: none;
	}

	.scene-layer.preview {
		pointer-events: none;
	}

	.scene-layer :global(canvas) {
		width: 100%;
		height: 100%;
		display: block;
		touch-action: none;
	}

	.screen-vignette {
		position: absolute;
		inset: 0;
		pointer-events: none;
		background: radial-gradient(
			ellipse at center,
			rgba(0, 0, 0, 0) 50%,
			rgba(0, 0, 0, 0.25) 80%,
			rgba(0, 0, 0, 0.55) 100%
		);
		z-index: 2;
		transition: background 0.4s ease;
	}

	.screen-vignette.debt-danger {
		background: radial-gradient(
			ellipse at center,
			rgba(255, 0, 0, 0) var(--vignette-inner, 40%),
			rgba(140, 10, 0, var(--vignette-mid-alpha, 0.35)) var(--vignette-mid, 75%),
			rgba(70, 0, 0, var(--vignette-edge-alpha, 0.75)) 100%
		);
		animation: vignette-danger-pulse var(--vignette-pulse-duration, 2s) ease-in-out infinite
			alternate;
	}

	.damage-overlay {
		position: absolute;
		inset: 0;
		pointer-events: none;
		background: radial-gradient(
			ellipse at center,
			rgba(var(--flash-inner-rgb, 255, 0, 0), 0.1) 25%,
			rgba(var(--flash-rgb, 255, 20, 20), 0.55) 70%,
			rgba(var(--flash-edge-rgb, 180, 0, 0), 0.9) 100%
		);
		z-index: 3;
	}

	@keyframes vignette-danger-pulse {
		0% {
			opacity: 0.75;
		}
		100% {
			opacity: 1;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.screen-vignette.debt-danger {
			animation: none;
		}
	}
</style>
