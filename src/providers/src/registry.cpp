#include "qpk/providers/registry.h"

#include "image_provider.h"
#include "metadata_provider.h"
#include "text_provider.h"

namespace qpk::providers {

std::vector<preview::ProviderPtr> CreateDefaultProviders() {
  std::vector<preview::ProviderPtr> providers;
  providers.push_back(std::make_unique<ImageProvider>());
  providers.push_back(std::make_unique<TextProvider>());
  // PDF / media / archive / font / folder providers are registered here as they
  // land (see docs/adr/0002-provider-roadmap.md).
  providers.push_back(std::make_unique<MetadataProvider>());
  return providers;
}

preview::IPreviewProvider* SelectProvider(std::span<preview::ProviderPtr> providers,
                                          const preview::PreviewRequest& request) {
  for (preview::ProviderPtr& provider : providers) {
    if (provider->CanHandle(request)) return provider.get();
  }
  return nullptr;
}

}  // namespace qpk::providers
