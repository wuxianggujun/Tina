#include "BgfxUIDisplayGeometry.hpp"

#include <gtest/gtest.h>

#include <tina/render/FramePin.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/render/RenderErrors.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <utility>

namespace Tina::Render::Bgfx {
namespace {

[[nodiscard]] UIDisplayListBuilder createBuilder(u32 commandCapacity = 2)
{
    auto result = UIDisplayListBuilder::Create({
        .commandCount = commandCapacity,
        .clipCount = 0,
        .batchCount = commandCapacity,
    });
    EXPECT_TRUE(result.has_value());
    return std::move(*result);
}

[[nodiscard]] Core::Result<UIDisplayListView>
buildDisplayList(UIDisplayListBuilder& builder, std::span<const UISolidQuadInput> quads)
{
    if (auto status = builder.beginFrame(); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    for (const UISolidQuadInput& quad : quads)
    {
        if (auto status = builder.addSolidQuad(quad); !status)
        {
            return Core::failure(std::move(status.error()));
        }
    }
    return builder.commit();
}

[[nodiscard]] constexpr std::array<UISolidQuadInput, 2> twoQuads() noexcept
{
    return {
        UISolidQuadInput{
            .paintOrdinal = 3,
            .bounds = {10, 20, 30, 40},
            .color = {.red = 128, .green = 64, .blue = 1, .alpha = 128},
            .cornerRadii = {
                .topLeft = 6.0F,
                .topRight = 4.0F,
                .bottomRight = 2.0F,
            },
        },
        UISolidQuadInput{
            .paintOrdinal = 9,
            .bounds = {-5, -7, 2, 3},
            .color = {.red = 10, .green = 20, .blue = 30, .alpha = 255},
        },
    };
}

[[nodiscard]] FrameResourceRef internTexture(RenderFramePacket& packet, u64 bindingKey)
{
    auto result = packet.intern(
        {
            .kind = FrameResourceKind::Texture2D,
            .deviceBindingKey = bindingKey,
        },
        FramePin{FramePinKind::Custom, bindingKey, nullptr, nullptr});
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? *result : FrameResourceRef{};
}

void expectVertex(const BgfxUIDisplayVertex& vertex, float x, float y, u32 abgr, float u = 0.0F, float v = 0.0F)
{
    EXPECT_FLOAT_EQ(vertex.x, x);
    EXPECT_FLOAT_EQ(vertex.y, y);
    EXPECT_EQ(vertex.abgr, abgr);
    EXPECT_FLOAT_EQ(vertex.u, u);
    EXPECT_FLOAT_EQ(vertex.v, v);
}

TEST(BgfxUIDisplayGeometryTest, EmptyDisplayListHasZeroRequirementsAndWritesNothing)
{
    constexpr BgfxUIDisplayVertex VertexSentinel{123.0F, 456.0F, 0xDEADBEEFU};
    constexpr u32 IndexSentinel = 0xA5A5A5A5U;
    std::array<BgfxUIDisplayVertex, 1> vertices{VertexSentinel};
    std::array<u32, 1> indices{IndexSentinel};

    auto requirements = checkedGeometryRequirements({});
    ASSERT_TRUE(requirements.has_value());
    EXPECT_EQ(requirements->vertexCount, 0U);
    EXPECT_EQ(requirements->indexCount, 0U);

    auto written = writeGeometry({}, vertices, indices);
    ASSERT_TRUE(written.has_value());
    EXPECT_EQ(written->vertexCount, 0U);
    EXPECT_EQ(written->indexCount, 0U);
    expectVertex(vertices.front(), VertexSentinel.x, VertexSentinel.y, VertexSentinel.abgr);
    EXPECT_EQ(indices.front(), IndexSentinel);
}

TEST(BgfxUIDisplayGeometryTest, ExpandsTwoSolidQuadsInPaintOrderWithAbsoluteIndicesAndAbgrColor)
{
    auto builder = createBuilder();
    constexpr auto Quads = twoQuads();
    auto displayList = buildDisplayList(builder, Quads);
    ASSERT_TRUE(displayList.has_value());

    auto requirements = checkedGeometryRequirements(*displayList);
    ASSERT_TRUE(requirements.has_value());
    EXPECT_EQ(requirements->vertexCount, 8U);
    EXPECT_EQ(requirements->indexCount, 12U);

    constexpr BgfxUIDisplayVertex VertexSentinel{321.0F, 654.0F, 0xCAFEBABEU};
    constexpr u32 IndexSentinel = 0xEFEFEFEFU;
    std::array<BgfxUIDisplayVertex, 9> vertices;
    std::array<u32, 13> indices;
    vertices.fill(VertexSentinel);
    indices.fill(IndexSentinel);

    auto written = writeGeometry(*displayList, vertices, indices);
    ASSERT_TRUE(written.has_value());
    EXPECT_EQ(written->vertexCount, 8U);
    EXPECT_EQ(written->indexCount, 12U);

    constexpr u32 FirstAbgr = 0x80014080U;
    expectVertex(vertices[0], 10.0F, 20.0F, FirstAbgr, 0.0F, 0.0F);
    expectVertex(vertices[1], 40.0F, 20.0F, FirstAbgr, 1.0F, 0.0F);
    expectVertex(vertices[2], 40.0F, 60.0F, FirstAbgr, 1.0F, 1.0F);
    expectVertex(vertices[3], 10.0F, 60.0F, FirstAbgr, 0.0F, 1.0F);
    for (usize index = 0; index < 4; ++index)
    {
        EXPECT_FLOAT_EQ(vertices[index].shapeWidth, 30.0F);
        EXPECT_FLOAT_EQ(vertices[index].shapeHeight, 40.0F);
        EXPECT_FLOAT_EQ(vertices[index].shapeParameter, 6.0F);
        EXPECT_FLOAT_EQ(vertices[index].cornerRadiusTopLeft, 6.0F);
        EXPECT_FLOAT_EQ(vertices[index].cornerRadiusTopRight, 4.0F);
        EXPECT_FLOAT_EQ(vertices[index].cornerRadiusBottomRight, 2.0F);
        EXPECT_FLOAT_EQ(vertices[index].cornerRadiusBottomLeft, 0.0F);
    }

    constexpr u32 SecondAbgr = 0xFF1E140AU;
    expectVertex(vertices[4], -5.0F, -7.0F, SecondAbgr, 0.0F, 0.0F);
    expectVertex(vertices[5], -3.0F, -7.0F, SecondAbgr, 1.0F, 0.0F);
    expectVertex(vertices[6], -3.0F, -4.0F, SecondAbgr, 1.0F, 1.0F);
    expectVertex(vertices[7], -5.0F, -4.0F, SecondAbgr, 0.0F, 1.0F);
    EXPECT_FLOAT_EQ(vertices[4].shapeWidth, 2.0F);
    EXPECT_FLOAT_EQ(vertices[4].shapeHeight, 3.0F);
    EXPECT_FLOAT_EQ(vertices[4].shapeParameter, 0.0F);
    expectVertex(vertices[8], VertexSentinel.x, VertexSentinel.y, VertexSentinel.abgr,
                 VertexSentinel.u, VertexSentinel.v);

    constexpr std::array<u32, 12> ExpectedIndices{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    EXPECT_TRUE(std::ranges::equal(std::span<const u32>{indices}.first(ExpectedIndices.size()), ExpectedIndices));
    EXPECT_EQ(indices.back(), IndexSentinel);
}

TEST(BgfxUIDisplayGeometryTest, InsufficientOutputCapacityLeavesBothBuffersUntouched)
{
    auto builder = createBuilder();
    constexpr auto Quads = twoQuads();
    auto displayList = buildDisplayList(builder, Quads);
    ASSERT_TRUE(displayList.has_value());

    constexpr BgfxUIDisplayVertex VertexSentinel{11.0F, 22.0F, 0x12345678U};
    constexpr u32 IndexSentinel = 0x87654321U;
    std::array<BgfxUIDisplayVertex, 8> vertices;
    std::array<u32, 12> indices;
    vertices.fill(VertexSentinel);
    indices.fill(IndexSentinel);

    auto shortVertices = writeGeometry(*displayList, std::span{vertices}.first(7), indices);
    ASSERT_FALSE(shortVertices.has_value());
    EXPECT_EQ(shortVertices.error().code, Core::CoreErrorCode::CapacityExceeded);
    EXPECT_TRUE(std::ranges::all_of(vertices, [&](const BgfxUIDisplayVertex& vertex) {
        return vertex.x == VertexSentinel.x && vertex.y == VertexSentinel.y && vertex.abgr == VertexSentinel.abgr
            && vertex.u == VertexSentinel.u && vertex.v == VertexSentinel.v;
    }));
    EXPECT_TRUE(std::ranges::all_of(indices, [](u32 index) { return index == IndexSentinel; }));

    auto shortIndices = writeGeometry(*displayList, vertices, std::span{indices}.first(11));
    ASSERT_FALSE(shortIndices.has_value());
    EXPECT_EQ(shortIndices.error().code, Core::CoreErrorCode::CapacityExceeded);
    EXPECT_TRUE(std::ranges::all_of(vertices, [&](const BgfxUIDisplayVertex& vertex) {
        return vertex.x == VertexSentinel.x && vertex.y == VertexSentinel.y && vertex.abgr == VertexSentinel.abgr
            && vertex.u == VertexSentinel.u && vertex.v == VertexSentinel.v;
    }));
    EXPECT_TRUE(std::ranges::all_of(indices, [](u32 index) { return index == IndexSentinel; }));
}

TEST(BgfxUIDisplayGeometryTest, UnsupportedCommandKindFailsBeforeWritingAnyGeometry)
{
    auto builder = createBuilder();
    constexpr auto Quads = twoQuads();
    auto displayList = buildDisplayList(builder, Quads);
    ASSERT_TRUE(displayList.has_value());
    auto* mutableCommands = const_cast<UIDrawCommand*>(displayList->commands().data());
    mutableCommands[1].kind = static_cast<UIDrawCommandKind>(0xFFU);

    constexpr BgfxUIDisplayVertex VertexSentinel{33.0F, 44.0F, 0x0BADF00DU, 9.0F, 8.0F};
    constexpr u32 IndexSentinel = 0xF00DBAADU;
    std::array<BgfxUIDisplayVertex, 8> vertices;
    std::array<u32, 12> indices;
    vertices.fill(VertexSentinel);
    indices.fill(IndexSentinel);

    auto requirements = checkedGeometryRequirements(*displayList);
    ASSERT_FALSE(requirements.has_value());
    EXPECT_EQ(requirements.error().code, Core::CoreErrorCode::Unsupported);
    auto written = writeGeometry(*displayList, vertices, indices);
    ASSERT_FALSE(written.has_value());
    EXPECT_EQ(written.error().code, Core::CoreErrorCode::Unsupported);
    EXPECT_TRUE(std::ranges::all_of(vertices, [&](const BgfxUIDisplayVertex& vertex) {
        return vertex.x == VertexSentinel.x && vertex.y == VertexSentinel.y && vertex.abgr == VertexSentinel.abgr
            && vertex.u == VertexSentinel.u && vertex.v == VertexSentinel.v;
    }));
    EXPECT_TRUE(std::ranges::all_of(indices, [](u32 index) { return index == IndexSentinel; }));
}

TEST(BgfxUIDisplayGeometryTest, ExpandsGlyphCommandsWithNormalizedAtlasUv)
{
    auto builder = createBuilder(1);
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addGlyphQuad({
                        .paintOrdinal = 1,
                        .bounds = {10, 20, 8, 16},
                        .color = {.red = 255, .green = 255, .blue = 255, .alpha = 255},
                        .atlasUv = {4, 8, 4, 8},
                        .atlasPage = 0,
                    })
                    .has_value());
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList.has_value());

    BgfxUIAtlasPageTable pages{};
    pages.pages[0] = UIAtlasPageSize{.width = 16, .height = 32};
    pages.pageCount = 1;

    auto requirements = checkedGeometryRequirements(*displayList);
    ASSERT_TRUE(requirements.has_value());
    EXPECT_EQ(requirements->vertexCount, 4U);
    EXPECT_EQ(requirements->indexCount, 6U);

    std::array<BgfxUIDisplayVertex, 4> vertices{};
    std::array<u32, 6> indices{};
    auto written = writeGeometry(*displayList, vertices, indices, pages);
    ASSERT_TRUE(written.has_value());
    EXPECT_FLOAT_EQ(vertices[0].u, 4.0F / 16.0F);
    EXPECT_FLOAT_EQ(vertices[0].v, 8.0F / 32.0F);
    EXPECT_FLOAT_EQ(vertices[2].u, 8.0F / 16.0F);
    EXPECT_FLOAT_EQ(vertices[2].v, 16.0F / 32.0F);
    EXPECT_EQ(indices[5], 3U);
}

TEST(BgfxUIDisplayGeometryTest, PreservesFractionalGlyphEdgesAndRejectsOutOfBoundsBeforeWriting)
{
    auto builder = createBuilder(2);
    ASSERT_TRUE(builder.beginFrame());
    const UISolidQuadVertices corners{{0.25F, 0.5F}, {7.75F, 0.5F}, {7.75F, 8}, {0.25F, 8}};
    for (u32 i = 0; i < 2; ++i)
    {
        ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = i, .bounds = {0, 0, 8, 8},
            .color = {255, 255, 255, 255}, .atlasUv = {0, 0, 8, 8}, .vertices = corners}));
    }
    auto list = builder.commit();
    ASSERT_TRUE(list);
    BgfxUIAtlasPageTable pages{};
    pages.pages[0] = {16, 16};
    pages.pageCount = 1;
    std::array<BgfxUIDisplayVertex, 8> vertices{};
    std::array<u32, 12> indices{};
    ASSERT_TRUE(writeGeometry(*list, vertices, indices, pages));
    EXPECT_EQ(vertices[0].x, 0.25F);
    EXPECT_EQ(vertices[0].y, 0.5F);
    EXPECT_EQ(vertices[2].x, 7.75F);
    EXPECT_EQ(vertices[2].y, 8.0F);

    auto& corrupt = const_cast<UIDrawCommand&>(list->commands()[1]);
    corrupt.vertices->topRight.x = corrupt.vertices->bottomRight.x = 8.25F;
    vertices[0].x = 123.0F;
    indices[0] = 456;
    EXPECT_FALSE(checkedGeometryRequirements(*list));
    EXPECT_FALSE(writeGeometry(*list, vertices, indices, pages));
    EXPECT_EQ(vertices[0].x, 123.0F);
    EXPECT_EQ(indices[0], 456U);
}

TEST(BgfxUIDisplayGeometryTest, MsdfSubpixelTapsStayInsideEachGlyphInTheSameBatch)
{
    auto builder = createBuilder(2);
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = 1, .bounds = {0, 0, 12, 12},
        .color = {255, 255, 255, 255}, .atlasUv = {2, 3, 36, 40},
        .imageKind = UIGlyphImageKind::Msdf, .distanceRange = 4.0F}));
    ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = 2, .bounds = {12, 0, 1, 1},
        .color = {255, 255, 255, 255}, .atlasUv = {38, 3, 1, 1},
        .imageKind = UIGlyphImageKind::Msdf, .distanceRange = 4.0F}));
    const auto list = builder.commit();
    ASSERT_TRUE(list.has_value());
    ASSERT_EQ(list->batches().size(), 1U);

    BgfxUIAtlasPageTable pages{};
    pages.pages[0] = {.width = 64, .height = 128};
    pages.pageCount = 1;
    std::array<BgfxUIDisplayVertex, 8> vertices{};
    std::array<u32, 12> indices{};
    ASSERT_TRUE(writeGeometry(*list, vertices, indices, pages).has_value());
    for (usize i = 0; i < vertices.size(); ++i)
    {
        const auto& v = vertices[i];
        EXPECT_FLOAT_EQ(v.glyphImageKind, 1.0F);
        EXPECT_FLOAT_EQ(v.shapeWidth, 4.0F / 64.0F);
        EXPECT_FLOAT_EQ(v.shapeHeight, 4.0F / 128.0F);
        EXPECT_FLOAT_EQ(v.cornerRadiusTopLeft, (i < 4 ? 2.5F : 38.5F) / 64.0F);
        EXPECT_FLOAT_EQ(v.cornerRadiusTopRight, 3.5F / 128.0F);
        EXPECT_FLOAT_EQ(v.cornerRadiusBottomRight, (i < 4 ? 37.5F : 38.5F) / 64.0F);
        EXPECT_FLOAT_EQ(v.cornerRadiusBottomLeft, (i < 4 ? 42.5F : 3.5F) / 128.0F);
    }
    EXPECT_FLOAT_EQ(vertices[0].u, 2.0F / 64.0F);
    EXPECT_FLOAT_EQ(vertices[2].v, 43.0F / 128.0F);
}

TEST(BgfxUIDisplayGeometryTest, GlyphWithoutAtlasPageFailsWithoutWriting)
{
    auto builder = createBuilder(1);
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addGlyphQuad({
                        .paintOrdinal = 1,
                        .bounds = {0, 0, 4, 4},
                        .color = {.red = 1, .green = 1, .blue = 1, .alpha = 1},
                        .atlasUv = {0, 0, 4, 4},
                        .atlasPage = 0,
                    })
                    .has_value());
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList.has_value());

    constexpr BgfxUIDisplayVertex VertexSentinel{1.0F, 2.0F, 3U, 4.0F, 5.0F};
    std::array<BgfxUIDisplayVertex, 4> vertices;
    std::array<u32, 6> indices;
    vertices.fill(VertexSentinel);
    indices.fill(99U);

    auto written = writeGeometry(*displayList, vertices, indices, {});
    ASSERT_FALSE(written.has_value());
    EXPECT_EQ(written.error().code, Core::CoreErrorCode::Unsupported);
    EXPECT_TRUE(std::ranges::all_of(vertices, [&](const BgfxUIDisplayVertex& vertex) {
        return vertex.x == VertexSentinel.x && vertex.y == VertexSentinel.y;
    }));
}

TEST(BgfxUIDisplayGeometryTest, BitmapGlyphsKeepImageKindAndRejectCorruptSamplingBeforeWriting)
{
    auto builder = createBuilder(2);
    ASSERT_TRUE(builder.beginFrame());
    for (const auto kind : {UIGlyphImageKind::BitmapCoverage, UIGlyphImageKind::BitmapColor}) {
        ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = static_cast<u32>(kind), .bounds = {0, 0, 8, 8},
            .color = {128, 64, 32, 128}, .atlasUv = {0, 0, 4, 4}, .imageKind = kind}));
    }
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList);
    BgfxUIAtlasPageTable pages;
    pages.pages[0] = {16, 16}; pages.pageCount = 1;
    std::array<BgfxUIDisplayVertex, 8> vertices{};
    std::array<u32, 12> indices{};
    ASSERT_TRUE(writeGeometry(*displayList, vertices, indices, pages));
    EXPECT_FLOAT_EQ(vertices[0].glyphImageKind, 3);
    EXPECT_FLOAT_EQ(vertices[4].glyphImageKind, 4);
    EXPECT_EQ(vertices[4].abgr, 0x80204080U);
    auto& corrupt = const_cast<UIDrawCommand&>(displayList->commands()[0]);
    corrupt.sampling = UITextureSampling::Linear;
    vertices[0].x = 123;
    EXPECT_FALSE(writeGeometry(*displayList, vertices, indices, pages));
    EXPECT_FLOAT_EQ(vertices[0].x, 123);
}

TEST(BgfxUIDisplayGeometryTest, ExpandsImageCommandsWithTheirNormalizedUvWithoutAtlasState)
{
    RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    const FrameResourceRef texture = internTexture(packet, 91);
    ASSERT_TRUE(texture.hasValue());

    auto builder = createBuilder(1);
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addImageQuad({
                        .paintOrdinal = 1,
                        .bounds = {10, 20, 8, 16},
                        .color = {.red = 64, .green = 32, .blue = 16, .alpha = 64},
                        .texture = texture,
                        .resourceOrdinal = 0,
                        .uv = {.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.625F, .v1 = 0.75F},
                        .sampling = UITextureSampling::Nearest,
                    })
                    .has_value());
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList.has_value());

    std::array<BgfxUIDisplayVertex, 4> vertices{};
    std::array<u32, 6> indices{};
    auto written = writeGeometry(*displayList, vertices, indices);
    ASSERT_TRUE(written.has_value());
    EXPECT_EQ(written->vertexCount, 4U);
    EXPECT_EQ(written->indexCount, 6U);
    expectVertex(vertices[0], 10.0F, 20.0F, 0x40102040U, 0.125F, 0.25F);
    expectVertex(vertices[1], 18.0F, 20.0F, 0x40102040U, 0.625F, 0.25F);
    expectVertex(vertices[2], 18.0F, 36.0F, 0x40102040U, 0.625F, 0.75F);
    expectVertex(vertices[3], 10.0F, 36.0F, 0x40102040U, 0.125F, 0.75F);
    EXPECT_EQ(indices[5], 3U);
}

TEST(BgfxUIDisplayGeometryTest, KeepsPerImageSamplingBoundsWithinOneBatchWithoutShrinkingUv)
{
    RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1));
    const auto image = internTexture(packet, 93);
    constexpr std::array sources{
        UINormalizedUvRect{0.0F, 0.0F, 1.0F / 41.0F, 1.0F},
        UINormalizedUvRect{},
        UINormalizedUvRect{1.0F / 41.0F, 5.0F / 47.0F, 1.0F, 6.0F / 47.0F},
    };
    for (const auto sampling : {UITextureSampling::Linear, UITextureSampling::Nearest})
    {
        auto builder = createBuilder(3);
        ASSERT_TRUE(builder.beginFrame());
        u32 ordinal = 0;
        for (const auto uv : sources)
        {
            ASSERT_TRUE(builder.addImageQuad({.paintOrdinal = ++ordinal, .bounds = {0, 0, 51, 59},
                                              .color = {255, 255, 255, 255}, .texture = image,
                                              .uv = uv, .sampling = sampling}));
        }
        auto list = builder.commit();
        ASSERT_TRUE(list);
        std::vector<BgfxUIBatch> draws;
        ASSERT_TRUE(prepareUIBatches(*list, {51, 59}, {}, draws));
        ASSERT_EQ(draws.size(), 1U);
        std::array<BgfxUIDisplayVertex, 12> vertices{};
        std::array<u32, 18> indices{};
        writePreparedUIGeometry(*list, draws, vertices, indices, {});
        for (usize i = 0; i < sources.size(); ++i)
        {
            const auto uv = sources[i];
            EXPECT_EQ(vertices[i * 4].u, uv.u0);
            EXPECT_EQ(vertices[i * 4].v, uv.v0);
            EXPECT_EQ(vertices[i * 4 + 2].u, uv.u1);
            EXPECT_EQ(vertices[i * 4 + 2].v, uv.v1);
            for (const auto& v : std::span{vertices}.subspan(i * 4, 4))
            {
                EXPECT_EQ(v.cornerRadiusTopLeft, uv.u0);
                EXPECT_EQ(v.cornerRadiusTopRight, uv.v0);
                EXPECT_EQ(v.cornerRadiusBottomRight, i == 1 ? 0.0F : uv.u1);
                EXPECT_EQ(v.cornerRadiusBottomLeft, i == 1 ? 0.0F : uv.v1);
            }
        }
    }
}

TEST(BgfxUIDisplayGeometryTest, CopiesExplicitSolidQuadVerticesExactly)
{
    auto builder = createBuilder(1);
    constexpr UISolidQuadVertices ExplicitVertices{
        .topLeft = {11.25F, 22.5F},
        .topRight = {35.5F, 24.0F},
        .bottomRight = {38.75F, 54.5F},
        .bottomLeft = {14.5F, 53.0F},
    };
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 1,
                        .bounds = {10, 20, 30, 40},
                        .color = {.red = 64, .green = 32, .blue = 16, .alpha = 64},
                        .vertices = ExplicitVertices,
                    })
                    .has_value());
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList.has_value());

    std::array<BgfxUIDisplayVertex, 4> vertices{};
    std::array<u32, 6> indices{};
    auto written = writeGeometry(*displayList, vertices, indices);
    ASSERT_TRUE(written.has_value());
    expectVertex(vertices[0], ExplicitVertices.topLeft.x, ExplicitVertices.topLeft.y,
                 0x40102040U, 0.0F, 0.0F);
    expectVertex(vertices[1], ExplicitVertices.topRight.x, ExplicitVertices.topRight.y,
                 0x40102040U, 1.0F, 0.0F);
    expectVertex(vertices[2], ExplicitVertices.bottomRight.x, ExplicitVertices.bottomRight.y,
                 0x40102040U, 1.0F, 1.0F);
    expectVertex(vertices[3], ExplicitVertices.bottomLeft.x, ExplicitVertices.bottomLeft.y,
                 0x40102040U, 0.0F, 1.0F);
    constexpr std::array<u32, 6> ExpectedIndices{0, 1, 2, 0, 2, 3};
    EXPECT_EQ(indices, ExpectedIndices);
}

TEST(BgfxUIDisplayGeometryTest, LineCoveragePreservesThinStrokesAndSnapsOnePixelRules)
{
    auto builder = createBuilder(3);
    ASSERT_TRUE(builder.beginFrame());
    const std::array lines{
        UISolidQuadVertices{{2, 4.5F}, {12, 4.5F}, {12, 5.5F}, {2, 5.5F}},
        UISolidQuadVertices{{2, 4}, {12, 4}, {12, 4.25F}, {2, 4.25F}},
        UISolidQuadVertices{{2, 4}, {6, 7}, {6, 9}, {2, 6}}};
    for (u32 i = 0; i < lines.size(); ++i)
    {
        ASSERT_TRUE(builder.addSolidQuad({.paintOrdinal = i, .bounds = {0, 0, 16, 16},
            .color = {64, 32, 16, 64}, .vertices = lines[i], .lineCoverage = true}));
    }
    auto list = builder.commit();
    ASSERT_TRUE(list);
    ASSERT_EQ(list->batches().size(), 1U);
    std::array<BgfxUIDisplayVertex, 12> vertices{};
    std::array<u32, 18> indices{};
    ASSERT_TRUE(writeGeometry(*list, vertices, indices));
    EXPECT_FLOAT_EQ(vertices[0].shapeParameter, 0.0F);
    EXPECT_FLOAT_EQ(vertices[0].y, 5.0F);
    EXPECT_FLOAT_EQ(vertices[2].y, 6.0F);
    EXPECT_FLOAT_EQ(vertices[4].shapeParameter, -0.5F);
    EXPECT_FLOAT_EQ(vertices[4].y, 3.5F);
    EXPECT_FLOAT_EQ(vertices[6].y, 4.75F);
    EXPECT_FLOAT_EQ(vertices[4].v, -0.5F);
    EXPECT_FLOAT_EQ(vertices[6].v, 0.75F);
    EXPECT_FLOAT_EQ(vertices[8].shapeWidth, 4.0F);
    EXPECT_FLOAT_EQ(vertices[8].shapeHeight, 1.6F);
    EXPECT_FLOAT_EQ(vertices[8].x, 1.5F);
    EXPECT_FLOAT_EQ(vertices[8].y, 2.75F);
    EXPECT_FLOAT_EQ(vertices[8].v, -0.7F);
}

TEST(BgfxUIDisplayGeometryTest, RejectsLineCoverageWithoutExplicitCorners)
{
    auto builder = createBuilder(1);
    ASSERT_TRUE(builder.beginFrame());
    EXPECT_FALSE(builder.addSolidQuad({.bounds = {0, 0, 10, 10}, .lineCoverage = true}));
}

TEST(BgfxUIDisplayGeometryTest, EncodesFilledAndStrokedEllipsesInShapeParameter)
{
    auto builder = createBuilder(2);
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidEllipse({
                        .paintOrdinal = 1,
                        .bounds = {10, 20, 8, 6},
                        .color = {.red = 64, .green = 32, .blue = 16, .alpha = 64},
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addSolidEllipse({
                        .paintOrdinal = 2,
                        .bounds = {20, 30, 12, 10},
                        .color = {.red = 64, .green = 32, .blue = 16, .alpha = 64},
                        .strokeWidth = 3.0F,
                    })
                    .has_value());
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList.has_value());

    std::array<BgfxUIDisplayVertex, 8> vertices{};
    std::array<u32, 12> indices{};
    auto written = writeGeometry(*displayList, vertices, indices);
    ASSERT_TRUE(written.has_value());
    for (usize index = 0; index < 4; ++index)
    {
        EXPECT_FLOAT_EQ(vertices[index].shapeParameter, -1.0F);
        EXPECT_FLOAT_EQ(vertices[index].shapeWidth, 8.0F);
        EXPECT_FLOAT_EQ(vertices[index].shapeHeight, 6.0F);
    }
    for (usize index = 4; index < 8; ++index)
    {
        EXPECT_FLOAT_EQ(vertices[index].shapeParameter, -(3.0F + 1.0F));
        EXPECT_FLOAT_EQ(vertices[index].shapeWidth, 12.0F);
        EXPECT_FLOAT_EQ(vertices[index].shapeHeight, 10.0F);
    }
}

TEST(BgfxUIDisplayGeometryTest, ClipsEntireBatchesBeforeBudgetingAndCompactsAbsoluteIndices)
{
    auto builder = UIDisplayListBuilder::Create({.commandCount = 4, .clipCount = 3, .batchCount = 4});
    ASSERT_TRUE(builder);
    ASSERT_TRUE(builder->beginFrame());
    const auto add = [&](u32 ordinal, UIPixelRect bounds, UIPixelRect clip) {
        return builder->addSolidQuad({.paintOrdinal = ordinal, .bounds = bounds,
                                      .color = {255, 255, 255, 255}, .effectiveClip = clip});
    };
    ASSERT_TRUE(add(1, {1, 2, 6, 4}, {-2, -2, 12, 12}));
    ASSERT_TRUE(add(2, {33, 2, 8, 8}, {32, 0, 16, 16})); // clip starts at right edge
    ASSERT_TRUE(add(3, {17, 5, 4, 5}, {16, 0, 32, 20}));
    auto list = builder->commit();
    ASSERT_TRUE(list);
    ASSERT_EQ(list->batches().size(), 3U);
    std::vector<BgfxUIBatch> draws(1); // prior scene
    auto plan = prepareUIBatches(*list, {32, 16}, {}, draws);
    ASSERT_TRUE(plan);
    EXPECT_EQ(plan->firstBatch, 1U);
    EXPECT_EQ(plan->batchCount, 2U);
    EXPECT_EQ(plan->vertexCount, 8U);
    EXPECT_EQ(plan->indexCount, 12U);
    ASSERT_EQ(draws.size(), 3U);
    EXPECT_EQ(draws[1].scissor.width, 10U);
    EXPECT_EQ(draws[2].sourceBatch, 2U);
    EXPECT_EQ(draws[2].scissor.width, 16U);
    EXPECT_EQ(draws[2].scissor.height, 16U);
    EXPECT_EQ(draws[2].firstQuad, 1U);
    std::array<BgfxUIDisplayVertex, 8> vertices{};
    std::array<u32, 12> indices{};
    writePreparedUIGeometry(*list, std::span{draws}.subspan(plan->firstBatch, plan->batchCount), vertices, indices, {});
    EXPECT_FLOAT_EQ(vertices[4].x, 17.0F);
    EXPECT_EQ(indices[6], 4U);
    EXPECT_EQ(indices[11], 7U);

    const_cast<UIDrawCommand&>(list->commands()[1]).strokeWidth = -1.0F;
    EXPECT_FALSE(prepareUIBatches(*list, {32, 16}, {}, draws));
    EXPECT_EQ(draws.size(), 3U); // no partial append after a bad invisible command
}

TEST(BgfxUIDisplayGeometryTest, FullyOffscreenBatchCostsNothingButPartlyVisibleBatchKeepsPaintOrder)
{
    auto builder = createBuilder();
    auto quads = twoQuads();
    auto list = buildDisplayList(builder, quads);
    ASSERT_TRUE(list);
    ASSERT_EQ(list->batches().size(), 1U);
    std::vector<BgfxUIBatch> draws;
    auto hidden = prepareUIBatches(*list, {10, 20}, {}, draws);
    ASSERT_TRUE(hidden);
    EXPECT_EQ(hidden->vertexCount, 0U);
    EXPECT_TRUE(draws.empty());
    auto visible = prepareUIBatches(*list, {11, 21}, {}, draws);
    ASSERT_TRUE(visible);
    EXPECT_EQ(visible->vertexCount, 8U);
    EXPECT_EQ(visible->batchCount, 1U);
}

TEST(BgfxUIDisplayGeometryTest, PreflightsGlyphAtlasBeforeAnyWriteEvenOutsideViewport)
{
    auto builder = createBuilder(1);
    ASSERT_TRUE(builder.beginFrame());
    ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = 1, .bounds = {20, 20, 4, 4},
                                      .color = {255, 255, 255, 255}, .atlasUv = {7, 1, 2, 2}}));
    auto list = builder.commit();
    ASSERT_TRUE(list);
    std::vector<BgfxUIBatch> draws;
    EXPECT_FALSE(prepareUIBatches(*list, {8, 8}, {}, draws));
    BgfxUIAtlasPageTable pages{};
    pages.pageCount = 1;
    pages.pages[0] = {8, 8};
    EXPECT_FALSE(prepareUIBatches(*list, {8, 8}, pages, draws));
    EXPECT_TRUE(draws.empty());
    pages.pages[0].width = 9;
    ASSERT_TRUE(prepareUIBatches(*list, {8, 8}, pages, draws));
    EXPECT_TRUE(draws.empty());
}

TEST(BgfxUIDisplayGeometryTest, PreservesImageSubpixelEdgesAndValidatesBatchIdentity)
{
    RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1));
    const auto image = internTexture(packet, 4);
    const auto other = internTexture(packet, 5);
    auto builder = createBuilder(1);
    ASSERT_TRUE(builder.beginFrame());
    const UISolidQuadVertices points{{1.25F, 1.5F}, {4.5F, 1.5F}, {4.5F, 4.25F}, {1.25F, 4.25F}};
    ASSERT_TRUE(builder.addImageQuad({.paintOrdinal = 1, .bounds = {1, 1, 4, 4},
                                      .color = {255, 255, 255, 255}, .texture = image,
                                      .uv = {0.0F, 0.0F, 1.0F, 1.0F}, .vertices = points}));
    auto list = builder.commit();
    ASSERT_TRUE(list);
    std::vector<BgfxUIBatch> draws;
    ASSERT_TRUE(prepareUIBatches(*list, {8, 8}, {}, draws));
    std::array<BgfxUIDisplayVertex, 4> vertices{};
    std::array<u32, 6> indices{};
    writePreparedUIGeometry(*list, draws, vertices, indices, {});
    EXPECT_FLOAT_EQ(vertices[0].x, 1.25F);
    EXPECT_FLOAT_EQ(vertices[2].y, 4.25F);
    const_cast<UIDrawCommand&>(list->commands()[0]).texture = other;
    auto invalid = prepareUIBatches(*list, {8, 8}, {}, draws);
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, RenderErrorCode::InvalidDrawCommand);
    EXPECT_EQ(draws.size(), 1U);
}

TEST(BgfxUIDisplayGeometryTest, ReusesCallerOwnedStorageForThreeHundredWrites)
{
    auto builder = createBuilder();
    constexpr auto Quads = twoQuads();
    auto displayList = buildDisplayList(builder, Quads);
    ASSERT_TRUE(displayList.has_value());
    std::array<BgfxUIDisplayVertex, 8> vertices{};
    std::array<u32, 12> indices{};
    BgfxUIDisplayVertex* const fixedVertices = vertices.data();
    u32* const fixedIndices = indices.data();

    for (u32 iteration = 0; iteration < 300; ++iteration)
    {
        auto written = writeGeometry(*displayList, vertices, indices);
        ASSERT_TRUE(written.has_value());
        EXPECT_EQ(written->vertexCount, vertices.size());
        EXPECT_EQ(written->indexCount, indices.size());
        EXPECT_EQ(vertices.data(), fixedVertices);
        EXPECT_EQ(indices.data(), fixedIndices);
        EXPECT_EQ(vertices[0].abgr, 0x80014080U);
        EXPECT_EQ(indices[11], 7U);
    }
}

} // namespace
} // namespace Tina::Render::Bgfx
