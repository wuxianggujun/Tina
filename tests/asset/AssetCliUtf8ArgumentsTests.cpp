#include "../../tools/common/Utf8Arguments.hpp"

#if defined(_WIN32)

#include <gtest/gtest.h>

#include <array>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace Tina::Tests {
namespace {

TEST(AssetCliUtf8ArgumentsTest, PreservesUnicodeEmptyArgumentsAndCrtTokenBoundaries)
{
    std::array<std::wstring, 6> wide{
        L"D:\\工具 🧭\\tina_assetc.exe", L"--texture", L"D:\\原图 目录\\英雄 🗺.png",
        L"", L"already \"quoted\"", L"D:\\带 空格\\",
    };
    std::vector<wchar_t*> arguments;
    for (auto& value : wide) arguments.push_back(value.data());
    std::ostringstream diagnostics;
    int calls = 0;
    const auto result = Tools::runWithUtf8Arguments(
        static_cast<int>(arguments.size()), arguments.data(), [&](int argc, char** argv) {
            ++calls;
            EXPECT_EQ(argc, 6);
            EXPECT_STREQ(argv[0], "D:\\工具 🧭\\tina_assetc.exe");
            EXPECT_STREQ(argv[1], "--texture");
            EXPECT_STREQ(argv[2], "D:\\原图 目录\\英雄 🗺.png");
            EXPECT_STREQ(argv[3], "");
            EXPECT_STREQ(argv[4], "already \"quoted\"");
            EXPECT_STREQ(argv[5], "D:\\带 空格\\");
            EXPECT_EQ(argv[argc], nullptr);
            return 7;
        }, diagnostics, "fixture");
    EXPECT_EQ(result, 7);
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(diagnostics.str().empty());
}

TEST(AssetCliUtf8ArgumentsTest, RejectsUnpairedSurrogatesBeforeCallingTheParser)
{
    for (const wchar_t unit : {wchar_t{0xD800}, wchar_t{0xDC00}})
    {
        std::wstring executable = L"fixture";
        std::wstring invalid{L'x', unit};
        std::array<wchar_t*, 2> arguments{executable.data(), invalid.data()};
        std::ostringstream diagnostics;
        bool called = false;
        EXPECT_EQ(Tools::runWithUtf8Arguments(
            2, arguments.data(), [&](int, char**) { called = true; return 0; },
            diagnostics, "fixture"), 2);
        EXPECT_FALSE(called);
        EXPECT_EQ(diagnostics.str(), "fixture command-line argument 1 contains invalid UTF-16\n");
    }
}

TEST(AssetCliUtf8ArgumentsTest, ConvertsAllArgumentsBeforeExposingMutableStorage)
{
    std::vector<std::wstring> wide(512, L"长参数 🧭 with spaces");
    std::vector<wchar_t*> arguments;
    for (auto& value : wide) arguments.push_back(value.data());
    std::ostringstream diagnostics;
    EXPECT_EQ(Tools::runWithUtf8Arguments(
        static_cast<int>(arguments.size()), arguments.data(), [&](int argc, char** argv) {
            for (int index = 0; index < argc; ++index)
            {
                EXPECT_STREQ(argv[index], "长参数 🧭 with spaces");
            }
            argv[0][0] = 'x';
            EXPECT_EQ(argv[0][0], 'x');
            EXPECT_STREQ(argv[argc - 1], "长参数 🧭 with spaces");
            EXPECT_EQ(argv[argc], nullptr);
            return 0;
        }, diagnostics, "fixture"), 0);
    EXPECT_TRUE(diagnostics.str().empty());
}

TEST(AssetCliUtf8ArgumentsTest, UnusableDiagnosticsStillRejectInvalidInput)
{
    std::wstring invalid(1, wchar_t{0xD800});
    std::array<wchar_t*, 1> arguments{invalid.data()};
    std::ostringstream diagnostics;
    diagnostics.setstate(std::ios::badbit);
    try { diagnostics.exceptions(std::ios::badbit); } catch (const std::ios_base::failure&) {}
    bool called = false;
    EXPECT_EQ(Tools::runWithUtf8Arguments(
        1, arguments.data(), [&](int, char**) { called = true; return 0; },
        diagnostics, "fixture"), 2);
    EXPECT_FALSE(called);
}

TEST(AssetCliUtf8ArgumentsTest, DoesNotReclassifyExceptionsFromTheApplication)
{
    std::wstring executable = L"fixture";
    std::array<wchar_t*, 1> arguments{executable.data()};
    std::ostringstream diagnostics;
    EXPECT_THROW((void) Tools::runWithUtf8Arguments(
        1, arguments.data(), [](int, char**) -> int { throw std::bad_alloc{}; },
        diagnostics, "fixture"), std::bad_alloc);
    EXPECT_TRUE(diagnostics.str().empty());
}

} // namespace
} // namespace Tina::Tests

#endif
