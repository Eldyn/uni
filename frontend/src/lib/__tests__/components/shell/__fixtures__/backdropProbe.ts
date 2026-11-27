/** What the mocked ShopBackdrop saw, shared between the mock and the test. */
export interface BackdropEntry {
	readonly id: number;
	readonly dim: number;
}

export const backdropProbe = {
	mounts: 0,
	unmounts: 0,
	nextId: 0,
	/** Mounted backdrops, in mount order. */
	live: [] as BackdropEntry[],
	reset(): void {
		this.mounts = 0;
		this.unmounts = 0;
		this.nextId = 0;
		this.live = [];
	}
};
