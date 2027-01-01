#include "../../tools/common/JsonReport.hpp"

#include <gtest/gtest.h>

#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>

namespace Tina::Tests {
namespace {

class ReportBuffer final : public std::streambuf
{
public:
    std::string bytes;
    int flushes = 0;
    bool rejectWrites = false;
    bool rejectNewline = false;
    bool rejectFlush = false;
    bool throwOnFlush = false;

private:
    std::streamsize xsputn(const char* data, std::streamsize count) override
    {
        if (rejectWrites)
        {
            return 0;
        }
        bytes.append(data, static_cast<std::size_t>(count));
        return count;
    }

    int_type overflow(int_type value) override
    {
        if (traits_type::eq_int_type(value, traits_type::eof()))
        {
            return traits_type::not_eof(value);
        }
        const auto character = traits_type::to_char_type(value);
        if (rejectWrites || (rejectNewline && character == '\n'))
        {
            return traits_type::eof();
        }
        bytes.push_back(character);
        return value;
    }

    int sync() override
    {
        ++flushes;
        if (throwOnFlush)
        {
            throw std::runtime_error("report flush fixture");
        }
        return rejectFlush ? -1 : 0;
    }
};

void writeReport(Core::JsonWriter& writer, const char* status = "ok")
{
    writer.beginObject();
    writer.member("status", status);
    writer.endObject();
}

TEST(AssetCliJsonReportTest, SuccessfulReportHasOneNewlineAndIsFlushed)
{
    ReportBuffer buffer;
    std::ostream output(&buffer);
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writeReport(writer);

    EXPECT_TRUE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_EQ(buffer.bytes, "{\"status\":\"ok\"}\n");
    EXPECT_EQ(buffer.flushes, 1);
    EXPECT_TRUE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, ErrorReportIsDeliveredWithoutChangingItsStatus)
{
    std::ostringstream output;
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writeReport(writer, "error");

    EXPECT_TRUE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_EQ(output.str(), "{\"status\":\"error\"}\n");
    EXPECT_TRUE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, SerializationFailureRejectsAnOtherwiseGoodStream)
{
    std::ostringstream output;
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writer.beginObject();
    writer.rawMember("invalid", "{");
    ASSERT_TRUE(writer.failed());
    ASSERT_TRUE(output.good());

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_TRUE(output.str().empty());
    EXPECT_EQ(diagnostics.str(), "fixture could not write a complete JSON report to stdout\n");
}

TEST(AssetCliJsonReportTest, IncompleteReportIsRejected)
{
    std::ostringstream output;
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writer.beginObject();
    writer.member("status", "ok");

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_TRUE(output.str().empty());
    EXPECT_FALSE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, RejectedBodyWriteCannotReturnSuccess)
{
    ReportBuffer buffer;
    buffer.rejectWrites = true;
    std::ostream output(&buffer);
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writeReport(writer);
    ASSERT_TRUE(writer.failed());

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_TRUE(buffer.bytes.empty());
    EXPECT_FALSE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, RejectedNewlineCannotReturnSuccess)
{
    ReportBuffer buffer;
    buffer.rejectNewline = true;
    std::ostream output(&buffer);
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writeReport(writer);
    ASSERT_FALSE(writer.failed());

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_EQ(buffer.bytes, "{\"status\":\"ok\"}");
    EXPECT_FALSE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, DelayedFlushFailureCannotReturnSuccess)
{
    ReportBuffer buffer;
    buffer.rejectFlush = true;
    std::ostream output(&buffer);
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writeReport(writer);
    ASSERT_TRUE(output.good());

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_EQ(buffer.flushes, 1);
    EXPECT_FALSE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, ThrowingFlushIsContained)
{
    ReportBuffer buffer;
    buffer.throwOnFlush = true;
    std::ostream output(&buffer);
    output.exceptions(std::ios::badbit);
    std::ostringstream diagnostics;
    Core::JsonWriter writer(output);
    writeReport(writer);

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_EQ(buffer.flushes, 1);
    EXPECT_FALSE(diagnostics.str().empty());
}

TEST(AssetCliJsonReportTest, UnusableDiagnosticsStillReturnFailure)
{
    ReportBuffer outputBuffer;
    outputBuffer.rejectWrites = true;
    ReportBuffer diagnosticBuffer;
    diagnosticBuffer.rejectWrites = true;
    std::ostream output(&outputBuffer);
    std::ostream diagnostics(&diagnosticBuffer);
    diagnostics.exceptions(std::ios::badbit);
    Core::JsonWriter writer(output);
    writeReport(writer);

    EXPECT_FALSE(Tools::finishJsonReport(writer, output, diagnostics, "fixture"));
    EXPECT_TRUE(outputBuffer.bytes.empty());
    EXPECT_TRUE(diagnosticBuffer.bytes.empty());
}

} // namespace
} // namespace Tina::Tests
