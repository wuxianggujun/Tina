#include <tina/asset/MediaCook.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>

#include <iostream>

int main(int argc, char** argv)
{
    if (argc != 3) return 64;
    Tina::Asset::TextureImportSettings settings{
        .filter = Tina::AssetFormat::Texture2DFilterMode::Anisotropic,
        .wrap = Tina::AssetFormat::Texture2DWrapMode::Repeat,
        .compression = Tina::Asset::TextureImportCompression::Bc1};
    auto cooked = Tina::Asset::cookTextureFileToCatalogSourceResult(
        argv[2], Tina::AssetFormat::TargetPlatform::WindowsX64,
        {.sourceRootUtf8 = argv[1]}, {}, settings);
    if (!cooked) {
        std::cerr << cooked.error().message << '\n';
        return 1;
    }
    if (cooked->request.assets.size() != 1) return 2;
    const auto& texture = cooked->request.assets.front();
    auto view = Tina::AssetFormat::parseTexture2DPayload(texture.payload);
    if (!view || view->pixelFormat != Tina::AssetFormat::Texture2DPixelFormat::Bc1Rgba ||
        view->width != 5 || view->height != 3 || view->levelCount != 3 || texture.payload.size() != 88 ||
        view->sampler.minFilter != settings.filter || view->sampler.wrapU != settings.wrap) return 3;
    std::cout << "BC1 installed consumer passed\n" << std::flush;
    return 0;
}
