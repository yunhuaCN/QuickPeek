#pragma once

#include <span>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Built-in providers in routing order. The list always ends with the metadata
// fallback, so SelectProvider never returns nullptr.
std::vector<preview::ProviderPtr> CreateDefaultProviders();

// First provider whose CanHandle returns true. `providers` must outlive the
// returned pointer.
preview::IPreviewProvider* SelectProvider(std::span<preview::ProviderPtr> providers,
                                          const preview::PreviewRequest& request);

}  // namespace qpk::providers
