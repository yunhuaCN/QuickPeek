#pragma once

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Built-in provider factories. Each implementation lives in its own translation
// unit; the registry decides routing order and never hard-codes format rules.
//
// Routing order (first match wins):
//   Image -> Pdf -> Media -> Archive -> Font -> Folder -> Office -> Markdown
//   -> Text -> Metadata (fallback, always last)
//
// Markdown sits before Text so `.md` reaches the renderer instead of the plain
// text viewer; Text still owns every other text-like extension.
preview::ProviderPtr CreateImageProvider();
preview::ProviderPtr CreatePdfProvider();
preview::ProviderPtr CreateMediaProvider();
preview::ProviderPtr CreateArchiveProvider();
preview::ProviderPtr CreateFontProvider();
preview::ProviderPtr CreateFolderProvider();
preview::ProviderPtr CreateOfficeProvider();
preview::ProviderPtr CreateMarkdownProvider();
preview::ProviderPtr CreateTextProvider();
preview::ProviderPtr CreateMetadataProvider();

}  // namespace qpk::providers
