# UI 控件覆盖对照

Tina 的目标是覆盖 Godot 4.x 常用 Control 家族的实际用途。当前没有完成按同一版本、同一验收标准的逐项等价验证，
因此不报告超过 Godot 的数量或完成百分比。一个 authoring recipe、一个枚举项和一套完整控件能力不能等量计数。
对照参考 [Godot Control 文档](https://docs.godotengine.org/en/4.4/classes/class_control.html)，具体行为以 Tina 当前源码为准。

下表记录静态源码覆盖。已有实现仍需要对应的构建、自动测试和真实交互证据。此次用户要求暂不编译，
独立滚动条增量和新增测试源码均未执行验证。

| Godot 控件家族 | Tina 入口或组件 | 当前边界 |
| --- | --- | --- |
| HBoxContainer / VBoxContainer | HBox/VBox recipes + Flex | 布局方向预设，复用 Flex |
| HFlowContainer / VFlowContainer | HFlow/VFlow recipes | 复用 Flex wrap，未逐项验证 Godot 的布局细节 |
| GridContainer | Grid recipe | 每轴 track 数仍受当前 Grid 限制 |
| CenterContainer | Center recipe | Flex 居中，对多个子项的分配规则需继续完善 |
| MarginContainer / PanelContainer | Margin / Surface recipes | padding 与主题表面 |
| AspectRatioContainer | AspectRatio recipe | 当前约束自身宽高比，缺少针对子项的完整 fit/stretch 策略 |
| ScrollContainer | ScrollView | 已有内容视口、滚动和内嵌滚动条 |
| SplitContainer | SplitView + Splitter | 已有双面板布局、拖动与键盘调节 |
| TabBar / TabContainer | TabView / Tab / TabPanel | 已有选择、焦点和内容面板组合 |
| Button / TextureButton | Button + Image recipe | 共用 Activate，图片按钮需显式可访问名称 |
| CheckBox / CheckButton | Checkbox / Switch | 共用 Toggle，保留不同语义和视觉 |
| OptionButton / PopupMenu | Dropdown / Menu | 已有下拉选择、命令与子菜单 |
| HSlider / VSlider | Slider + orientation | 共享范围行为，竖向最小值在底部 |
| HScrollBar / VScrollBar | ScrollBar config + RangeInput | 本次实现页面比例、翻页、抓取拖动、滚轮与键盘，无按住自动重复 |
| ProgressBar | ProgressBar + orientation | 水平和垂直填充，尚无 TextureProgressBar 完整纹理组合 |
| Label / LineEdit / TextEdit | Label / TextEdit profiles | 已有文本与多行编辑，CodeEdit 代码编辑功能需要独立实现 |
| ColorRect / TextureRect / NinePatchRect | 对应 recipes | 复用 BoxPaint / Image / NineSlice |
| HSeparator / VSeparator | Divider recipes | 复用方向与主题样式 |
| SpinBox | NumberField composition | 已有数值编辑组合，不承诺 Godot 的全部格式与交互细节 |
| ColorPicker / ColorPickerButton | ColorPicker / ColorField | 已有颜色编辑组合，需按具体交互逐项对照 |
| ItemList / Tree | ListView / TreeView / VirtualGridView | 已有虚拟集合，Tina 另有 DataGrid |
| GraphEdit / GraphNode / GraphFrame | ZoomCanvas + graph helpers | 已有画布和连接编辑，缺少完整节点与分组框控件 |
| RichTextLabel | 尚无完整独立控件 | 需要 styled runs、标记解析、链接命中与选择 |
| LinkButton | 尚无独立控件契约 | 需要链接语义、hover/focus 样式与激活事件 |
| FileDialog / AcceptDialog / ConfirmationDialog | Dialog composition | 通用对话框可组合，通用文件选择控件仍需独立产品实现 |
| MenuBar | Menu primitives | 缺少完整菜单栏切换与焦点导航组合 |
| VideoStreamPlayer | 尚无对应控件 | 依赖视频解码、时钟和纹理上传契约 |
| SubViewportContainer | 尚无同等嵌套视口控件 | 需要场景视口、输入坐标转换与生命周期组合 |

后续优先补齐可复用的子项布局策略、链接与富文本、MenuBar，以及 GraphNode/GraphFrame。
每一项都需要明确公开契约、输入和焦点行为、无障碍语义、主题与快照发布，再更新覆盖状态。
