#pragma once

#include <tina/core/text/JsonWriter.hpp>

#include <ostream>
#include <string_view>

namespace Tina::Tools {

// A successful cook/validation is insufficient if its machine-readable report
// could not be delivered. JsonWriter records serialization failures internally,
// and buffered streams can fail only when flushed. Check both before returning.
[[nodiscard]] inline bool finishJsonReport(Core::JsonWriter& writer, std::ostream& output,
                                          std::ostream& diagnostics, std::string_view tool) noexcept
{
    if (!writer.failed() && writer.balanced())
    {
        try
        {
            output.put('\n');
            output.flush();
            if (output.good())
            {
                return true;
            }
        }
        catch (...)
        {
            // Preserve a non-success result even for streams with exceptions enabled.
        }
    }

    try
    {
        diagnostics << tool << " could not write a complete JSON report to stdout\n";
        diagnostics.flush();
    }
    catch (...)
    {
        // Diagnostics are best effort when both redirected streams are unusable.
    }
    return false;
}

} // namespace Tina::Tools
