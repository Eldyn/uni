/** Shared limits from the C++ expression library. */

/** An expression has at most this many nodes. */
export const MAXIMUM_EXPRESSION_NODES = 256;

/** Smallest signed 64-bit integer. */
export const INT64_MIN = -(2n ** 63n);

/** Largest signed 64-bit integer. */
export const INT64_MAX = 2n ** 63n - 1n;
