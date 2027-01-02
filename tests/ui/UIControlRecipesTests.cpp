#include <gtest/gtest.h>

#include <tina/ui/UIControlRecipes.hpp>

namespace Tina::Tests {
namespace {

TEST(UIControlRecipesTests, BoxFlowCenterMarginAndAspectProfilesSetLayoutContract)
{
    const UI::UIElementDescriptor row = UI::makeHBoxContainerElement();
    EXPECT_EQ(row.layout.containerLayout, UI::UIContainerLayout::Flex);
    EXPECT_EQ(row.layout.flexContainer.direction, UI::UIFlexDirection::Row);

    const UI::UIElementDescriptor flow = UI::makeVFlowContainerElement();
    EXPECT_EQ(flow.layout.flexContainer.direction, UI::UIFlexDirection::Column);
    EXPECT_EQ(flow.layout.flexContainer.wrap, UI::UIFlexWrap::Wrap);

    const UI::UIElementDescriptor centered = UI::makeCenterContainerElement();
    EXPECT_EQ(centered.layout.flexContainer.justifyContent, UI::UIJustifyContent::Center);
    EXPECT_EQ(centered.layout.flexContainer.alignItems, UI::UIAxisAlignment::Center);

    const UI::UIElementDescriptor margin = UI::makeMarginContainerElement(
        UI::UIEdgeSpacing::All(12.0F));
    EXPECT_EQ(margin.layout.padding, UI::UIEdgeSpacing::All(12.0F));

    const UI::UIElementDescriptor aspect = UI::makeAspectRatioContainerElement(16.0F / 9.0F);
    ASSERT_TRUE(aspect.layout.aspectRatio.has_value());
    EXPECT_FLOAT_EQ(*aspect.layout.aspectRatio, 16.0F / 9.0F);
}

TEST(UIControlRecipesTests, SliderProfilesHaveUsableAxisSizesAndOrientation)
{
    const UI::UIElementDescriptor horizontal = UI::makeHSliderElement();
    ASSERT_TRUE(horizontal.sliderOrientation.has_value());
    EXPECT_EQ(*horizontal.sliderOrientation, UI::UISliderOrientation::Horizontal);
    EXPECT_EQ(horizontal.layout.size.width, UI::UILayoutLength::Px(160.0F));
    EXPECT_EQ(horizontal.layout.size.height, UI::UILayoutLength::Px(20.0F));

    const UI::UIElementDescriptor vertical = UI::makeVSliderElement();
    ASSERT_TRUE(vertical.sliderOrientation.has_value());
    EXPECT_EQ(*vertical.sliderOrientation, UI::UISliderOrientation::Vertical);
    EXPECT_EQ(vertical.layout.size.width, UI::UILayoutLength::Px(20.0F));
    EXPECT_EQ(vertical.layout.size.height, UI::UILayoutLength::Px(160.0F));

    UI::UILayoutStyle custom{};
    custom.size = {.width = UI::UILayoutLength::Px(28.0F),
                   .height = UI::UILayoutLength::Px(240.0F)};
    const UI::UIElementDescriptor customized = UI::makeVSliderElement(custom);
    EXPECT_EQ(customized.layout.size, custom.size);
}

TEST(UIControlRecipesTests, VerticalProgressProfileSelectsVerticalFillAndPortraitSize)
{
    const UI::UIElementDescriptor progress = UI::makeVProgressBarElement();
    ASSERT_TRUE(progress.progressBarOrientation.has_value());
    EXPECT_EQ(*progress.progressBarOrientation,
              UI::UIProgressBarOrientation::Vertical);
    EXPECT_EQ(progress.layout.size.width, UI::UILayoutLength::Px(20.0F));
    EXPECT_EQ(progress.layout.size.height, UI::UILayoutLength::Px(160.0F));
}

TEST(UIControlRecipesTests, TextAndToggleProfilesPreserveExistingBehaviorContracts)
{
    const UI::UIElementDescriptor line = UI::makeLineEditElement("name");
    EXPECT_EQ(line.behaviors, UI::UIElementBehavior::Focusable | UI::UIElementBehavior::TextInput);

    const UI::UIElementDescriptor multiline =
        UI::makeMultilineTextEditElement("body");
    EXPECT_TRUE(multiline.textEditMultiline.enabled);
    EXPECT_EQ(multiline.textEditMultiline.maximumVisualLines, 8U);

    const UI::UIElementDescriptor check =
        UI::makeCheckButtonElement("Enable feature");
    EXPECT_EQ(check.semantics.role, UI::UISemanticsRole::Switch);
    ASSERT_TRUE(check.semantics.name.has_value());
    EXPECT_EQ(*check.semantics.name, "Enable feature");

    const UI::UIElementDescriptor option = UI::makeOptionButtonElement("Quality");
    EXPECT_EQ(option.semantics.role, UI::UISemanticsRole::ComboBox);
}

TEST(UIControlRecipesTests, DecorativeImageAndTextureButtonRecipesSeparateSemantics)
{
    const UI::UIImageContent image{};
    const UI::UIElementDescriptor texture = UI::makeTextureRectElement(image);
    EXPECT_EQ(texture.semantics.mode, UI::UISemanticsMode::Exclude);

    const UI::UIElementDescriptor button =
        UI::makeTextureButtonElement(image, "Open map");
    EXPECT_FALSE(button.text.has_value());
    EXPECT_TRUE(button.image.has_value());
    ASSERT_TRUE(button.semantics.name.has_value());
    EXPECT_EQ(*button.semantics.name, "Open map");
    EXPECT_FALSE(button.semantics.useContentAsName);
    EXPECT_TRUE(UI::hasBehavior(button.behaviors, UI::UIElementBehavior::Activate));
}

} // namespace
} // namespace Tina::Tests
