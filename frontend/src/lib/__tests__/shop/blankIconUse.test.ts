// Every price and balance shows the Blank icon, never the old gold coin dot.
import { describe, it, expect } from "vitest";
import itemCard from "../../components/shop/ItemCard.svelte?raw";
import swatchCard from "../../components/shop/PaletteCard.svelte?raw";
import featuredBanner from "../../components/shop/FeaturedBanner.svelte?raw";
import itemDetail from "../../components/shop/ItemDetail.svelte?raw";
import paletteView from "../../components/shop/PaletteView.svelte?raw";
import purchaseModal from "../../components/shop/PurchaseModal.svelte?raw";
import priceTag from "../../components/shop/PriceTag.svelte?raw";
import shopHero from "../../components/shop/ShopHero.svelte?raw";
import marketplaceCard from "../../components/shop/MarketplaceCard.svelte?raw";
import matchEarningsLine from "../../components/game/MatchEarningsLine.svelte?raw";
import collectionScreen from "../../components/customisation/CustomisationScreen.svelte?raw";
import blanksProviderTile from "../../components/shop/BlanksProviderTile.svelte?raw";

const SOURCES: Record<string, string> = {
	ItemCard: itemCard,
	SwatchCard: swatchCard,
	FeaturedBanner: featuredBanner,
	ItemDetail: itemDetail,
	PaletteView: paletteView,
	PurchaseModal: purchaseModal,
	PriceTag: priceTag,
	ShopHero: shopHero,
	MarketplaceCard: marketplaceCard,
	MatchEarningsLine: matchEarningsLine,
	CollectionScreen: collectionScreen,
	BlanksProviderTile: blanksProviderTile
};

describe("Blank icon use", () => {
	it.each(Object.entries(SOURCES))("%s uses BlankIcon and no coin", (_name, source) => {
		expect(source).toMatch(/<BlankIcon|<PriceTag/);
		expect(source).not.toMatch(/class="coin"/);
		expect(source).not.toMatch(/\.coin\s*\{/);
	});
});
