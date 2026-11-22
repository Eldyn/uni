/**
 * @file spriteSheet.ts
 * @brief Pure parsing and frame math for one sprite-sheet image.
 *
 * A sheet is a grid on `visual.sprite.sheet`. Named clips are inclusive
 * column ranges inside one row. The implicit `default` clip spans the used
 * frames in reading order. The renderer only needs absolute frame indices and
 * a UV rect; no three.js import lives here.
 */

export const MAX_SHEET_COLUMNS = 64;
export const MAX_SHEET_ROWS = 64;
export const MAX_SHEET_FRAMES = 256;
export const MAX_SHEET_CLIPS = 16;
export const MAX_SHEET_FPS = 60;
export const DEFAULT_SHEET_FPS = 10;

export interface SpriteClip {
	name: string;
	/** Absolute frame index, inclusive. */
	from: number;
	to: number;
	fps: number;
	loop: boolean;
}

export interface SpriteSheet {
	columns: number;
	rows: number;
	count: number;
	fps: number;
	loop: boolean;
	clips: SpriteClip[];
}

export interface SpriteFrame {
	row: number;
	column: number;
}

export interface SpriteUv {
	offsetX: number;
	offsetY: number;
	repeatX: number;
	repeatY: number;
}

function intIn(value: unknown, min: number, max: number): number | null {
	if (typeof value !== "number" || !Number.isFinite(value) || !Number.isInteger(value)) {
		return null;
	}
	return value < min || value > max ? null : value;
}

function fpsIn(value: unknown): number {
	if (typeof value !== "number" || !Number.isFinite(value) || value <= 0) {
		return DEFAULT_SHEET_FPS;
	}
	return Math.min(value, MAX_SHEET_FPS);
}

function parseClip(name: string, value: unknown, sheet: SpriteSheet): SpriteClip | null {
	if (name.length === 0 || name.length > 64) return null;
	if (value === null || typeof value !== "object") return null;
	const raw = value as Record<string, unknown>;
	const row = intIn(raw.row ?? 0, 0, sheet.rows - 1);
	if (row === null) return null;
	const from = intIn(raw.from ?? 0, 0, sheet.columns - 1);
	const to = intIn(raw.to ?? sheet.columns - 1, 0, sheet.columns - 1);
	if (from === null || to === null || from > to) return null;
	const absoluteFrom = row * sheet.columns + from;
	const absoluteTo = row * sheet.columns + to;
	if (absoluteTo >= sheet.count) return null;
	return {
		name,
		from: absoluteFrom,
		to: absoluteTo,
		fps: fpsIn(raw.fps ?? sheet.fps),
		loop: typeof raw.loop === "boolean" ? raw.loop : sheet.loop
	};
}

export function parseSpriteSheet(value: unknown): SpriteSheet | null {
	if (value === null || typeof value !== "object") return null;
	const raw = value as Record<string, unknown>;
	const columns = intIn(raw.columns, 1, MAX_SHEET_COLUMNS);
	const rows = intIn(raw.rows, 1, MAX_SHEET_ROWS);
	if (columns === null || rows === null) return null;
	const maxCount = Math.min(columns * rows, MAX_SHEET_FRAMES);
	const requested = raw.count === undefined ? maxCount : Number(raw.count);
	const count =
		Number.isFinite(requested) && requested >= 1 ? Math.min(Math.floor(requested), maxCount) : 1;
	const sheet: SpriteSheet = {
		columns,
		rows,
		count,
		fps: fpsIn(raw.fps),
		loop: typeof raw.loop === "boolean" ? raw.loop : true,
		clips: []
	};
	const rawClips = raw.clips;
	if (rawClips !== null && typeof rawClips === "object") {
		for (const [name, clip] of Object.entries(rawClips as Record<string, unknown>)) {
			if (sheet.clips.length >= MAX_SHEET_CLIPS) break;
			const parsed = parseClip(name, clip, sheet);
			if (parsed !== null) sheet.clips.push(parsed);
		}
	}
	if (sheet.clips.length === 0) {
		sheet.clips.push({
			name: "default",
			from: 0,
			to: count - 1,
			fps: sheet.fps,
			loop: sheet.loop
		});
	}
	return sheet;
}

export function sheetClip(sheet: SpriteSheet, name: string | undefined): SpriteClip | null {
	if (name === undefined) return sheet.clips[0] ?? null;
	return sheet.clips.find((clip) => clip.name === name) ?? null;
}

export function frameIndexAt(clip: SpriteClip, elapsedSeconds: number): number {
	const span = clip.to - clip.from + 1;
	const elapsed = Number.isFinite(elapsedSeconds) ? Math.max(0, elapsedSeconds) : 0;
	const step = Math.floor(elapsed * clip.fps);
	const offset = clip.loop ? step % span : Math.min(step, span - 1);
	return clip.from + offset;
}

export function frameCell(sheet: SpriteSheet, index: number): SpriteFrame {
	const frame = Math.min(Math.max(Math.floor(index), 0), sheet.count - 1);
	return { row: Math.floor(frame / sheet.columns), column: frame % sheet.columns };
}

export function frameUv(sheet: SpriteSheet, index: number): SpriteUv {
	const cell = frameCell(sheet, index);
	return {
		offsetX: cell.column / sheet.columns,
		offsetY: (sheet.rows - 1 - cell.row) / sheet.rows,
		repeatX: 1 / sheet.columns,
		repeatY: 1 / sheet.rows
	};
}
