#include <gtest/gtest.h>

#include <tina/render/RenderErrors.hpp>
#include <tina/render/UploadTicket.hpp>

#include <array>
#include <memory_resource>
#include <new>
#include <utility>

namespace Tina::Tests {

TEST(NullUploadLedgerTest, SubmitPollRetireLifecycle)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto ledger = Render::NullUploadLedger::Create(Render::UploadLedgerConfig{.capacity = 2, .memoryResource = &memory});
    ASSERT_TRUE(ledger.has_value()) << ledger.error().message;

    constexpr std::array<std::byte, 4> Bytes{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    auto ticket = ledger->submit(Render::UploadSubmitParams{.bytes = Bytes, .userTag = 42});
    ASSERT_TRUE(ticket.has_value()) << ticket.error().message;
    EXPECT_EQ(ledger->state(*ticket), Render::UploadTicketState::Pending);
    EXPECT_EQ(ledger->pendingCount(), 1U);
    EXPECT_EQ(ledger->staging(*ticket).size(), 4U);
    EXPECT_EQ(ledger->userTag(*ticket), 42U);

    ASSERT_TRUE(ledger->poll(*ticket).has_value());
    EXPECT_EQ(ledger->state(*ticket), Render::UploadTicketState::Ready);
    EXPECT_EQ(ledger->readyCount(), 1U);
    EXPECT_EQ(ledger->pendingCount(), 0U);

    ASSERT_TRUE(ledger->retire(*ticket).has_value());
    EXPECT_EQ(ledger->state(*ticket), Render::UploadTicketState::Invalid);
    EXPECT_EQ(ledger->liveCount(), 0U);
    EXPECT_TRUE(ledger->staging(*ticket).empty());
}

TEST(NullUploadLedgerTest, RejectsRetireWhilePendingAndCapacity)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto ledger = Render::NullUploadLedger::Create(Render::UploadLedgerConfig{.capacity = 1, .memoryResource = &memory});
    ASSERT_TRUE(ledger.has_value());

    constexpr std::array<std::byte, 1> A{std::byte{9}};
    auto first = ledger->submit(Render::UploadSubmitParams{.bytes = A});
    ASSERT_TRUE(first.has_value());
    auto retirePending = ledger->retire(*first);
    ASSERT_FALSE(retirePending.has_value());
    EXPECT_EQ(retirePending.error().code, Render::RenderErrorCode::UploadTicketNotRetirable);

    constexpr std::array<std::byte, 1> B{std::byte{8}};
    auto second = ledger->submit(Render::UploadSubmitParams{.bytes = B});
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error().code, Render::RenderErrorCode::UploadLedgerFull);

    ASSERT_TRUE(ledger->poll(*first).has_value());
    ASSERT_TRUE(ledger->retire(*first).has_value());
    auto again = ledger->submit(Render::UploadSubmitParams{.bytes = B});
    ASSERT_TRUE(again.has_value());
    EXPECT_NE(*again, *first);
}

TEST(NullUploadLedgerTest, RejectsForeignTicketsAndPreservesOwnershipAcrossMove)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto a = Render::NullUploadLedger::Create({.capacity = 1, .memoryResource = &memory});
    auto b = Render::NullUploadLedger::Create({.capacity = 1, .memoryResource = &memory});
    ASSERT_TRUE(a && b);
    constexpr std::array<std::byte, 3> bytes{};
    auto first = a->submit({.bytes = bytes, .userTag = 13});
    auto second = b->submit({.bytes = bytes, .userTag = 21});
    ASSERT_TRUE(first && second);
    EXPECT_EQ(first->index(), second->index());
    EXPECT_NE(*first, *second);
    EXPECT_FALSE(b->poll(*first));
    EXPECT_TRUE(b->staging(*first).empty());
    EXPECT_EQ(b->pendingCount(), 1U);
    ASSERT_TRUE(b->poll(*second));
    EXPECT_FALSE(b->retire(*first));
    EXPECT_EQ(b->readyCount(), 1U);
    Render::NullUploadLedger moved(std::move(*a));
    EXPECT_EQ(a->stagingBytes(), 0U);
    EXPECT_EQ(a->state(*first), Render::UploadTicketState::Invalid);
    EXPECT_EQ(moved.userTag(*first), 13U);
    EXPECT_EQ(moved.stagingBytes(), bytes.size());
    ASSERT_TRUE(moved.poll(*first));
    ASSERT_TRUE(moved.retire(*first));
    ASSERT_TRUE(b->retire(*second));
}

TEST(NullUploadLedgerTest, ChargesReadyCopiesAndAllowsOneOversizedUploadOnlyWhenEmpty)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto ledger = Render::NullUploadLedger::Create({.capacity = 4, .memoryResource = &memory,
                                                    .stagingBudgetBytes = 6});
    ASSERT_TRUE(ledger);
    constexpr std::array<std::byte, 3> small{};
    constexpr std::array<std::byte, 9> large{};
    auto first = ledger->submit({.bytes = small});
    auto second = ledger->submit({.bytes = small});
    ASSERT_TRUE(first && second);
    ASSERT_TRUE(ledger->poll(*first));
    auto blocked = ledger->submit({.bytes = small});
    ASSERT_FALSE(blocked);
    EXPECT_EQ(blocked.error().code, Render::RenderErrorCode::UploadLedgerFull);
    EXPECT_EQ(ledger->stagingBytes(), 6U);
    ASSERT_TRUE(ledger->retire(*first));
    EXPECT_FALSE(ledger->submit({.bytes = large}));
    ASSERT_TRUE(ledger->poll(*second));
    ASSERT_TRUE(ledger->retire(*second));
    auto oversized = ledger->submit({.bytes = large});
    ASSERT_TRUE(oversized);
    EXPECT_FALSE(ledger->submit({.bytes = small}));
    EXPECT_EQ(ledger->peakStagingBytes(), large.size());
    ASSERT_TRUE(ledger->poll(*oversized));
    ASSERT_TRUE(ledger->retire(*oversized));
    EXPECT_EQ(ledger->stagingBytes(), 0U);
    EXPECT_EQ(ledger->peakStagingBytes(), large.size());
}

TEST(NullUploadLedgerTest, StagingUsesConfiguredResourceAndFailedAllocationLeavesReusableSlot)
{
    class ToggleResource final : public std::pmr::memory_resource {
      public:
        bool reject = false;
        Core::usize live = 0;
      private:
        void* do_allocate(Core::usize bytes, Core::usize alignment) override
        {
            if (reject) throw std::bad_alloc{};
            auto* ptr = std::pmr::new_delete_resource()->allocate(bytes, alignment);
            ++live;
            return ptr;
        }
        void do_deallocate(void* ptr, Core::usize bytes, Core::usize alignment) override
        {
            --live;
            std::pmr::new_delete_resource()->deallocate(ptr, bytes, alignment);
        }
        bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
    } memory;
    auto ledger = Render::NullUploadLedger::Create({.capacity = 1, .memoryResource = &memory});
    ASSERT_TRUE(ledger);
    const auto baseline = memory.live;
    constexpr std::array<std::byte, 16> bytes{};
    memory.reject = true;
    auto failed = ledger->submit({.bytes = bytes});
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, Render::RenderErrorCode::DisplayListStorageAllocationFailed);
    EXPECT_EQ(ledger->liveCount(), 0U);
    EXPECT_EQ(ledger->peakStagingBytes(), 0U);
    memory.reject = false;
    auto retry = ledger->submit({.bytes = bytes});
    ASSERT_TRUE(retry);
    EXPECT_GT(memory.live, baseline);
    ASSERT_TRUE(ledger->poll(*retry));
    ASSERT_TRUE(ledger->retire(*retry));
    EXPECT_EQ(memory.live, baseline);
}

} // namespace Tina::Tests
