cmake_minimum_required(VERSION 3.14)
project(SpeakerVerification CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_BUILD_TYPE Release)

# ─── Options ─────────────────────────────────────────────────────────────────
set(ONNX_RUNTIME_VERSION "1.12.0" CACHE STRING "Version ONNX Runtime")

# ─── ONNX Runtime (même version que 3D-Speaker runtime) ──────────────────────
include(FetchContent)

set(ONNX_RUNTIME_URL
    "https://github.com/microsoft/onnxruntime/releases/download/v${ONNX_RUNTIME_VERSION}/onnxruntime-linux-x64-${ONNX_RUNTIME_VERSION}.tgz")

FetchContent_Declare(
    onnxruntime
    URL ${ONNX_RUNTIME_URL}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(onnxruntime)

set(ONNX_RUNTIME_DIR "${onnxruntime_SOURCE_DIR}")
set(ONNX_INCLUDE_DIR "${ONNX_RUNTIME_DIR}/include")
set(ONNX_LIB_DIR     "${ONNX_RUNTIME_DIR}/lib")

# ─── nlohmann/json (header-only) ─────────────────────────────────────────────
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.10.5
)
FetchContent_MakeAvailable(nlohmann_json)

# ─── ALSA ────────────────────────────────────────────────────────────────────
find_package(ALSA REQUIRED)

# ─── Sources ─────────────────────────────────────────────────────────────────
add_executable(speaker_verification
    src/main.cpp
    src/speaker_verifier.cpp
    src/mic_capture.cpp
)

target_include_directories(speaker_verification PRIVATE
    include/
    ${ONNX_INCLUDE_DIR}
    ${nlohmann_json_SOURCE_DIR}/single_include
)

target_link_libraries(speaker_verification PRIVATE
    ${ONNX_LIB_DIR}/libonnxruntime.so
    ALSA::ALSA
    pthread
    stdc++fs
)

# ─── Copier la .so à côté du binaire ─────────────────────────────────────────
add_custom_command(TARGET speaker_verification POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${ONNX_LIB_DIR}/libonnxruntime.so"
        $<TARGET_FILE_DIR:speaker_verification>
    COMMENT "Copie libonnxruntime.so dans le répertoire de sortie"
)

# ─── Message récapitulatif ───────────────────────────────────────────────────
message(STATUS "")
message(STATUS "=== Speaker Verification Build ===")
message(STATUS "  ONNX Runtime : ${ONNX_RUNTIME_VERSION}")
message(STATUS "  ALSA         : ${ALSA_LIBRARIES}")
message(STATUS "  Build type   : ${CMAKE_BUILD_TYPE}")
message(STATUS "")
