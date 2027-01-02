# Math

`Tina::Math` 是引擎中**唯一**的向量、四元数、矩阵与几何类型定义点。公共头位于
`include/tina/math`，不暴露 bx、GLM 或任何第三方类型。

值类型与单项几何查询留在公开头。矩阵乘法与批量运算在 `src/math` 编译，内部 OBJECT 模块
`tina_math` 随 `Tina::GameSDK` 归档。游戏包含所需头并链接这个 SDK 即可。计算只借用调用方的数据，
无需创建 owner 或分配工作区。指令集的选择见 [ADR 0072](adr/0072-math-batch-kernels.md)。

## 当前能力

| 头 | 内容 |
| --- | --- |
| `Constants.hpp` | `Pi`/`TwoPi`/`HalfPi`、`DegreesToRadians`、`radians()`/`degrees()`、scale-relative `approximatelyEqual()` |
| `Vec.hpp` | `Vec2`/`Vec3`/`Vec4` 与算子、`dot`/`cross`/`crossZ`、`length`/`lengthSquared`/`distance`、`normalized`、`lerp`、`minimum`/`maximum`/`absolute`、`isFinite` |
| `Quaternion.hpp` | `Quaternion` 与 `operator*`、`conjugate`/`inverse`、`rotate`、`normalized`、`fromAxisAngle`、`slerp`、`isIdentity` |
| `Mat4.hpp` | 列主序 `Mat4`：`identityMat4`/`translationMat4`/`scaleMat4`/`fromQuaternion`/`fromTrs`、`multiply`、`transformPoint`/`transformDirection`/`transformVec4`、`transpose`、`determinant`/`linearDeterminant`、`inverse`，以及 `lookAtRightHanded`/`perspectiveRightHanded`/`orthographicRightHanded` 与 `ClipDepthRange` |
| `Geometry2D.hpp` | `Aabb2`、`Rect`：`contains`/`intersects`/`merge`/`expand`/`intersection`/`clamped`、`rotatedBounds`（保守旋转包围盒）、`toAabb2`/`toRect` |
| `Geometry3D.hpp` | `Aabb3`、`Sphere`、`Plane`、`Ray`、`RayHit`：`corners`/`transformed`/`emptyAabb3`、`signedDistance`/`projectOnto`/`nearestSignedDistance`、`makeRay`、`raycast`（三种形状） |
| `Frustum.hpp` | `Frustum`（6 个内向 `Plane`）：`frustumFromPerspective`、`frustumFromViewProjection`、`intersects(Sphere)`/`intersects(Aabb3)`/`contains`、`sphereIntersectsPerspectiveFrustum` |
| `Batch.hpp` | 批量点、方向与四维向量变换，三维向量插值，矩阵调色板乘法，球与 AABB 剔除，相机空间可见性与深度 |

当前未提供 `OBB`、`Mat3`/`Mat2`、公开双精度类型、`Transform` 复合类型、
曲线/样条、随机数、噪声、凸包与 GJK/SAT 碰撞。这些没有现有消费者，按下面的原则不预先发布。

## 批量运算

`<tina/math/Batch.hpp>` 接受连续的 `std::span`。输入和输出仅在调用期间有效。每个输入与输出的元素数
必须相等，空批次成功。按类型自然对齐即可，末尾无需填充。相同类型的输出可以与任一输入完全重合。
若输出与输入部分重叠、跨类型重叠、长度不符或矩阵不完整，函数在写入前返回 `false`。
成功返回 `true` 表示已经写完全部结果，单个物体的可见性由输出给出。

| 入口 | 数据与约定 |
| --- | --- |
| `transformPoints`、`transformDirections` | 一个列主序矩阵作用于整组 `Vec3`。点计入平移，方向忽略平移，均不做透视除法 |
| `transformVectors` | 完整变换每个 `Vec4` 的四个分量，包含 w |
| `lerpVectors` | 按元素计算 `from + (to - from) * alpha`，调用方决定是否限制 alpha |
| `multiplyMatrices` | 每 16 个连续 float 为一列主序矩阵，按索引计算 `left[i] * right[i]`。与单矩阵 `multiply` 共用内核，按列顺序在 double 中积累，最后窄化一次 |
| `cullSpheres`、`cullBoxes` | 对合法有限的 `Sphere`、`Aabb3` 按 `intersects` 的保守边界判断，依次写入 0 或 1。与平面相切视为可见 |
| `preparePerspectiveCuller`、`cullPerspectiveSpheres` | 调用方须先传入有限的正交单位基、角度制垂直视场、宽高比和有效裁剪参数。预计算后按输入顺序写入 `SphereVisibility{depth, visible}`。无效球体，或投影坐标、深度非有限时标记不可见 |

例如下面的函数原地变换顶点，数组长度不需要是 SIMD 宽度的倍数。

```cpp
#include <tina/math/Batch.hpp>

bool toWorld(const Tina::Math::Mat4& world, std::span<Tina::Math::Vec3> positions)
{
    return Tina::Math::transformPoints(world, positions, positions);
}
```

Render 一次处理最多 32 个包围球并按原顺序压紧可见项。Animation3D 按掩码收集每组最多 16 个关节的
位置与缩放，旋转使用最短路径 `slerp`。骨骼全局矩阵仍按父子顺序生成，随后整组原地乘以逆绑定矩阵，
再用 `Core::Simd::allFinite` 检查结果。分组只限制临时栈空间，处理完一组就继续处理下一组。

## 五条设计约定

### 1. 失败用 `optional`/`bool`，不用 `Result`

`Core::Error` 构造即分配（ADR 0033 C4）。几何查询在剔除循环里每帧执行数千次，而"未命中"是
**正常结果不是失败**。因此命中查询返回 `std::optional<RayHit>`，谓词返回 `bool`，构造类
API（`makeRay`、`normalizedPlane`、投影矩阵）返回 `std::optional<T>`。

`Tina::Math` 因此**不占用 `ErrorDomain`**，也不修改 `Error.hpp`。需要结构化错误的边界（例如
`RenderSceneBuilder`）自己把 `nullopt` 翻成 `Core::Error`。

### 2. 退化输入 fail closed，且返回值可检测

- `normalized(Vec3{})` 与 `normalized(Quaternion{0,0,0,0})` 返回**零值**，不是 identity。
  identity 会把非法旋转静默变成合法旋转；零值可表示、可检测、并向下游传播为无效。
- `Mat4` 的 `inverse()` 对奇异、非有限矩阵或逆元素超出 float 可表示范围返回 `nullopt`。
  中间结果使用 double，并在窄化前检查 ±`numeric_limits<float>::max()`；不返回充满 inf/NaN 的矩阵，
  也不靠任意大 epsilon 拒绝所有小尺度。极小尺度、逆平移溢出与正常 round trip 回归见
  [内存策略](memory-policy.md)。
- `lookAtRightHanded` 对退化基返回 `nullopt`，不回落到某个默认朝向：shadow cascade 悄悄
  对准错误方向比构建失败难查得多。
- `normalized` 的平方长度在 `double` 中累加，因此 float 平方下溢到零的向量仍可归一化。

### 3. 列主序 + 右手系，只有一套

`Mat4` 采用**列主序**：`element(row, column)` 位于 `columns[column * 4 + row]`，平移在
索引 12..14。这不是偏好 —— `RenderMesh3DItem::columnMajorWorldTransform` 已经是列主序并原样
交给 `bgfx::setTransform`，第二套约定意味着每个边界一次转置，以及一类只表现为镜像几何的缺陷。

投影全部右手系，与后端既有的 `bx::Handedness::Right` 一致。

**clip 深度范围是设备属性而非偏好**：OpenGL 系用 `[-1,1]`，D3D/Metal/Vulkan 用 `[0,1]`。
后端已从 device capabilities 读取该值并贯穿其 shadow math，因此 `Mat4` 的投影构造函数把它作为
`ClipDepthRange` 参数**显式接收**，而不是硬编码一个然后在一半平台上静默算错深度。

### 4. `Frustum` 平面法线内向

内向法线让剔除退化为一次符号检查，无需逐平面取反。`intersects` 是**保守**的：跨两个平面的
角落球体可能报告为可见却实际不相交。这是标准取舍 —— 精确测试的代价远高于偶尔多画一个物体。

`sphereIntersectsPerspectiveFrustum` 与 `intersects(Frustum, Sphere)` 代数等价，但**独立存在**
且**接收角度制**：它在 `double` 中累加（平面形式已舍入到 float）、不做逐项归一化，且
`RenderPerspectiveCamera` 存的就是度数 —— 在调用点转弧度会让角度先经过一次 float 舍入，足以
翻转恰好落在视锥边界上的球体，也足以改变已发布的剔除计数。

### 5. `Aabb2`/`Aabb3` 存对角，`Rect` 存位置+尺寸

两者大小相同、含义不同，因此转换必须**显式**（`toAabb2`/`toRect`）：隐式转换正是宽度被读成
x 坐标的来源。空盒（某轴 lower == upper）是**合法**的 —— 它是 merge 的单位元，也是完全裁掉
一个盒子后的正确结果。`emptyAabb3()` 返回反转盒作为累加单位元；用默认构造的盒子累加会错误地
把原点包含进去。

`rotatedBounds` 是**保守**而非精确的：结果包含旋转后的盒子但通常比其真实包围盒大。这正是
broadphase 与栅格化需要的保证 —— 漏掉一个 cell 是正确性缺陷，多覆盖一个不是。

## 与既有类型的关系

| 类型 | 状态 |
| --- | --- |
| `Scene::Vec3` / `Scene::Vec2` / `Scene::Quaternion` | **已删除**。`Scene::LocalTransform`/`WorldTransform` 现在持有 `Math::Vec3`/`Math::Quaternion` |
| `Physics2D::PhysicsVec2` | **已删除**，改用 `Math::Vec2`。`PhysicsAabb2D`/`PhysicsRayCast2D` 保留原名 —— 其 `Meters` 后缀字段承载 Box2D 单位契约，是物理语义而非纯几何 |
| `src/render/RenderScene.cpp` 的私有 `Vector3`/`Quaternion` | **已删除** |
| `src/scene/ExtractRenderScene.cpp` 的 `WorldBoundingSphere` 与球-视锥剔除 | **已删除**，改用 `Math::Sphere` 与 `Math::sphereIntersectsPerspectiveFrustum` |
| `src/scene/Animator3D.cpp` 的 4x4 乘法与 `shortestPathSlerp` | **已删除**，改用 `Math::multiply` 与 `Math::slerp` |
| `UI::UILogicalRect` | **保留**。它有自己的 logical-pixel 语义与 469 处引用（2026-09-01 复算口径：`grep -rn UILogicalRect src include tests samples editor`，按匹配行计数，不含 `tools/`；`tools/` 另有 1 处）；`Math::Rect` 只用于世界/屏幕矩形 |
| `Scene::CameraFollowPoint2D` | **保留**。是 2D 相机跟随的独立语义类型 |
| `bx::Vec3` / `bx::mtx*`（`src/render/bgfx/`） | **保留**。私有后端的实现细节，且已被 bgfx 自己的 `mtxLookAt`/`mtxOrtho` 消费；换成 `Math::Vec3` 只会在边界上来回转换 |

不做别名或兼容层：旧 API 直接删除、调用点一次改完（同 `AGENTS.md` 既有做法）。

## 数值等价性

替换既有实现时**逐字保持算式、中间精度与运算顺序**。产品证据数字（3D schema 16 的 mesh 提交、
product-2d schema 29 的 navigation blocker 计数等）由这些算式产生；改写会让"数字变了"与
"重构出错了"无法区分。

四个回归门禁把被删掉的实现原样复制进测试并逐元素比对：

| 测试 | 对照的已删实现 |
| --- | --- |
| `MathFrustumTest.StandaloneSphereTestMatchesTheReplacedExtractHelper` | `ExtractRenderScene.cpp` 的 `sphereIntersectsPerspectiveCamera` |
| `MathMat4Test.FromTrsMatchesTheReplacedHandWrittenBuilder` | `RenderScene.cpp` 的 `makeColumnMajorWorldTransform` |
| `MathQuaternionTest.SlerpMatchesTheReplacedAnimatorImplementation` | `Animator3D.cpp` 的 `shortestPathSlerp` |
| `MathGeometry2DTest.RotatedBoundsMatchTheReplacedPhysicsNavigationArithmetic` | `PhysicsNavigationSync2D.cpp` 的旋转保守 AABB |

静态网格、蒙皮网格和粒子统一调用 `cullPerspectiveSpheres`。`RenderScene.cpp` 的私有剔除函数已删除，
批量内核沿用 float 算式和深度，保留分桶与透明排序所需的输入。Scene 提取灯光时仍使用
`sphereIntersectsPerspectiveFrustum` 的 double 计算。两处精度各自保留，以免翻转临界球的可见性。

`RenderScene.cpp` 的旧局部 `rotate` 用 twice-cross 优化，`Math::rotate` 用 sandwich 乘积：
代数等价但可能相差约 1 ULP。原几何迁移的 3D 产品记录见 `MATH-001`。批量内核的验收单独记录在
[Backlog](backlog.md) 的 `PLATFORM-SIMD-001`。

## 依赖方向

`Tina::Math` 的公开依赖只有 `Tina::Core`。私有实现复用 Core 的指令集选择，按构建和运行能力使用
Scalar、SSE2、AVX2、NEON 或 WASM SIMD128。xsimd 仅参与编译。AVX2 指令集选项限于 `BatchAvx2.cpp`。

链接可见性按公共面区分：`Tina::Scene`、`Tina::Physics2D`、`Tina::Asset`、`Tina::Gameplay2D`、
`Tina::Animation3D`（`src/animation3d/CMakeLists.txt:39`）与 `Tina::Gameplay`（`src/gameplay/CMakeLists.txt:34`）
以 **PUBLIC** 链接（其公共头命名 `Math::` 类型；后两个是 2026-09-05 补录，此前漏列）；`Tina::Render` 以 **PRIVATE** 链接 ——
它的公共头仍发布扁平 float 字段，`Math` 只出现在 `RenderScene.cpp` 内部，声明为 PUBLIC 会
宣告一个契约上并不存在的依赖。

## 验证

```powershell
cmake --build --preset windows-vnext-bgfx-product-2d-debug `
  --target tina_math_tests tina_scene_tests tina_render_scene_tests tina_physics2d_tests `
  --parallel 2 -- /nr:false
out\build\windows-msvc-vnext-bgfx-product-2d\bin\Debug\tina_math_tests.exe --gtest_color=yes
```

每个公开头有一个 `tests/math/header_isolation/*Header.cpp` 单 TU，只 include 自己并
`static_assert` 已发布契约（大小、trivially copyable、默认值、列主序索引、平面顺序、返回类型），
因此靠 sibling include 才能编译的头会在此失败而不是在消费方构建时失败。
