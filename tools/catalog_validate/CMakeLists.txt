add_executable(tina_catalog_validate
    main.cpp
)
target_compile_features(tina_catalog_validate PRIVATE cxx_std_23)
if(MINGW)
    target_link_options(tina_catalog_validate PRIVATE -municode)
endif()
target_link_libraries(tina_catalog_validate
    PRIVATE
        Tina::ProjectOptions
        Tina::GameSDK
)
set_target_properties(tina_catalog_validate PROPERTIES CXX_EXTENSIONS OFF)
