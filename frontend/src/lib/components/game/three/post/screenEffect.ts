export const SCREEN_EFFECT_KINDS = ["vignette", "chromatic", "grain", "blur"] as const;

export type ScreenEffectKind = (typeof SCREEN_EFFECT_KINDS)[number];

export interface ScreenEffect {
	kind: ScreenEffectKind;
	intensity: number;
	duration: number;
}

interface ScreenEffectTuning {
	intensity: number;
	duration: number;
}

export const SCREEN_EFFECT_DEFAULTS: Record<ScreenEffectKind, ScreenEffectTuning> = {
	vignette: { intensity: 0.6, duration: 0.6 },
	chromatic: { intensity: 0.35, duration: 0.6 },
	grain: { intensity: 0.25, duration: 0.6 },
	blur: { intensity: 0.5, duration: 0.6 }
};

export const SCREEN_EFFECT_LIMITS = {
	intensity: [0, 1],
	duration: [0.05, 10],
	attack: 0.15,
	release: 0.25
} as const;

export type EffectPassParamsByKind = {
	vignette: { darkness: number };
	chromatic: { offsetX: number; offsetY: number };
	grain: { opacity: number };
	blur: { kernelSize: number };
};

const CHROMATIC_OFFSET_PER_INTENSITY = 0.004;
const BLUR_MAX_KERNEL_STEPS = 7;

const warnedEffectNames = new Set<string>();

function isScreenEffectKind(value: unknown): value is ScreenEffectKind {
	return typeof value === "string" && (SCREEN_EFFECT_KINDS as readonly string[]).includes(value);
}

function clamp(value: number, [min, max]: readonly [number, number]): number {
	return Math.min(max, Math.max(min, value));
}

function clampedOrFallback(
	value: unknown,
	fallback: number,
	range: readonly [number, number]
): number {
	const numeric = Number.isFinite(value) ? (value as number) : fallback;
	return clamp(numeric, range);
}

function readRecord(raw: unknown): Record<string, unknown> | null {
	return typeof raw === "object" && raw !== null ? (raw as Record<string, unknown>) : null;
}

export function parseScreenEffect(raw: unknown): ScreenEffect | null {
	const record = readRecord(raw);
	if (!record || !isScreenEffectKind(record.effect)) return null;

	const kind = record.effect;
	const defaults = SCREEN_EFFECT_DEFAULTS[kind];
	return {
		kind,
		intensity: clampedOrFallback(
			record.intensity,
			defaults.intensity,
			SCREEN_EFFECT_LIMITS.intensity
		),
		duration: clampedOrFallback(record.duration, defaults.duration, SCREEN_EFFECT_LIMITS.duration)
	};
}

export function warnUnknownScreenEffect(raw: unknown): void {
	const effectName = String(readRecord(raw)?.effect);
	if (warnedEffectNames.has(effectName)) return;
	warnedEffectNames.add(effectName);
	console.warn(`Unknown screen effect "${effectName}" ignored.`);
}

export function intensityAt(elapsed: number, duration: number, peak: number): number {
	if (!(elapsed > 0) || !(elapsed < duration)) return 0;

	const clampedPeak = clamp(peak, [0, 1]);
	const edgeWindow = duration / 3;
	const attack = Math.min(SCREEN_EFFECT_LIMITS.attack, edgeWindow);
	const release = Math.min(SCREEN_EFFECT_LIMITS.release, edgeWindow);

	let envelope = 1;
	if (elapsed < attack) envelope = elapsed / attack;
	else if (elapsed > duration - release) envelope = (duration - elapsed) / release;

	return clamp(clampedPeak * envelope, [0, 1]);
}

const passParamBuilders: {
	[K in ScreenEffectKind]: (intensity: number) => EffectPassParamsByKind[K];
} = {
	vignette: (intensity) => ({ darkness: intensity }),
	chromatic: (intensity) => ({
		offsetX: intensity * CHROMATIC_OFFSET_PER_INTENSITY,
		offsetY: intensity * -CHROMATIC_OFFSET_PER_INTENSITY
	}),
	grain: (intensity) => ({ opacity: intensity }),
	blur: (intensity) => ({ kernelSize: 1 + 2 * Math.round(intensity * BLUR_MAX_KERNEL_STEPS) })
};

export function effectPassParams<K extends ScreenEffectKind>(
	kind: K,
	intensity: number
): EffectPassParamsByKind[K] {
	return passParamBuilders[kind](intensity);
}
