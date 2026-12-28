#pragma once

#include "../core/hash/ContentHashStream.hpp"

#include <tina/asset/CatalogPackageValidation.hpp>
#include <tina/core/base/CancellationSignal.hpp>

namespace Tina::Asset::Detail {

// The import owns the signal. Neither the snapshot nor the open config retains it.
[[nodiscard]] Core::Detail::HashCheckpoint importValidationCheckpoint(Core::CancellationToken cancellation);

struct CatalogPackageValidator final {
    [[nodiscard]] static Core::Result<CatalogSnapshot> open(std::string_view catalogRootUtf8,
                                                            CatalogPackageOpenConfig config,
                                                            Core::Detail::HashCheckpoint checkpoint);

    [[nodiscard]] static Core::Status validate(CatalogSnapshot& catalog,
                                               CatalogPackageValidationConfig config,
                                               Core::Detail::HashCheckpoint checkpoint);
};

} // namespace Tina::Asset::Detail
