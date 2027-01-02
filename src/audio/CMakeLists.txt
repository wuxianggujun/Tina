set(TINA_AUDIO_PUBLIC_HEADERS
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioClipView.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioDecode.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioEncode.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioEngine.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/SpatialAudio.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/EncodedPcmStreamer.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioErrors.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioIds.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/audio/AudioTypes.hpp
)

tina_add_runtime_module(tina_audio
    ${TINA_AUDIO_PUBLIC_HEADERS}
    AudioEngine.cpp
    kernels/PcmMix.cpp
    kernels/PcmMix.hpp
    kernels/PcmMixBatch.hpp
    EncodedPcmStreamer.cpp
    decode/AudioDecode.cpp
    decode/PcmDecode.hpp
    encode/OpusOggEncode.cpp
    decode/OggValidation.cpp
    decode/OggValidation.hpp
    decode/MiniaudioImplementation.cpp
    ${PROJECT_SOURCE_DIR}/thirdparty/miniaudio_decoders/libvorbis/miniaudio_libvorbis.c
    ${PROJECT_SOURCE_DIR}/thirdparty/miniaudio_decoders/libvorbis/miniaudio_libvorbis.h
    ${PROJECT_SOURCE_DIR}/thirdparty/miniaudio_decoders/libopus/miniaudio_libopus.c
    ${PROJECT_SOURCE_DIR}/thirdparty/miniaudio_decoders/libopus/miniaudio_libopus.h
)
add_library(Tina::Audio ALIAS tina_audio)
tina_simd_sources(tina_audio kernels/PcmMix.cpp kernels/PcmMixAvx2.cpp)

target_compile_features(tina_audio PUBLIC cxx_std_23)
target_include_directories(tina_audio PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_include_directories(tina_audio PRIVATE
    ${TINA_MINIAUDIO_INCLUDE_DIR}
    ${PROJECT_SOURCE_DIR}/thirdparty/miniaudio_decoders)
# Tina owns its mixer and queues; miniaudio supplies codecs and optional devices,
# not a second engine, node graph, resource manager or worker pool.
target_compile_definitions(tina_audio PRIVATE MA_NO_ENGINE MA_NO_NODE_GRAPH MA_NO_RESOURCE_MANAGER)
if(NOT TINA_BUILD_AUDIO_MINIAUDIO)
    target_compile_definitions(tina_audio PRIVATE MA_NO_DEVICE_IO MA_NO_THREADING)
endif()
target_link_libraries(tina_audio
    PUBLIC Tina::Core
    PRIVATE "$<BUILD_INTERFACE:Tina::ProjectOptions>" Vorbis::vorbisfile Opus::opus OpusFile::opusfile
)
if(UNIX AND NOT APPLE)
    target_link_libraries(tina_audio PRIVATE m)
    if(NOT ANDROID)
        # The parent directory links the aggregate GameSDK archive. A directory-local
        # imported target is invisible there, including on wasm32-emscripten.
        find_package(Threads REQUIRED GLOBAL)
        target_link_libraries(tina_audio PRIVATE Threads::Threads)
        if(TINA_BUILD_AUDIO_MINIAUDIO)
            target_link_libraries(tina_audio PRIVATE ${CMAKE_DL_LIBS})
        endif()
    endif()
endif()
if(ANDROID AND TINA_BUILD_AUDIO_MINIAUDIO)
    # OpenSL ES is the API 24 baseline. AAudio (API 26+) is dlopen'd by miniaudio
    # so the .so does not DT_NEEDED libaaudio and still loads on API 24.
    target_link_libraries(tina_audio PRIVATE OpenSLES log)
endif()
set_target_properties(tina_audio PROPERTIES CXX_EXTENSIONS OFF)
