#include "EditorSourceImportService.hpp"
#include "EditorSourceWatch.hpp"
#include <tina/asset/CatalogCook.hpp>
#include <tina/asset/SourceImportCapture.hpp>
#include <tina/asset_format/TilesetPayload.hpp>
#include <tina/core/base/Types.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory_resource>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace Detail = Tina::EditorApp::Detail;

namespace {

[[nodiscard]] std::string pathToUtf8(const std::filesystem::path& path)
{
    const std::u8string encoded = path.u8string();
    return {reinterpret_cast<const char*>(encoded.data()), encoded.size()};
}

void pollUntilSettled(Detail::EditorSourceImportService& service)
{
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds{5};
    while (std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(service.poll());
        if (service.state() != Detail::EditorSourceImportServiceState::Running) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    FAIL() << "source import worker did not settle";
}

std::optional<Detail::EditorSourceChanges> nextScan(
    Detail::EditorSourceWatch& watch, const std::string& root, const std::string& state, bool enabled)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (std::chrono::steady_clock::now() < deadline) {
        auto result = watch.poll(root, state, enabled);
        if (!result) { ADD_FAILURE() << result.error().message; return {}; }
        if (*result) return std::move(*result);
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return {};
}

void writePngFixture(const std::filesystem::path& path)
{
    constexpr std::array<Tina::Core::u8, 120> bytes{
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00,
        0x01, 0x73, 0x52, 0x47, 0x42, 0x00, 0xae, 0xce, 0x1c, 0xe9, 0x00, 0x00,
        0x00, 0x04, 0x67, 0x41, 0x4d, 0x41, 0x00, 0x00, 0xb1, 0x8f, 0x0b, 0xfc,
        0x61, 0x05, 0x00, 0x00, 0x00, 0x09, 0x70, 0x48, 0x59, 0x73, 0x00, 0x00,
        0x0e, 0xc3, 0x00, 0x00, 0x0e, 0xc3, 0x01, 0xc7, 0x6f, 0xa8, 0x64, 0x00,
        0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x18, 0x57, 0x63, 0xf8, 0xff,
        0xff, 0xff, 0x7f, 0x00, 0x09, 0xfb, 0x03, 0xfd, 0x05, 0x43, 0x45, 0xca,
        0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
    };
    std::ofstream output{path, std::ios::binary | std::ios::trunc};
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    ASSERT_TRUE(output.good());
}

void writeModelFixture(const std::filesystem::path& path, bool binary)
{
    const std::array<float, 24> vertices{
        0, 0, 0, 1, 0, 0, 0, 1, 0,
        0, 0, 1, 0, 0, 1, 0, 0, 1,
        0, 0, 1, 0, 0, 1,
    };
    const std::array<Tina::u16, 3> indices{0, 1, 2};
    std::array<char, 104> geometry{};
    std::memcpy(geometry.data(), vertices.data(), sizeof(vertices));
    std::memcpy(geometry.data() + 96, indices.data(), sizeof(indices));
    std::string json = R"({
        "asset":{"version":"2.0"},
        "scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}],
        "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
        "textures":[{"source":0}],
        "images":[{"uri":"nested/albedo.png"},{"uri":"nested/unused.png"}],
        "accessors":[
            {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","max":[1,1,0],"min":[0,0,0]},
            {"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},
            {"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"},
            {"bufferView":3,"componentType":5123,"count":3,"type":"SCALAR"}
        ],
        "bufferViews":[
            {"buffer":0,"byteOffset":0,"byteLength":36},
            {"buffer":0,"byteOffset":36,"byteLength":36},
            {"buffer":0,"byteOffset":72,"byteLength":24},
            {"buffer":0,"byteOffset":96,"byteLength":6}
        ],
        "buffers":[{"byteLength":104)";
    std::ofstream model{path, std::ios::binary};
    if (binary) {
        json += "}]}";
        while (json.size() % 4 != 0) json += ' ';
        auto writeU32 = [&](Tina::u32 value) {
            for (unsigned shift = 0; shift < 32; shift += 8) model.put(static_cast<char>(value >> shift));
        };
        model.write("glTF", 4);
        writeU32(2);
        writeU32(static_cast<Tina::u32>(28 + json.size() + geometry.size()));
        writeU32(static_cast<Tina::u32>(json.size()));
        model.write("JSON", 4);
        model << json;
        writeU32(static_cast<Tina::u32>(geometry.size()));
        model.write("BIN\0", 4);
        model.write(geometry.data(), geometry.size());
    } else {
        model << json << R"(,"uri":"nested/mesh%20data.bin"}]})";
        std::ofstream buffer{path.parent_path() / "nested/mesh data.bin", std::ios::binary};
        buffer.write(geometry.data(), geometry.size());
        ASSERT_TRUE(buffer.good());
    }
    ASSERT_TRUE(model.good());
}

class EditorSourceImportServiceTests : public testing::Test {
protected:
    void SetUp() override
    {
        static std::atomic_uint64_t nextId{0};
        root_ = std::filesystem::temp_directory_path() /
                ("tina-editor-source-service-" +
                 std::to_string(nextId.fetch_add(1, std::memory_order_relaxed)));
        sourceRoot_ = root_ / "Source";
        externalRoot_ = root_ / "External";
        ASSERT_TRUE(std::filesystem::create_directories(sourceRoot_));
        ASSERT_TRUE(std::filesystem::create_directories(externalRoot_));
        ASSERT_TRUE(std::filesystem::create_directories(root_ / "stage"));
        recipePath_ = sourceRoot_ / "game.recipe";
        std::ofstream recipe{recipePath_, std::ios::binary | std::ios::trunc};
        recipe << "fixture";
        ASSERT_TRUE(recipe.good());
    }

    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }

    [[nodiscard]] Detail::EditorSourceImportRequest makeRequest() const
    {
        return {
            .sourceRootUtf8 = pathToUtf8(sourceRoot_),
            .baselineCatalogRootUtf8 = pathToUtf8(root_ / "Catalog"),
            .baselineStatePathUtf8 = pathToUtf8(root_ / "baseline.tmeta"),
            .freshStageRootUtf8 = pathToUtf8(root_ / "stage" / "Catalog"),
            .freshStageStatePathUtf8 = pathToUtf8(root_ / "stage" / "import-state.tmeta"),
            .targetPlatform = Tina::AssetFormat::TargetPlatform::WindowsX64,
            .units = {{
                .kind = Detail::EditorSourceImportUnitKind::CatalogRecipe,
                .sourcePathUtf8 = pathToUtf8(recipePath_),
            }},
        };
    }

    std::filesystem::path root_{};
    std::filesystem::path sourceRoot_{};
    std::filesystem::path externalRoot_{};
    std::filesystem::path recipePath_{};
};

class EditorExternalModelImportTests : public EditorSourceImportServiceTests,
                                       public testing::WithParamInterface<bool> {};

} // namespace

TEST_F(EditorSourceImportServiceTests, WatchDiscoversOnlyStableSupportedLocalFilesAndCanRescanWhenPaused)
{
    Detail::EditorSourceWatch watch;
    auto request = makeRequest();
    std::filesystem::create_directory(sourceRoot_ / ".private");
    writePngFixture(sourceRoot_ / ".private" / "internal.png");
    writePngFixture(sourceRoot_ / "icon.PNG");
    std::ofstream{sourceRoot_ / "notes.txt"} << "not an asset";
    auto next = [&](bool enabled) {
        return nextScan(watch, request.sourceRootUtf8, request.baselineStatePathUtf8, enabled);
    };
    watch.rescan();
    auto files = next(false);
    ASSERT_TRUE(files);
    ASSERT_TRUE(files->manual);
    EXPECT_EQ(files->added.size(), 2U);
    EXPECT_NE(std::ranges::find(files->added, pathToUtf8(sourceRoot_ / "icon.PNG")), files->added.end());
    // No committed state yet. Repairing just one file must retry both inputs.
    std::ofstream{recipePath_, std::ios::app} << " repaired";
    files = next(true);
    ASSERT_TRUE(files);
    EXPECT_FALSE(files->manual);
    EXPECT_EQ(files->added.size(), 2U);
    std::filesystem::remove(recipePath_);
    std::filesystem::remove(sourceRoot_ / "icon.PNG");
    watch.rescan();
    files = next(false);
    ASSERT_TRUE(files);
    EXPECT_TRUE(files->recheck);
    EXPECT_TRUE(files->added.empty());
    watch.reset();
}

TEST_F(EditorSourceImportServiceTests, WatchKeepsUnregisteredPngAcrossAnImportCommit)
{
    ASSERT_TRUE(std::filesystem::remove(recipePath_));
    const auto selected = sourceRoot_ / "selected.png";
    const auto other = sourceRoot_ / "other.png";
    writePngFixture(selected);
    writePngFixture(other);
    auto request = makeRequest();
    request.units.clear();
    request.selectedPathsUtf8 = {pathToUtf8(selected)};
    Detail::EditorSourceImportService service{Detail::makeEditorSourceImportPipelineWorker()};
    ASSERT_TRUE(service.start(request));
    pollUntilSettled(service);
    ASSERT_NE(service.readyStage(), nullptr);
    ASSERT_TRUE(service.readyStage()->stageCreated);

    // Queue the confirming scan under the old metadata, then publish the new
    // stage before collecting the result. Both files predate the new metadata.
    Detail::EditorSourceWatch watch;
    auto queue = [&] { return watch.poll(request.sourceRootUtf8, request.baselineStatePathUtf8, true); };
    auto first = queue();
    ASSERT_TRUE(first && !*first);
    std::this_thread::sleep_for(std::chrono::milliseconds{1100});
    auto second = queue();
    ASSERT_TRUE(second && !*second);
    auto units = service.commitReady();
    ASSERT_TRUE(units);
    auto files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, true);
    ASSERT_TRUE(files);
    EXPECT_FALSE(files->manual);
    EXPECT_TRUE(files->missing.empty());
    ASSERT_EQ(files->added, std::vector<std::string>{pathToUtf8(other)});

    request.units = std::move(*units);
    request.selectedPathsUtf8 = std::move(files->added);
    request.baselineCatalogRootUtf8 = request.freshStageRootUtf8;
    request.baselineStatePathUtf8 = request.freshStageStatePathUtf8;
    ASSERT_TRUE(std::filesystem::create_directory(root_ / "second"));
    request.freshStageRootUtf8 = pathToUtf8(root_ / "second" / "Catalog");
    request.freshStageStatePathUtf8 = pathToUtf8(root_ / "second" / "import-state.tmeta");
    ASSERT_TRUE(service.start(request));
    pollUntilSettled(service);
    ASSERT_NE(service.readyStage(), nullptr) << (service.failure() ? service.failure()->message : "no result");
    EXPECT_EQ(service.readyStage()->statistics.unitsRecooked, 1U);
    EXPECT_EQ(service.readyStage()->unitOutputs.size(), 2U);
    ASSERT_TRUE(service.commitReady());

    // Keep the same file ID, size and timestamp when restoring the missing input.
    std::filesystem::rename(selected, externalRoot_ / "held.png");
    watch.rescan();
    files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, false);
    ASSERT_TRUE(files);
    EXPECT_EQ(files->missing, "selected.png");
    std::filesystem::rename(externalRoot_ / "held.png", selected);
    files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, true);
    ASSERT_TRUE(files);
    EXPECT_TRUE(files->missing.empty());
    EXPECT_TRUE(files->recheck);
    EXPECT_TRUE(files->added.empty());
}

TEST_F(EditorSourceImportServiceTests, WatchRetriesManualScanAfterSupersededMetadataError)
{
    const auto request = makeRequest();
    std::ofstream{root_ / "obsolete.tmeta", std::ios::binary} << "invalid metadata";
    Detail::EditorSourceWatch watch;
    watch.rescan();
    auto queued = watch.poll(request.sourceRootUtf8, pathToUtf8(root_ / "obsolete.tmeta"), false);
    ASSERT_TRUE(queued && !*queued);
    auto files = nextScan(watch, request.sourceRootUtf8, request.baselineStatePathUtf8, false);
    ASSERT_TRUE(files);
    EXPECT_TRUE(files->manual);
    EXPECT_EQ(files->added, std::vector<std::string>{pathToUtf8(recipePath_)});
}

TEST_F(EditorSourceImportServiceTests, OrdinaryAudioSelectionChoosesStorageOnlyForNewFiles)
{
    using Storage = Tina::AssetFormat::AudioClipStorage;
    auto writeWave = [&](const char* name, Tina::u32 frames) {
        auto path = sourceRoot_ / name;
        std::ofstream wave{path, std::ios::binary};
        auto number = [&](Tina::u32 value, int bytes = 4) {
            for (int i = 0; i < bytes; ++i) wave.put(static_cast<char>((value >> (8 * i)) & 255U));
        };
        wave << "RIFF"; number(36U + frames * 4U); wave << "WAVEfmt "; number(16);
        number(1, 2); number(2, 2); number(48000); number(192000); number(4, 2); number(16, 2);
        wave << "data"; number(frames * 4U);
        wave.seekp(static_cast<std::streamoff>(43U + frames * 4U));
        wave.put(char{});
        return pathToUtf8(path);
    };
    const auto original = writeWave("existing.wav", 128);
    auto request = makeRequest();
    request.units = {{.kind = Detail::EditorSourceImportUnitKind::Audio,
                      .sourcePathUtf8 = original, .audioStorage = Storage::EncodedStream}};
    request.selectedPathsUtf8 = {original, writeWave("short.wav", 128), writeWave("long.wav", 2100000)};
    Detail::EditorSourceImportService service{
        [](const Detail::EditorSourceImportRequest& selected, std::stop_token stop) {
            EXPECT_EQ(selected.units.size(), 3U);
            if (selected.units.size() == 3U) {
                EXPECT_EQ(selected.units[0].audioStorage, Storage::EncodedStream);
                EXPECT_EQ(selected.units[1].audioStorage, Storage::MemoryPcm);
                EXPECT_EQ(selected.units[2].audioStorage, Storage::EncodedStream);
            }
            return Detail::makeEditorSourceImportPipelineWorker()(selected, stop);
        }};
    ASSERT_TRUE(service.start(std::move(request)));
    pollUntilSettled(service);
    ASSERT_EQ(service.state(), Detail::EditorSourceImportServiceState::Ready)
        << (service.failure() ? service.failure()->message : "worker did not run");
    ASSERT_NE(service.readyStage(), nullptr);
    EXPECT_EQ(service.readyStage()->statistics.unitsRecooked, 3U);
    EXPECT_TRUE(service.commitReady());
}

TEST_F(EditorSourceImportServiceTests, ReadyStagePersistsUntilCommitted)
{
    Detail::EditorSourceImportService service{
        [](const Detail::EditorSourceImportRequest& request, std::stop_token) {
            EXPECT_EQ(request.units.size(), 1U);
            return Tina::Core::Result<Detail::EditorSourceImportWorkResult>{
                Detail::EditorSourceImportWorkResult{
                    .statistics = {
                        .mode = Detail::EditorSourceImportMode::FullRecook,
                        .unitsTotal = 1,
                        .unitsRecooked = 1,
                        .objectsCooked = 2,
                    },
                    .stageCreated = true,
                    .unitOutputs = {{
                        .unitId = *Tina::AssetFormat::SourceImportUnitId::parseCanonical(
                            "01000000000000000000000000000001"),
                        .sourceUtf8Path = request.units.front().sourcePathUtf8,
                    }},
                }};
        }};

    ASSERT_TRUE(service.start(makeRequest()));
    pollUntilSettled(service);
    ASSERT_EQ(service.state(), Detail::EditorSourceImportServiceState::Ready);
    ASSERT_NE(service.readyStage(), nullptr);
    EXPECT_EQ(service.readyStage()->statistics.objectsCooked, 2U);
    ASSERT_TRUE(service.poll());
    EXPECT_NE(service.readyStage(), nullptr);
    ASSERT_TRUE(service.commitReady());
    EXPECT_EQ(service.state(), Detail::EditorSourceImportServiceState::Idle);
}

TEST_F(EditorSourceImportServiceTests, WorkerFailureIsOwnedUntilDismissed)
{
    Detail::EditorSourceImportService service{
        [](const Detail::EditorSourceImportRequest&, std::stop_token)
            -> Tina::Core::Result<Detail::EditorSourceImportWorkResult> {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                       "fixture cook failed");
        }};

    ASSERT_TRUE(service.start(makeRequest()));
    pollUntilSettled(service);
    ASSERT_EQ(service.state(), Detail::EditorSourceImportServiceState::Failed);
    ASSERT_NE(service.failure(), nullptr);
    EXPECT_EQ(service.failure()->message, "fixture cook failed");
    ASSERT_TRUE(service.dismissFailure());
    EXPECT_EQ(service.state(), Detail::EditorSourceImportServiceState::Idle);
}

TEST_F(EditorSourceImportServiceTests, SelectedSourceReplacedAfterCookRejectsBatchAndKeepsUserFiles)
{
    const auto selected = sourceRoot_ / "local.png";
    const auto replacement = externalRoot_ / "replacement.png";
    const auto external = externalRoot_ / "external.png";
    const auto held = externalRoot_ / "held.png";
    writePngFixture(selected);
    writePngFixture(replacement);
    writePngFixture(external);
    std::filesystem::last_write_time(replacement, std::filesystem::last_write_time(selected));
    Detail::EditorSourceImportService service{
        [&](const Detail::EditorSourceImportRequest& request, std::stop_token stop) {
            auto result = Detail::makeEditorSourceImportPipelineWorker()(request, stop);
            if (result) {
                // Keep both files alive so even an identical size and timestamp
                // cannot mask the replacement behind a recycled file ID.
                std::filesystem::rename(selected, held);
                std::filesystem::rename(replacement, selected);
            }
            return result;
        }};
    auto request = makeRequest();
    request.units.clear();
    request.selectedPathsUtf8 = {pathToUtf8(selected), pathToUtf8(external)};
    ASSERT_TRUE(service.start(std::move(request)));
    pollUntilSettled(service);
    ASSERT_TRUE(std::filesystem::is_regular_file(held));
    ASSERT_TRUE(std::filesystem::is_regular_file(selected));
    EXPECT_EQ(std::filesystem::file_size(selected), std::filesystem::file_size(held));
    EXPECT_EQ(std::filesystem::last_write_time(selected), std::filesystem::last_write_time(held));
    ASSERT_EQ(service.state(), Detail::EditorSourceImportServiceState::Failed);
    ASSERT_NE(service.failure(), nullptr);
    EXPECT_EQ(service.failure()->code, Tina::Core::CoreErrorCode::Io);
    EXPECT_EQ(service.readyStage(), nullptr);
    EXPECT_TRUE(std::filesystem::is_regular_file(external));
    EXPECT_FALSE(std::filesystem::exists(sourceRoot_ / "Imported"));
}

TEST_F(EditorSourceImportServiceTests, SelectedSourceMissingWhileCleanReuseWaitsForCommit)
{
    const auto selected = sourceRoot_ / "local.png";
    writePngFixture(selected);
    auto request = makeRequest();
    request.units.clear();
    request.selectedPathsUtf8 = {pathToUtf8(selected)};
    Detail::EditorSourceImportService service{Detail::makeEditorSourceImportPipelineWorker()};
    ASSERT_TRUE(service.start(request));
    pollUntilSettled(service);
    auto units = service.commitReady();
    ASSERT_TRUE(units);
    request.units = std::move(*units);
    request.baselineCatalogRootUtf8 = request.freshStageRootUtf8;
    request.baselineStatePathUtf8 = request.freshStageStatePathUtf8;
    ASSERT_TRUE(std::filesystem::create_directory(root_ / "next"));
    request.freshStageRootUtf8 = pathToUtf8(root_ / "next" / "Catalog");
    request.freshStageStatePathUtf8 = pathToUtf8(root_ / "next" / "import-state.tmeta");
    ASSERT_TRUE(service.start(request));
    pollUntilSettled(service);
    const auto* ready = service.readyStage();
    ASSERT_NE(ready, nullptr) << (service.failure() ? service.failure()->message : "no result");
    ASSERT_EQ(ready->statistics.mode, Detail::EditorSourceImportMode::CleanReuse);
    ASSERT_TRUE(ready->ingress);
    ASSERT_TRUE(std::filesystem::remove(selected));
    Tina::Core::usize cursor = 0;
    auto checked = ready->ingress->recheckFiles(cursor);
    ASSERT_FALSE(checked);
    EXPECT_EQ(checked.error().code, Tina::Core::CoreErrorCode::Io);
    ASSERT_TRUE(service.discardReady());
    EXPECT_TRUE(std::filesystem::is_regular_file(root_ / "stage" / "import-state.tmeta"));
}

TEST_F(EditorSourceImportServiceTests, ReimportKeepsLocalTilesetButRejectsReshapingItsAtlas)
{
    namespace Asset = Tina::Asset;
    namespace Format = Tina::AssetFormat;
    const auto writeAtlas = [&](std::string_view pixels) {
        std::ofstream recipe{recipePath_, std::ios::binary | std::ios::trunc};
        recipe << "platform WindowsX64\ntexture2d 11111111111111111111111111111111 " << pixels << '\n';
        ASSERT_TRUE(recipe.good());
    };
    auto request = makeRequest();
    auto worker = Detail::makeEditorSourceImportPipelineWorker();
    writeAtlas("2 1 ff0000ff 00ff00ff");
    auto source = worker(request, {});
    ASSERT_TRUE(source) << source.error().message;
    ASSERT_EQ(source->catalog.entryCount(), 1U);
    const auto texture = source->catalog.entry(0)->assetId;

    // Publish an editor-only grid next to the source-only import state.
    Tina::Core::AssetId::Bytes bytes{};
    bytes[0] = std::byte{0x42};
    const auto grid = *Tina::Core::AssetId::fromBytes(bytes);
    const std::array tiles{Format::TilesetTileDesc{.localId = 1}};
    auto payload = Format::writeTilesetPayloadBytes({
        .tilePixelWidth = 2, .tilePixelHeight = 1, .tiles = tiles, .textureId = texture});
    ASSERT_TRUE(payload);
    Asset::CatalogCookRequest edits{.targetPlatform = request.targetPlatform};
    edits.assets.push_back({.assetKind = Format::AssetKind::Tileset, .assetId = grid,
        .assetTypeVersion = Format::TilesetWire::SchemaVersion, .payload = std::move(*payload),
        .dependencies = {{.assetId = texture, .expectedKind = Format::AssetKind::Texture2D,
                          .flags = Format::DependencyFlags::Required}}});
    request.previousAuthoringRootUtf8 = pathToUtf8(root_ / "edited");
    auto edited = Asset::cookAndStageIncrementalCatalogPackage(
        request.previousAuthoringRootUtf8, request.freshStageRootUtf8, source->catalog,
        std::array{texture}, edits, Detail::makeEditorSourceImportStageConfig(*std::pmr::new_delete_resource()));
    ASSERT_TRUE(edited) << edited.error().message;
    ASSERT_TRUE(edited->find(grid));
    const auto editedGrid = edited->entry(*edited->find(grid));

    const auto advance = [&](const std::filesystem::path& stage) {
        ASSERT_TRUE(std::filesystem::create_directory(stage));
        request.baselineCatalogRootUtf8 = request.freshStageRootUtf8;
        request.baselineStatePathUtf8 = request.freshStageStatePathUtf8;
        request.freshStageRootUtf8 = pathToUtf8(stage / "Catalog");
        request.freshStageStatePathUtf8 = pathToUtf8(stage / "import-state.tmeta");
        request.freshAuthoringRootUtf8 = pathToUtf8(stage / "edited");
    };
    advance(root_ / "next");
    writeAtlas("2 1 0000ffff ffffffff");
    auto updated = worker(request, {});
    ASSERT_TRUE(updated) << updated.error().message;
    EXPECT_EQ(updated->statistics.authoredObjectsPreserved, 1U);
    ASSERT_TRUE(updated->catalog.find(grid));
    const auto index = *updated->catalog.find(grid);
    EXPECT_EQ(updated->catalog.entry(index)->contentHash, editedGrid->contentHash);
    ASSERT_TRUE(updated->catalog.dependency(index, 0));
    EXPECT_EQ(updated->catalog.dependency(index, 0)->assetId, texture);
    ASSERT_TRUE(updated->catalog.find(texture));
    EXPECT_NE(updated->catalog.entry(*updated->catalog.find(texture))->contentHash,
              source->catalog.entry(0)->contentHash);

    // Same pixel count and the same texture id are insufficient for UV stability.
    request.previousAuthoringRootUtf8 = request.freshAuthoringRootUtf8;
    advance(root_ / "resized");
    writeAtlas("1 2 0000ffff ffffffff");
    auto resized = worker(request, {});
    ASSERT_FALSE(resized);
    EXPECT_NE(resized.error().message.find("1x2"), std::string::npos);
    EXPECT_NE(resized.error().message.find("2x1"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(request.freshAuthoringRootUtf8));
}

TEST_F(EditorSourceImportServiceTests, RealPngIngressCooksValidatedReadyCatalog)
{
    const auto selectedPng = externalRoot_ / "selected.png";
    writePngFixture(selectedPng);

    Detail::EditorSourceImportService service{
        Detail::makeEditorSourceImportPipelineWorker()};
    auto request = makeRequest();
    request.units.clear();
    request.selectedPathsUtf8 = {pathToUtf8(selectedPng)};

    ASSERT_TRUE(service.start(std::move(request)));
    pollUntilSettled(service);
    ASSERT_EQ(service.state(), Detail::EditorSourceImportServiceState::Ready)
        << (service.failure() != nullptr ? service.failure()->message : "missing failure");
    const auto* ready = service.readyStage();
    ASSERT_NE(ready, nullptr);
    ASSERT_TRUE(ready->catalog);
    EXPECT_TRUE(ready->stageCreated);
    EXPECT_EQ(ready->selectedPathCount, 1U);
    EXPECT_EQ(ready->addedUnitCount, 1U);
    EXPECT_EQ(ready->copiedFileCount, 1U);
    EXPECT_EQ(ready->intendedUnits.size(), 1U);
    EXPECT_EQ(ready->intendedUnits.front().kind,
              Detail::EditorSourceImportUnitKind::Texture);
    EXPECT_EQ(ready->intendedUnits.front().texture.compression,
              Tina::Asset::TextureImportCompression::Automatic);
    EXPECT_EQ(ready->statistics.unitsTotal, 1U);
    EXPECT_EQ(ready->statistics.unitsRecooked, 1U);
    EXPECT_GT(ready->statistics.objectsCooked, 0U);
    ASSERT_EQ(ready->unitOutputs.size(), 1U);
    EXPECT_EQ(ready->unitOutputs.front().sourceUtf8Path,
              ready->intendedUnits.front().sourcePathUtf8);
    ASSERT_EQ(ready->unitOutputs.front().outputs.size(), 1U);
    EXPECT_EQ(ready->unitOutputs.front().outputs.front().assetKind,
              Tina::AssetFormat::AssetKind::Texture2D);

    auto committedUnits = service.commitReady();
    ASSERT_TRUE(committedUnits);
    EXPECT_EQ(committedUnits->size(), 1U);
    EXPECT_EQ(service.state(), Detail::EditorSourceImportServiceState::Idle);
    EXPECT_TRUE(std::filesystem::is_regular_file(
        sourceRoot_ / "Imported" / "Images" / "selected.png"));
}

TEST_P(EditorExternalModelImportTests, CooksModelAndWatchesDependenciesWithoutDiscoveringThemAsAssets)
{
    ASSERT_TRUE(std::filesystem::remove(recipePath_));
    const bool binary = GetParam();
    const auto name = binary ? "scene.glb" : "scene.gltf";
    const auto selected = externalRoot_ / name;
    ASSERT_TRUE(std::filesystem::create_directory(externalRoot_ / "nested"));
    writeModelFixture(selected, binary);
    writePngFixture(externalRoot_ / "nested/albedo.png");
    writePngFixture(externalRoot_ / "nested/unused.png");

    auto request = makeRequest();
    request.units.clear();
    request.selectedPathsUtf8 = {pathToUtf8(selected)};
    Detail::EditorSourceImportService service{Detail::makeEditorSourceImportPipelineWorker()};
    ASSERT_TRUE(service.start(request));
    pollUntilSettled(service);
    const auto* ready = service.readyStage();
    ASSERT_NE(ready, nullptr) << (service.failure() ? service.failure()->message : "no result");
    EXPECT_TRUE(ready->catalog);
    EXPECT_TRUE(ready->stageCreated);
    EXPECT_EQ(ready->selectedPathCount, 1U);
    EXPECT_EQ(ready->addedUnitCount, 1U);
    EXPECT_EQ(ready->copiedFileCount, 1U);
    ASSERT_EQ(ready->intendedUnits.size(), 1U);
    EXPECT_EQ(ready->intendedUnits.front().kind, Detail::EditorSourceImportUnitKind::Gltf);
    ASSERT_EQ(ready->unitOutputs.size(), 1U);
    EXPECT_TRUE(std::ranges::any_of(ready->unitOutputs.front().outputs, [](const auto& output) {
        return output.assetKind == Tina::AssetFormat::AssetKind::Texture2D;
    }));
    ASSERT_TRUE(service.commitReady());

    const auto modelPackage = sourceRoot_ / "Imported/Models" / name;
    EXPECT_TRUE(std::filesystem::is_regular_file(modelPackage / name));
    EXPECT_EQ(std::filesystem::is_regular_file(modelPackage / "nested/mesh data.bin"), !binary);
    EXPECT_TRUE(std::filesystem::is_regular_file(modelPackage / "nested/unused.png"));
    const auto albedo = modelPackage / "nested/albedo.png";
    ASSERT_TRUE(std::filesystem::is_regular_file(albedo));
    const auto albedoLocator = Tina::Asset::normalizeSourceImportPath(
        {.sourceRootUtf8 = request.sourceRootUtf8}, pathToUtf8(albedo));
    ASSERT_TRUE(albedoLocator);

    Detail::EditorSourceWatch watch;
    watch.rescan();
    auto files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, false);
    ASSERT_TRUE(files);
    EXPECT_TRUE(files->manual);
    EXPECT_TRUE(files->missing.empty());
    EXPECT_TRUE(files->added.empty());
    std::ofstream{albedo, std::ios::binary | std::ios::app}.put(0);
    files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, true);
    ASSERT_TRUE(files);
    EXPECT_FALSE(files->manual);
    EXPECT_TRUE(files->recheck);
    EXPECT_TRUE(files->added.empty());

    // Temporarily move a dependency directory outside Source. Restoring it
    // preserves file identities and stamps, but must still trigger a recheck.
    const auto held = externalRoot_ / "held-dependencies";
    std::filesystem::rename(albedo.parent_path(), held);
    const auto newTexture = sourceRoot_ / "new.png";
    writePngFixture(newTexture);
    watch.rescan();
    files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, false);
    ASSERT_TRUE(files);
    EXPECT_TRUE(files->manual);
    EXPECT_EQ(files->missing, *albedoLocator);
    EXPECT_TRUE(files->added.empty());

    std::filesystem::rename(held, albedo.parent_path());
    files = nextScan(watch, request.sourceRootUtf8, request.freshStageStatePathUtf8, true);
    ASSERT_TRUE(files);
    EXPECT_FALSE(files->manual);
    EXPECT_TRUE(files->missing.empty());
    EXPECT_TRUE(files->recheck);
    EXPECT_EQ(files->added, std::vector<std::string>{pathToUtf8(newTexture)});
}

INSTANTIATE_TEST_SUITE_P(GltfAndGlb, EditorExternalModelImportTests, testing::Bool());
