#include <windows.h>

#include <algorithm>
#include <cstddef>

#include "qpk/providers/registry.h"

// Out-of-line definition keeps providers.h free of <span> in optional builds.
namespace qpk::providers {
preview::IPreviewProvider* SelectProviderOrFallback(std::span<preview::ProviderPtr> providers,
                                                    const preview::PreviewRequest& request) {
  return SelectProvider(providers, request);
}
}  // namespace qpk::providers
