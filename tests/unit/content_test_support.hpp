#pragma once

#include <avatar/catalogue.hpp>
#include <avatar/rules.hpp>

#include <optional>
#include <stdexcept>
#include <utility>

/**
 * @file content_test_support.hpp
 * @brief Keeps the process-wide catalogues intact around a test that boots
 *        content: other test files read them through `Instance()`.
 */

/** @brief Saves both global catalogues and puts them back on destruction. */
class GlobalCatalogueGuard {
  public:
    GlobalCatalogueGuard() {
        try {
            catalogue_ = uni::avatar::Catalogue::Instance();
        } catch (const std::runtime_error&) {
        }
        try {
            rules_ = uni::avatar::RuleCatalogue::Instance();
        } catch (const std::runtime_error&) {
        }
    }

    ~GlobalCatalogueGuard() {
        if (catalogue_.has_value()) {
            uni::avatar::Catalogue::LoadGlobalFrom(std::move(*catalogue_));
        }
        if (rules_.has_value()) {
            uni::avatar::RuleCatalogue::LoadGlobalFrom(std::move(*rules_));
        }
    }

    GlobalCatalogueGuard(const GlobalCatalogueGuard&) = delete;
    GlobalCatalogueGuard& operator=(const GlobalCatalogueGuard&) = delete;

  private:
    std::optional<uni::avatar::Catalogue> catalogue_;
    std::optional<uni::avatar::RuleCatalogue> rules_;
};
