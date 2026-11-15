#pragma once

#include <match/modload/artifacts.hpp>

#include <nlohmann/json.hpp>

/**
 * @file hand_size_support.hpp
 * @brief Fixes the opening hand size of a test deck.
 *
 * A deck owns its deal (`deck.deal`); a test that needs a hand size other than
 * the shipped default writes a literal one onto a copy of the deck.
 */
namespace match::testing {

inline match::modload::DeckDef WithHandSize(match::modload::DeckDef deck, int hand_size) {
    deck.deal = nlohmann::json{{"hand_size", hand_size}, {"order", "sequential"}};
    return deck;
}

}  // namespace match::testing
