#include "EditorSourceImportIngress.hpp"
#include <tina/asset/AssetErrors.hpp>

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace Detail = Tina::EditorApp::Detail;

namespace {

[[nodiscard]] std::string pathToUtf8(const std::filesystem::path& path)
{
    const std::u8string encoded = path.u8string();
    return {reinterpret_cast<const char*>(encoded.data()), encoded.size()};
}

[[nodiscard]] std::string canonicalPathToUtf8(const std::filesystem::path& path)
{
    return pathToUtf8(std::filesystem::weakly_canonical(path));
}

[[nodiscard]] std::string readFile(const std::filesystem::path& path)
{
    std::ifstream input{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

class EditorSourceImportIngressTests : public testing::Test {
protected:
    void SetUp() override
    {
        static std::atomic_uint64_t nextId{0};
        root_ = std::filesystem::temp_directory_path() /
                ("tina-editor-source-ingress-" +
                 std::to_string(nextId.fetch_add(1, std::memory_order_relaxed)));
        sourceRoot_ = root_ / "Project" / "Source";
        externalRoot_ = root_ / "External";
        ASSERT_TRUE(std::filesystem::create_directories(sourceRoot_));
        ASSERT_TRUE(std::filesystem::create_directories(externalRoot_));
    }

    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }

    [[nodiscard]] std::filesystem::path writeFile(
        const std::filesystem::path& root,
        const std::filesystem::path& relativePath,
        std::string_view contents)
    {
        const auto path = root / relativePath;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output{path, std::ios::binary | std::ios::trunc};
        output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        EXPECT_TRUE(output.good());
        return path;
    }

    std::filesystem::path root_{};
    std::filesystem::path sourceRoot_{};
    std::filesystem::path externalRoot_{};
};

TEST_F(EditorSourceImportIngressTests, CopiesExternalImageAndAudioIntoProject)
{
    const auto image = writeFile(externalRoot_, "portrait.PNG", "png fixture");
    const auto audio = writeFile(externalRoot_, "voice.wav", "wav fixture");
    const std::array selectedPaths{pathToUtf8(image), pathToUtf8(audio)};
    const auto projectImage = sourceRoot_ / "Imported" / "Images" / "portrait.PNG";
    const auto projectAudio = sourceRoot_ / "Imported" / "Audio" / "voice.wav";

    {
        auto ingress = Detail::prepareEditorSourceImportIngress(
            pathToUtf8(sourceRoot_), selectedPaths,
            Detail::EditorSourceImportUnitCapacity, {}, {});

        ASSERT_TRUE(ingress) << ingress.error().message;
        EXPECT_EQ(ingress->copiedFileCount(), 2U);
        EXPECT_EQ(ingress->reusedFileCount(), 0U);
        ASSERT_EQ(ingress->projectPathsUtf8().size(), 2U);
        EXPECT_EQ(ingress->projectPathsUtf8()[0], canonicalPathToUtf8(projectImage));
        EXPECT_EQ(ingress->projectPathsUtf8()[1], canonicalPathToUtf8(projectAudio));
        EXPECT_EQ(readFile(projectImage), "png fixture");
        EXPECT_EQ(readFile(projectAudio), "wav fixture");
        ingress->commit();
    }

    EXPECT_TRUE(std::filesystem::is_regular_file(projectImage));
    EXPECT_TRUE(std::filesystem::is_regular_file(projectAudio));
}

TEST_F(EditorSourceImportIngressTests, RollsBackUncommittedFilesAndDirectories)
{
    const auto image = writeFile(externalRoot_, "rollback.png", "rollback fixture");
    const std::array selectedPaths{pathToUtf8(image)};
    const auto importedRoot = sourceRoot_ / "Imported";
    const auto projectImage = importedRoot / "Images" / "rollback.png";

    {
        auto ingress = Detail::prepareEditorSourceImportIngress(
            pathToUtf8(sourceRoot_), selectedPaths,
            Detail::EditorSourceImportUnitCapacity, {}, {});
        ASSERT_TRUE(ingress) << ingress.error().message;
        ASSERT_TRUE(std::filesystem::is_regular_file(projectImage));
    }

    EXPECT_FALSE(std::filesystem::exists(projectImage));
    EXPECT_FALSE(std::filesystem::exists(importedRoot));
}

TEST_F(EditorSourceImportIngressTests, PreflightRejectsInvalidExternalGltfBeforeCopyingAnything)
{
    const auto image = writeFile(externalRoot_, "valid.png", "valid image");
    const auto gltf = writeFile(externalRoot_, "scene.gltf", "{}");
    const std::array selectedPaths{pathToUtf8(image), pathToUtf8(gltf)};

    auto ingress = Detail::prepareEditorSourceImportIngress(
        pathToUtf8(sourceRoot_), selectedPaths,
        Detail::EditorSourceImportUnitCapacity, {}, {});

    ASSERT_FALSE(ingress);
    EXPECT_EQ(ingress.error().code, Tina::Asset::AssetErrorCode::InvalidCatalogConfig);
    EXPECT_FALSE(std::filesystem::exists(sourceRoot_ / "Imported"));
}

TEST_F(EditorSourceImportIngressTests, ModelPackageReuseAndCollisionCompareDependenciesBeforeCopy)
{
    constexpr std::string_view json = R"({
        "asset":{"version":"2.0"},
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],
        "bufferViews":[{"buffer":0,"byteLength":36}],
        "buffers":[{"uri":"nested/mesh%20data.bin","byteLength":36}]
    })";
    const auto model = writeFile(externalRoot_, "scene.gltf", json);
    const auto duplicate = writeFile(externalRoot_ / "another", "scene.gltf", json);
    const auto bytes = std::string(36, 'a');
    const auto otherBytes = std::string(36, 'b');
    (void)writeFile(externalRoot_, "nested/mesh data.bin", bytes);
    (void)writeFile(externalRoot_ / "another", "nested/mesh data.bin", bytes);
    const auto models = sourceRoot_ / "Imported/Models";
    const auto first = models / "scene.gltf";
    const auto second = models / "scene_2.gltf";
    const auto prepare = [&](const auto& selected) {
        return Detail::prepareEditorSourceImportIngress(pathToUtf8(sourceRoot_), selected,
            Detail::EditorSourceImportUnitCapacity, {}, {});
    };
    {
        auto ingress = prepare(std::array{pathToUtf8(model), pathToUtf8(duplicate)});
        ASSERT_TRUE(ingress) << ingress.error().message;
        EXPECT_EQ(ingress->copiedFileCount(), 1U);
        EXPECT_EQ(ingress->reusedFileCount(), 1U);
        ASSERT_EQ(ingress->projectPathsUtf8().size(), 2U);
        EXPECT_EQ(ingress->projectPathsUtf8()[0], canonicalPathToUtf8(first / "scene.gltf"));
        EXPECT_EQ(ingress->projectPathsUtf8()[0], ingress->projectPathsUtf8()[1]);
        EXPECT_EQ(readFile(first / "nested/mesh data.bin"), bytes);
        ingress->commit();
    }
    {
        auto ingress = prepare(std::array{pathToUtf8(model)});
        ASSERT_TRUE(ingress) << ingress.error().message;
        EXPECT_EQ(ingress->copiedFileCount(), 0U);
        EXPECT_EQ(ingress->reusedFileCount(), 1U);
    }
    const auto dependency = writeFile(externalRoot_, "nested/mesh data.bin", otherBytes);
    {
        auto ingress = prepare(std::array{pathToUtf8(model)});
        ASSERT_TRUE(ingress) << ingress.error().message;
        EXPECT_EQ(ingress->copiedFileCount(), 1U);
        EXPECT_EQ(ingress->projectPathsUtf8().front(), canonicalPathToUtf8(second / "scene.gltf"));
        EXPECT_EQ(readFile(second / "nested/mesh data.bin"), otherBytes);
    }
    EXPECT_FALSE(std::filesystem::exists(second));
    EXPECT_EQ(readFile(first / "nested/mesh data.bin"), bytes);
    ASSERT_TRUE(std::filesystem::remove(dependency));
    const auto image = writeFile(externalRoot_, "new.png", "a new image");
    EXPECT_FALSE(prepare(std::array{pathToUtf8(image), pathToUtf8(model)}));
    EXPECT_FALSE(std::filesystem::exists(sourceRoot_ / "Imported/Images"));
    EXPECT_FALSE(std::filesystem::exists(second));
}

TEST_F(EditorSourceImportIngressTests, KeepsProjectGltfAtItsExistingSourcePath)
{
    const auto gltf = writeFile(sourceRoot_, "Models/scene.gltf", "{}");
    const std::array selectedPaths{pathToUtf8(gltf)};

    auto ingress = Detail::prepareEditorSourceImportIngress(
        pathToUtf8(sourceRoot_), selectedPaths,
        Detail::EditorSourceImportUnitCapacity, {}, {});

    ASSERT_TRUE(ingress) << ingress.error().message;
    EXPECT_EQ(ingress->copiedFileCount(), 0U);
    ASSERT_EQ(ingress->projectPathsUtf8().size(), 1U);
    EXPECT_EQ(ingress->projectPathsUtf8().front(), canonicalPathToUtf8(gltf));
    ingress->commit();
}

TEST_F(EditorSourceImportIngressTests, PreservesDifferentExistingFileAndUsesSuffix)
{
    const auto existing = writeFile(
        sourceRoot_, "Imported/Images/icon.png", "existing image");
    const auto external = writeFile(externalRoot_, "icon.png", "replacement image");
    const std::array selectedPaths{pathToUtf8(external)};
    const auto suffixed = sourceRoot_ / "Imported" / "Images" / "icon_2.png";

    auto ingress = Detail::prepareEditorSourceImportIngress(
        pathToUtf8(sourceRoot_), selectedPaths,
        Detail::EditorSourceImportUnitCapacity, {}, {});

    ASSERT_TRUE(ingress) << ingress.error().message;
    EXPECT_EQ(ingress->copiedFileCount(), 1U);
    ASSERT_EQ(ingress->projectPathsUtf8().size(), 1U);
    EXPECT_EQ(ingress->projectPathsUtf8().front(), canonicalPathToUtf8(suffixed));
    EXPECT_EQ(readFile(existing), "existing image");
    EXPECT_EQ(readFile(suffixed), "replacement image");
    ingress->commit();
}

TEST_F(EditorSourceImportIngressTests, ReusesSameNameWithIdenticalContent)
{
    const auto existing = writeFile(
        sourceRoot_, "Imported/Images/shared.jpeg", "shared image");
    const auto external = writeFile(externalRoot_, "shared.jpeg", "shared image");
    const std::array selectedPaths{pathToUtf8(external)};

    auto ingress = Detail::prepareEditorSourceImportIngress(
        pathToUtf8(sourceRoot_), selectedPaths,
        Detail::EditorSourceImportUnitCapacity, {}, {});

    ASSERT_TRUE(ingress) << ingress.error().message;
    EXPECT_EQ(ingress->copiedFileCount(), 0U);
    EXPECT_EQ(ingress->reusedFileCount(), 1U);
    ASSERT_EQ(ingress->projectPathsUtf8().size(), 1U);
    EXPECT_EQ(ingress->projectPathsUtf8().front(), canonicalPathToUtf8(existing));
    ingress->commit();
}

TEST_F(EditorSourceImportIngressTests, SelectedSourceSharesFrameBudgetAndOnlyCopiesRemainAfterInstall)
{
    std::vector<std::string> paths;
    for (int i = 0; i < 63; ++i) {
        paths.push_back(pathToUtf8(writeFile(sourceRoot_, std::to_string(i) + ".png", "local")));
    }
    paths.push_back(pathToUtf8(sourceRoot_ / "." / "0.png"));
    const auto shared = writeFile(sourceRoot_, "Imported/Images/shared.png", "same");
    paths.push_back(pathToUtf8(shared));
    paths.push_back(pathToUtf8(writeFile(externalRoot_, "shared.png", "same")));
    paths.push_back(pathToUtf8(writeFile(externalRoot_, "new.png", "new")));
    {
        auto ingress = Detail::prepareEditorSourceImportIngress(
            pathToUtf8(sourceRoot_), paths, Detail::EditorSourceImportUnitCapacity, {}, {});
        ASSERT_TRUE(ingress) << ingress.error().message;
        EXPECT_EQ(ingress->projectPathsUtf8().size(), paths.size());
        EXPECT_EQ(ingress->copiedFileCount(), 1U);
        EXPECT_EQ(ingress->reusedFileCount(), 1U);
        Tina::Core::usize cursor = 0;
        auto first = ingress->recheckFiles(cursor);
        ASSERT_TRUE(first && !*first);
        EXPECT_EQ(cursor, 64U);
        auto second = ingress->recheckFiles(cursor);
        ASSERT_TRUE(second && *second);
        EXPECT_EQ(cursor, 65U);

        ingress->catalogInstalled();
        (void)writeFile(sourceRoot_, "0.png", "new local edit");
        ASSERT_TRUE(ingress->validateFiles({}));
        cursor = 0;
        auto retry = ingress->recheckFiles(cursor);
        ASSERT_TRUE(retry && *retry);
        EXPECT_EQ(cursor, 2U);
        (void)writeFile(sourceRoot_, "Imported/Images/shared.png", "changed copy");
        EXPECT_FALSE(ingress->validateFiles({}));
    }
    EXPECT_EQ(readFile(sourceRoot_ / "0.png"), "new local edit");
    EXPECT_EQ(readFile(shared), "changed copy");
    EXPECT_FALSE(std::filesystem::exists(sourceRoot_ / "Imported/Images/new.png"));
}

TEST_F(EditorSourceImportIngressTests, CopiesRepeatedPhysicalSelectionOnlyOnce)
{
    const auto external = writeFile(externalRoot_, "repeat.jpg", "repeated image");
    const std::array selectedPaths{pathToUtf8(external), pathToUtf8(external)};

    auto ingress = Detail::prepareEditorSourceImportIngress(
        pathToUtf8(sourceRoot_), selectedPaths,
        Detail::EditorSourceImportUnitCapacity, {}, {});

    ASSERT_TRUE(ingress) << ingress.error().message;
    EXPECT_EQ(ingress->copiedFileCount(), 1U);
    ASSERT_EQ(ingress->projectPathsUtf8().size(), 2U);
    EXPECT_EQ(ingress->projectPathsUtf8()[0], ingress->projectPathsUtf8()[1]);
    ingress->commit();
}

} // namespace
