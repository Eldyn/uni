/**
 * @file targetAnchor.ts
 * @brief Resolve an animation target's username to the seat it should land on.
 *
 * GameBoard's target resolvers used to search `mappedOpponents` only. That list
 * omits the local player, so a bomb or any other entity aimed at the local
 * username missed every seat and fell back to the discard pile. The local
 * player is a destination too: they occupy the bottom seat, whose world anchor
 * is already in the board placement (`localSeatZ` / `localAvatarZ`, x = 0). Keeping the
 * decision in one pure helper means the seat anchor, card pose, front pose and
 * rotation helpers can no longer disagree about whether a name is a seat.
 */

import type { BoardPlacement } from "./boardPlacement";
import type { SeatPosition3D } from "./seatLayout3D";

/** One item of GameBoard's `mappedOpponents` (opponents only, never self). */
export interface TargetOpponent {
	player: { username: string };
}

export type TargetResolution =
	| { kind: "opponent"; seat: SeatPosition3D }
	| { kind: "local"; placement: BoardPlacement }
	| { kind: "unknown"; discard: [number, number, number] };

/**
 * Resolve `username` against the same inputs GameBoard uses for its seat
 * animation: the mapped opponents, their solved `seats3D`, and the board
 * board placement. The local player wins first — in spectator POV they can also be
 * present in `mappedOpponents`, but a target naming them must land on the local
 * seat regardless. `reportUnknown` is injected so the caller owns the warning
 * text and the helper stays pure.
 */
export function resolveTargetSeat(
	username: string,
	mappedOpponents: readonly TargetOpponent[],
	seats3D: readonly SeatPosition3D[],
	placement: BoardPlacement,
	localUsername: string | undefined,
	reportUnknown: (username: string) => void = () => {}
): TargetResolution {
	if (username === localUsername) return { kind: "local", placement };
	const index = mappedOpponents.findIndex((opponent) => opponent.player.username === username);
	const seat = index === -1 ? undefined : seats3D[index];
	if (seat) return { kind: "opponent", seat };
	const discard: [number, number, number] = [placement.discardX, 0, placement.discardZ];
	reportUnknown(username);
	return { kind: "unknown", discard };
}

/**
 * World anchor a card or entity flying to this target lands on.
 *
 * For the local player that is the hand row, not the avatar: the row is where
 * their cards actually sit, while `localAvatarZ` is only the portrait marker
 * above it. Landing an entity at the avatar would leave it floating over the
 * hand; landing it at the discard would misattribute it to the mat.
 */
export function targetSeatAnchor(resolution: TargetResolution): [number, number, number] {
	switch (resolution.kind) {
		case "opponent":
			return [resolution.seat.x, 0, resolution.seat.z];
		case "local":
			return [0, 0, resolution.placement.localSeatZ];
		case "unknown":
			return resolution.discard;
	}
}

/** In-plane spin, degrees, for a pose aimed at this target. */
export function targetSeatRotationDeg(resolution: TargetResolution): number {
	switch (resolution.kind) {
		case "opponent":
			return (resolution.seat.rotationY * 180) / Math.PI;
		default:
			return 0;
	}
}
