<script lang="ts">
	import Tooltip from "$components/common/Tooltip.svelte";
	import RichText from "$components/common/RichText.svelte";
	import PixelCheckbox from "$components/common/PixelCheckbox.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeI18n } from "$stores/i18n.svelte";
	import { glossaryTag } from "$lib/glossary/glossary";

	export interface RuleDef {
		id: string;
		label: string;
		description: string;
		enabled: boolean;
		/** True when the host does not own the rule set that grants this rule. */
		locked?: boolean;
		/** Inline hint shown below the rule; names the shop item that unlocks it. */
		hint?: string;
	}

	let {
		rules,
		disabled = false,
		revision = 0,
		heading = true,
		onrulechange
	}: {
		rules: RuleDef[];
		disabled?: boolean;
		/** Bumped after a failed commit so the checkbox resyncs with the store. */
		revision?: number;
		/** False when the parent already shows the section heading. */
		heading?: boolean;
		onrulechange: (id: string, enabled: boolean) => void;
	} = $props();
</script>

<div class="rules-section">
	{#if heading}
		<span class="rules-header"
			>{m.lobby_settings_section_custom({}, { locale: storeI18n.locale })}</span
		>
	{/if}
	<div class="rules-grid" data-layout="auto-fit">
		{#each rules as rule (rule.id)}
			<div class="rule-entry">
				<Tooltip
					interactive={true}
					title={rule.label}
					tags={[glossaryTag("rule", m.glossary_tag_rule({}, { locale: storeI18n.locale }))]}
				>
					{#snippet tooltipContent()}
						<RichText text={rule.description} allowKeywords={true} />
					{/snippet}

					{#key `${rule.id}:${rule.locked ?? false}:${revision}`}
						<PixelCheckbox
							label={rule.label}
							checked={rule.enabled}
							disabled={disabled || (rule.locked ?? false)}
							oncommit={(v) => onrulechange(rule.id, v)}
						/>
					{/key}
				</Tooltip>
				{#if rule.hint}
					<span class="rule-hint">{rule.hint}</span>
				{/if}
			</div>
		{/each}
	</div>
</div>

<style>
	.rules-section {
		display: flex;
		flex-direction: column;
		gap: 10px;
	}

	.rules-header {
		font-family: var(--tiny);
		font-size: 15px;
		color: var(--text-h);
		font-weight: 500;
	}

	.rules-grid {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(180px, 1fr));
		gap: var(--space-3);
	}

	.rule-entry {
		display: flex;
		flex-direction: column;
		gap: 4px;
	}

	.rule-hint {
		font-family: var(--tiny);
		font-size: 12px;
		color: var(--text);
	}
</style>
