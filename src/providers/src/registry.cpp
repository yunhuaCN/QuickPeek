#include "qpk/providers/registry.h"

#include "qpk/providers/factories.h"

namespace qpk::providers {

std::vector<preview::ProviderPtr> CreateDefaultProviders() {
  std::vector<preview::ProviderPtr> providers;
  providers.reserve(10);

  // First match wins. Order matters: Markdown precedes Text so `.md` reaches
  // the rendered viewer; Metadata is the guaranteed last-resort fallback.
  providers.push_back(CreateImageProvider());
  providers.push_back(CreatePdfProvider());
  providers.push_back(CreateMediaProvider());
  providers.push_back(CreateArchiveProvider());
  providers.push_back(CreateFontProvider());
  providers.push_back(CreateFolderProvider());
  providers.push_back(CreateOfficeProvider());
  providers.push_back(CreateMarkdownProvider());
  providers.push_back(CreateTextProvider());
  providers.push_back(CreateMetadataProvider());

  return providers;
}

preview::IPreviewProvider* SelectProvider(std::span<preview::ProviderPtr> providers,
                                          const preview::PreviewRequest& request) {
  for (preview::ProviderPtr& provider : providers) {
    if (provider && provider->CanHandle(request)) return provider.get();
  }
  return nullptr;
}

}  // namespace qpk::providers
