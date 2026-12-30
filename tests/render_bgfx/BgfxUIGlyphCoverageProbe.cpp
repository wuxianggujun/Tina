#include <tina/core/io/ReadFile.hpp>
#include <tina/core/text/Utf8.hpp>
#include <tina/integration/UIRenderDisplayList.hpp>
#include <tina/ui/UI.hpp>
#include <tina/ui/text/FreeTypeTextRasterizerFactory.hpp>

#include "BgfxUIReadback.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <memory_resource>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Tina::Render::Bgfx {
namespace {

// Full-width BMP ideographs with no kerning. The half-unit inset exercises
// fractional X phases while the default snap aligns the shared baseline.
constexpr std::u16string_view Text = u"生命魔法背包装备";
constexpr u32 Width = 288, Height = 64;
constexpr float Inset = 8.5F;
struct GlyphCase final {
    const char* name;
    float logicalSize;
    float scale;
};
constexpr GlyphCase Cases[]{
    {"Scale100", 12, 1}, {"Scale125", 12, 1.25F}, {"Scale150", 12, 1.5F},
    {"Scale175", 12, 1.75F}, {"Scale200", 12, 2},
    // Same 24 px/em with a different origin (12.75 instead of 17 px).
    {"Em24Fractional", 16, 1.5F},
    // Either side of the four-tap cutoff, the blend midpoint and single-tap cutoff.
    {"Em23", 11.5F, 2}, {"Em25", 12.5F, 2}, {"Em27", 13.5F, 2},
    {"Em29", 14.5F, 2}, {"Em30", 15, 2}, {"Em31", 15.5F, 2},
};

// Direct unhinted outlines, with no distance field, GPU sampling or atlas UVs.
// All X phases in this fixture land on the 1/8 pixel grid. Integrate the
// high-resolution gray samples into the target pixels before comparing ink.
void referenceCoverage(FT_Face face, GlyphCase sample, float baseline, std::vector<double>& coverage)
{
    constexpr i32 factor = 8;
    const float scale = sample.scale;
    const i32 em = static_cast<i32>(sample.logicalSize * scale * factor);
    ASSERT_EQ(em, sample.logicalSize * scale * factor);
    ASSERT_EQ(FT_Set_Pixel_Sizes(face, 0, em), 0);
    i32 pen = static_cast<i32>(Inset * scale * factor);
    ASSERT_EQ(pen, Inset * scale * factor);
    const i32 base = static_cast<i32>(std::lround(baseline * scale)) * factor;
    for (const auto ch : Text)
    {
        ASSERT_EQ(FT_Load_Char(face, ch, FT_LOAD_RENDER | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP), 0);
        const auto& glyph = *face->glyph;
        const auto& bitmap = glyph.bitmap;
        ASSERT_EQ(bitmap.pixel_mode, FT_PIXEL_MODE_GRAY);
        ASSERT_GT(bitmap.pitch, 0);
        ASSERT_EQ(glyph.advance.x, em * 64);
        const i32 left = pen + glyph.bitmap_left;
        const i32 top = base - glyph.bitmap_top;
        ASSERT_GE(left, 0);
        ASSERT_GE(top, 0);
        ASSERT_LE(left + bitmap.width, Width * factor);
        ASSERT_LE(top + bitmap.rows, Height * factor);
        for (u32 y = 0; y < bitmap.rows; ++y)
        {
            for (u32 x = 0; x < bitmap.width; ++x)
            {
                const usize pixel = ((top + y) / factor) * Width + (left + x) / factor;
                coverage[pixel] += bitmap.buffer[y * bitmap.pitch + x] / (255.0 * factor * factor);
            }
        }
        pen += em;
    }
}

void compareCoverage(const Rgba8FrameCapture& frame, const std::vector<double>& reference, GlyphCase sample)
{
    double ink = 0, expected = 0, error = 0, peak = 0;
    usize worst = 0;
    for (usize i = 0; i < reference.size(); ++i)
    {
        const auto* rgb = frame.rgba8Pixels.data() + i * 4;
        ASSERT_TRUE(rgb[0] == rgb[1] && rgb[1] == rgb[2]) << "Non-gray pixel at " << i % Width << ',' << i / Width;
        const double actual = std::to_integer<u8>(rgb[0]) / 255.0;
        ink += actual;
        expected += reference[i];
        const double delta = std::abs(actual - reference[i]);
        error += delta;
        if (delta > peak)
        {
            peak = delta;
            worst = i;
        }
    }
    ASSERT_GT(expected, 0);
    ::testing::Test::RecordProperty(sample.name,
        std::format("ink={:.2f} reference={:.2f} bias={:.4f} absoluteError={:.4f} worstPixel={:.4f} at=({}, {})",
                    ink, expected, ink / expected - 1, error / expected, peak, worst % Width, worst / Width));
    // Normalize by ink, not frame area: empty margins must not dilute errors.
    // A quarter-pixel horizontal shift preserves ink but costs over 14% on
    // this fixture. Also catch a single lost stroke hidden by the other glyphs.
    EXPECT_NEAR(ink / expected, 1.0, 0.02);
    EXPECT_LT(error / expected, 0.05);
    const bool minified = sample.logicalSize * sample.scale <= 24.0F;
    EXPECT_LT(peak, minified ? 0.25 : 0.45) << "pixel=(" << worst % Width << ',' << worst / Width << ')';
}

// Optional native-resolution evidence. Each row pairs the actual grayscale
// readback with the outline reference, using a top-down Win32 bitmap.
void saveComparison(const std::filesystem::path& path, const std::vector<u32>& pixels)
{
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info);
    info.biWidth = Width * 2;
    info.biHeight = -static_cast<LONG>(Height * std::size(Cases));
    info.biPlanes = 1;
    info.biBitCount = 32;
    BITMAPFILEHEADER header{};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(info);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(pixels.size() * sizeof(u32));
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&info), sizeof(info));
    out.write(reinterpret_cast<const char*>(pixels.data()), header.bfSize - header.bfOffBits);
    out.close();
    ASSERT_TRUE(out);
}

TEST(BgfxUIGlyphCoverageProbe, SmallCjkTextTracksOutlinesAndReusesAtlasAcrossScales)
{
#ifdef TINA_UI_FONT_PATH
    const char* path = TINA_UI_FONT_PATH;
#else
    const char* path = std::getenv("TINA_UI_FONT_PATH");
#endif
    if (!path || !*path) { GTEST_SKIP() << "Set TINA_UI_FONT_PATH to a full-width CJK outline font"; }
    auto bytes = Core::readFile(path, {.maxBytes = 64U * 1024U * 1024U,
                                      .memoryResource = std::pmr::get_default_resource()});
    ASSERT_TRUE(bytes) << bytes.error().message;
    FT_Library library{};
    ASSERT_EQ(FT_Init_FreeType(&library), 0);
    const std::unique_ptr<std::remove_pointer_t<FT_Library>, decltype(&FT_Done_FreeType)> ft(library, FT_Done_FreeType);
    FT_Face face{};
    ASSERT_EQ(FT_New_Memory_Face(library, reinterpret_cast<const FT_Byte*>(bytes->data()),
                                 static_cast<FT_Long>(bytes->size()), 0, &face), 0);
    const std::unique_ptr<FT_FaceRec, decltype(&FT_Done_Face)> font(face, FT_Done_Face);
    for (const auto ch : Text)
    {
        if (!FT_Get_Char_Index(face, ch)) { GTEST_SKIP() << "Font lacks the CJK fixture glyphs"; }
    }
    RecordProperty("Font", path);
    auto windows = Core::GenerationPool<int, Platform::WindowRegistryTag>::Create(1);
    ASSERT_TRUE(windows);
    const auto window = windows->tryEmplace(0);
    ASSERT_TRUE(window);
    auto rasterizer = UI::createFreeTypeTextRasterizer();
    ASSERT_TRUE(rasterizer);
    auto created = UI::UIContext::Create(*window, {
        .nodeCapacity = 2, .rootCapacity = 1, .paintSnapshotCapacity = Text.size(),
        .glyphAtlas = {256, 256, Text.size()}, .applyDefaultProductChrome = false,
    }, std::move(*rasterizer));
    ASSERT_TRUE(created) << created.error().message;
    auto& context = **created;
    ASSERT_TRUE(context.text().openTextFont(*bytes));
    auto root = context.authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    auto updater = context.authoring().treeUpdater(*root);
    ASSERT_TRUE(updater);
    const auto label = updater->createElement(root->rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(label);
    std::array<char, 3 * Text.size()> utf8{};
    const auto length = Core::convertUtf16ToStrictUtf8(Text, utf8);
    ASSERT_TRUE(length);
    ASSERT_TRUE(updater->setText(*label, std::string_view{utf8.data(), *length}));

    BgfxUIReadback probe;
    ASSERT_NO_FATAL_FAILURE(probe.initialize(Width, Height));
    RenderFramePacket packet;
    auto scene = RenderSceneBuilder::Create();
    ASSERT_TRUE(scene);
    auto builder = UIDisplayListBuilder::Create({.commandCount = Text.size(), .clipCount = 1, .batchCount = 1});
    ASSERT_TRUE(builder);
    const auto* output = _wgetenv(L"TINA_UI_GLYPH_CAPTURE");
    std::vector<u32> comparison;
    std::vector<std::byte> firstFrame;
    auto publication = context.publication();
    u64 revision = 0;
    for (usize i = 0; i <= std::size(Cases); ++i)
    {
        const auto sample = Cases[i % std::size(Cases)];
        const float scale = sample.scale;
        SCOPED_TRACE(sample.name);
        if (i == 0 || sample.logicalSize != Cases[i - 1].logicalSize)
        {
            ASSERT_TRUE(updater->setTextStyle(*label, {.logicalSize = sample.logicalSize, .color = UI::rgb(0xFFFFFF)}));
        }
        ASSERT_TRUE(context.text().setRasterScale({scale, scale}));
        ASSERT_TRUE(publication.commitLayout({Width / scale, Height / scale}, {.left = Inset, .top = 4.0F}));
        const auto paint = publication.committedPaint();
        ASSERT_EQ(paint.size(), Text.size());
        for (const auto& entry : paint.entries())
        {
            ASSERT_EQ(entry.kind, UI::UICommittedPaintKind::Glyph);
            ASSERT_EQ(entry.glyphImageKind, UI::UIGlyphImageKind::Msdf);
            ASSERT_EQ(entry.glyphRunOrigin.x, Inset);
        }
        const UIGlyphAtlasPageView atlas{publication.glyphAtlasWidth(), publication.glyphAtlasHeight(),
                                         publication.glyphAtlasPixels(), publication.glyphAtlasPageRevision()};
        if (i == 0) { revision = atlas.pageRevision; }
        ASSERT_GT(revision, 0U);
        EXPECT_EQ(atlas.pageRevision, revision);
        auto list = Integration::buildUIDisplayList(*builder, paint, {.framebufferViewport = {0, 0, Width, Height}});
        ASSERT_TRUE(list) << list.error().message;
        ASSERT_EQ(list->statistics.submittedGlyphCount, Text.size());
        ASSERT_TRUE(packet.beginFrame(i));
        ASSERT_TRUE(scene->beginFrame());
        ASSERT_TRUE(scene->writer().setClearColor({0, 0, 0, 1}));
        auto world = scene->commit();
        ASSERT_TRUE(world);
        Rgba8FrameCapture frame;
        ASSERT_NO_FATAL_FAILURE(probe.capture(packet, list->displayList, *world, frame, atlas));
        if (i == std::size(Cases))
        {
            EXPECT_EQ(frame.rgba8Pixels, firstFrame);
            break;
        }
        if (i == 0) { firstFrame = frame.rgba8Pixels; }
        std::vector<double> reference(Width * Height);
        ASSERT_NO_FATAL_FAILURE(referenceCoverage(face, sample, paint.entries().front().glyphRunOrigin.y, reference));
        ASSERT_NO_FATAL_FAILURE(compareCoverage(frame, reference, sample));
        if (output && *output)
        {
            const usize start = comparison.size();
            comparison.resize(start + Width * Height * 2);
            for (usize p = 0; p < reference.size(); ++p)
            {
                const usize left = start + (p / Width) * (Width * 2) + p % Width;
                comparison[left] = 0x010101U * std::to_integer<u8>(frame.rgba8Pixels[p * 4]);
                comparison[left + Width] = 0x010101U * static_cast<u32>(std::lround(reference[p] * 255));
            }
        }
    }
    RecordProperty("AtlasRevision", std::to_string(revision));
    if (output && *output) { saveComparison(output, comparison); }
}

} // namespace
} // namespace Tina::Render::Bgfx
