#pragma once

#include <tina/asset/CatalogPackageValidation.hpp>
#include <tina/core/base/CancellationSignal.hpp>

namespace Tina::Asset::Detail {

// Only source import supplies a token. Never retain it in a snapshot or open config.
struct CatalogPackageValidator final {
    [[nodiscard]] static Core::Result<CatalogSnapshot> open(std::string_view catalogRootUtf8,
                                                            CatalogPackageOpenConfig config,
                                                            Core::CancellationToken cancellation);

    [[nodiscard]] static Core::Status validate(CatalogSnapshot& catalog,
                                               CatalogPackageValidationConfig config,
                                               Core::CancellationToken cancellation);
};

} // namespace Tina::Asset::Detail
