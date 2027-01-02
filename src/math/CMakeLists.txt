set(TINA_MATH_PUBLIC_HEADERS
    ${PROJECT_SOURCE_DIR}/include/tina/math/Batch.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Constants.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Frustum.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Geometry2D.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Geometry3D.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Mat4.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Quaternion.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/math/Vec.hpp
)

tina_add_runtime_module(tina_math ${TINA_MATH_PUBLIC_HEADERS}
    Batch.cpp BatchKernels.hpp MatrixProduct.hpp VectorKernels.hpp CullingKernels.hpp)
add_library(Tina::Math ALIAS tina_math)
target_compile_features(tina_math PUBLIC cxx_std_23)
target_include_directories(tina_math PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(tina_math PUBLIC Tina::Core PRIVATE "$<BUILD_INTERFACE:Tina::ProjectOptions>")
set_target_properties(tina_math PROPERTIES CXX_EXTENSIONS OFF)
tina_simd_sources(tina_math Batch.cpp BatchAvx2.cpp)
