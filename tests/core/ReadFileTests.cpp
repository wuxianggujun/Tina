#include <tina/core/io/ReadFile.hpp>
#include <tina/core/base/Types.hpp>

#include "core/io/ReadFileBytes.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory_resource>
#include <string>
#include <vector>

namespace Tina::Core {
namespace {

class TrackingMemoryResource final : public std::pmr::memory_resource {
  public:
    [[nodiscard]] Tina::Core::usize outstandingAllocations() const noexcept
    {
        return m_outstandingAllocations;
    }

  private:
    void* do_allocate(Tina::Core::usize bytes, Tina::Core::usize alignment) override
    {
        void* pointer = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        ++m_outstandingAllocations;
        return pointer;
    }

    void do_deallocate(void* pointer, Tina::Core::usize bytes, Tina::Core::usize alignment) override
    {
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        --m_outstandingAllocations;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

    Tina::Core::usize m_outstandingAllocations = 0;
};

class TempFile final {
  public:
    explicit TempFile(std::string_view contents)
    {
        const auto directory = std::filesystem::temp_directory_path() / "tina_readfile_tests";
        std::filesystem::create_directories(directory);
        m_path = directory / ("file_" + std::to_string(++s_counter) + ".bin");
        std::ofstream output(m_path, std::ios::binary);
        output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        output.close();
        const auto u8 = m_path.u8string();
        m_utf8.assign(u8.begin(), u8.end());
    }

    ~TempFile()
    {
        std::error_code errorCode;
        std::filesystem::remove(m_path, errorCode);
    }

    [[nodiscard]] std::string_view utf8Path() const noexcept
    {
        return m_utf8;
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept
    {
        return m_path;
    }

  private:
    static inline int s_counter = 0;
    std::filesystem::path m_path;
    std::string m_utf8;
};

TEST(ReadFileTests, RejectsInvalidConfigAndEmptyPath)
{
    TrackingMemoryResource resource;
    EXPECT_FALSE(readFile("x", ReadFileConfig{.maxBytes = 0, .memoryResource = &resource}));
    EXPECT_FALSE(readFile("x", ReadFileConfig{.maxBytes = 8, .memoryResource = nullptr}));
    EXPECT_FALSE(readFile("", ReadFileConfig{.maxBytes = 8, .memoryResource = &resource}));
}

TEST(ReadFileTests, RejectsMissingFile)
{
    TrackingMemoryResource resource;
    const auto result = readFile("C:/tina_missing_catalog_file_does_not_exist.bin",
                                 ReadFileConfig{.maxBytes = 64, .memoryResource = &resource});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, CoreErrorCode::NotFound);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(ReadFileTests, ReadsRegularFileContents)
{
    TrackingMemoryResource resource;
    constexpr std::string_view Contents = "tina-readfile";
    TempFile file(Contents);
    {
        auto result = readFile(file.utf8Path(), ReadFileConfig{.maxBytes = 64, .memoryResource = &resource});
        ASSERT_TRUE(result.has_value()) << result.error().message;
        ASSERT_EQ(result->size(), Contents.size());
        EXPECT_EQ((*result)[0], std::byte{'t'});
        EXPECT_EQ((*result)[Contents.size() - 1U], std::byte{'e'});
    }
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(ReadFileTests, RejectsFileLargerThanMaxBytes)
{
    TrackingMemoryResource resource;
    TempFile file("0123456789");
    const auto result = readFile(file.utf8Path(), ReadFileConfig{.maxBytes = 4, .memoryResource = &resource});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, CoreErrorCode::CapacityExceeded);
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
}

TEST(ReadFileTests, ReadsEmptyFile)
{
    TrackingMemoryResource resource;
    TempFile file("");
    auto result = readFile(file.utf8Path(), ReadFileConfig{.maxBytes = 8, .memoryResource = &resource});
    ASSERT_TRUE(result.has_value()) << result.error().message;
    EXPECT_TRUE(result->empty());
}

TEST(ReadFileTests, BothOwnersReadExactBinaryContentsAndKeepAllocatorChoice)
{
    TrackingMemoryResource resource;
    constexpr std::string_view Contents{"a\0b\xff\r\n\x1a!", 8};
    TempFile file(Contents);
    auto bytes = Detail::readFileBytes(file.utf8Path(), Contents.size());
    ASSERT_TRUE(bytes);
    ASSERT_EQ(bytes->size(), Contents.size());
    EXPECT_EQ(std::memcmp(bytes->data(), Contents.data(), Contents.size()), 0);
    {
        auto pmr = readFile(file.utf8Path(), {.maxBytes = Contents.size(), .memoryResource = &resource});
        ASSERT_TRUE(pmr);
        EXPECT_EQ(pmr->get_allocator().resource(), &resource);
        EXPECT_EQ(std::vector<std::byte>(pmr->begin(), pmr->end()), *bytes);
    }
    EXPECT_EQ(resource.outstandingAllocations(), 0U);
    auto denied = readFile(file.utf8Path(), {.memoryResource = std::pmr::null_memory_resource()});
    ASSERT_FALSE(denied);
    EXPECT_EQ(denied.error().code, CoreErrorCode::OutOfMemory);
}

TEST(ReadFileTests, BothOwnersApplyTheSameLimitsAndPathChecks)
{
    TempFile file("abcd");
    const auto check = [](std::string_view path, u64 limit, ErrorCode expected) {
        auto bytes = Detail::readFileBytes(path, limit);
        auto pmr = readFile(path, {.maxBytes = limit, .memoryResource = std::pmr::new_delete_resource()});
        ASSERT_FALSE(bytes);
        ASSERT_FALSE(pmr);
        EXPECT_EQ(bytes.error().code, expected);
        EXPECT_EQ(pmr.error().code, expected);
    };
    check(file.utf8Path(), 3, CoreErrorCode::CapacityExceeded);
    check(file.utf8Path(), 0, CoreErrorCode::InvalidArgument);
    check(file.utf8Path(), MaxReadFileBytes + 1, CoreErrorCode::InvalidArgument);
    check(std::string(file.utf8Path()) + '\0', 4, CoreErrorCode::InvalidArgument);
    check("\xff", 4, CoreErrorCode::InvalidArgument);
    check(".", 4, CoreErrorCode::InvalidArgument);
    check(std::string(file.utf8Path()) + ".missing", 4, CoreErrorCode::NotFound);
}

TEST(ReadFileTests, CheckedReadDiscardsPartialAndCompletedBuffersOnFailure)
{
    std::string contents(2U * Detail::ReadFileChunkBytes + 1U, 'x');
    contents[Detail::ReadFileChunkBytes - 1U] = '\0';
    contents[Detail::ReadFileChunkBytes] = 'y';
    contents.back() = 'z';
    TempFile file(contents);

    for (const std::string_view stop : {"reserve", "read", "readComplete", "none"})
    {
        SCOPED_TRACE(stop);
        usize reads = 0;
        Detail::ReadFileCheckpoint checkpoint = [&](std::string_view phase) -> Status {
            if (phase == "read") ++reads;
            if (phase == stop && (phase != "read" || reads == 2U))
                return failure(CoreErrorCode::Internal, "stop reading");
            return success();
        };
        auto result = Detail::readFileBytes(file.utf8Path(), contents.size(), &checkpoint);
        if (stop == "none")
        {
            ASSERT_TRUE(result);
            ASSERT_EQ(result->size(), contents.size());
            EXPECT_EQ(std::memcmp(result->data(), contents.data(), contents.size()), 0);
        }
        else
        {
            ASSERT_FALSE(result);
            EXPECT_EQ(result.error().code, CoreErrorCode::Internal);
            EXPECT_EQ(result.error().message, "stop reading");
        }
        EXPECT_EQ(reads, stop == "reserve" ? 0U : stop == "read" ? 2U : 3U);
    }
}

TEST(ReadFileTests, ShortFinalReadAfterOpenFailsAndAllowsRetry)
{
    const std::string contents(Detail::ReadFileChunkBytes + 8U, 'x');
    TempFile file(contents);
    const auto shortened = contents.size() - 1U;
    usize reads = 0;
    Detail::ReadFileCheckpoint checkpoint = [&](std::string_view phase) -> Status {
        // Truncate after open but before any buffered read can fetch the tail.
        if (phase == "read" && ++reads == 1U)
            std::filesystem::resize_file(file.path(), shortened);
        EXPECT_NE(phase, "readComplete");
        return success();
    };
    auto result = Detail::readFileBytes(file.utf8Path(), contents.size(), &checkpoint);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, CoreErrorCode::Io);
    EXPECT_EQ(reads, 2U);

    auto retry = Detail::readFileBytes(file.utf8Path(), contents.size());
    ASSERT_TRUE(retry);
    ASSERT_EQ(retry->size(), shortened);
    EXPECT_EQ(std::memcmp(retry->data(), contents.data(), shortened), 0);
}

} // namespace
} // namespace Tina::Core
