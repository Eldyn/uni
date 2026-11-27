/**
 * @file cardLayerDepth.ts
 * @brief A card's layer offsets in its own local space. The renderer scales
 *        these for pile cards so the deepest layer of one card stays below the
 *        base of the card above it; hand and flight cards use them unchanged.
 */

/** Background plane, at the card's own base depth. */
export const CARD_BG_Z = 0;
/** Inset or overlay art plane. */
export const CARD_ART_Z = 0.003;
/** Value plane. */
export const CARD_VALUE_Z = 0.005;
/** White border plane — the deepest layer of a face-up card. */
export const CARD_BORDER_Z = 0.007;
/** Highlight rim, behind the card base. */
export const CARD_HIGHLIGHT_Z = -0.006;
/** Largest upward offset; the pile invariant keeps this below the next base. */
export const MAX_CARD_LAYER_OFFSET = CARD_BORDER_Z;
