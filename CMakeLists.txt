cmake_minimum_required(VERSION 3.24)
project(holos-tts-core VERSION 0.9.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
if(MSVC)
  add_compile_options(/utf-8)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(HOLOS_FETCH_DEPS "Download & build C++ deps via FetchContent" ON)
option(HOLOS_WITH_ORT "Enable ONNX Runtime generator backend" ON)
option(HOLOS_WITH_CT2 "Enable CTranslate2 (verbalizer/stress neural models)" OFF)
option(HOLOS_WITH_VERBALIZER "Neural verbalizers (lilnormalizer-uk / legacy Gemma / M2M100 + SentencePiece)" ON)
option(HOLOS_WITH_SERVER "Build the Drogon HTTP/WS server" OFF)
option(HOLOS_BUILD_TESTS "Build unit/golden tests" ON)
option(HOLOS_BUILD_TOOLS "Build dev utilities (stress-dump)" OFF)
option(HOLOS_USE_SYSTEM_DROGON "Use find_package(Drogon) instead of FetchContent" OFF)

# ONNX Runtime: prebuilt tarball dir (contains include/ + lib/). Set -DHOLOS_ORT_ROOT=...
set(HOLOS_ORT_ROOT "" CACHE PATH "Path to extracted onnxruntime prebuilt (include/, lib/)")

# Каталог моделей для golden-тесту neural verbalizer (порожній -> тест skip).
set(HOLOS_TEST_VERBALIZER_DIR "" CACHE PATH "onnx-int8 verbalizer models dir for golden test")

# Каталог моделей для golden-тесту Gemma-вербалізатора (порожній -> тест skip).
set(HOLOS_TEST_VERBALIZER_GEMMA_DIR "" CACHE PATH "gemma int8 verbalizer models dir for golden test")

# Каталог моделей для golden-тесту lilnormalizer-uk (порожній -> тест skip).
set(HOLOS_TEST_VERBALIZER_LIL_DIR "" CACHE PATH "lilnormalizer-uk verbalizer models dir for golden test")

# voice_encoder.onnx для golden-тесту клонування (порожній -> тест skip).
set(HOLOS_TEST_VOICE_ENCODER "" CACHE PATH "voice_encoder.onnx path for golden test")

include(cmake/deps.cmake)
find_package(ZLIB REQUIRED)

# --- core library -----------------------------------------------------------
add_library(holos_core
  src/core/text_prep.cpp
  src/core/english_translit.cpp
  src/core/stress_dictionary.cpp
  src/core/tokenizer.cpp
  src/core/ipa_uk.cpp
)
target_include_directories(holos_core PUBLIC src)
target_link_libraries(holos_core PUBLIC nlohmann_json::nlohmann_json pcre2-8 utf8proc ZLIB::ZLIB)

find_package(marisa QUIET)
if(marisa_FOUND)
  target_link_libraries(holos_core PUBLIC marisa)
else()
  # FetchContent add_subdirectory експортує alias Marisa::marisa
  target_link_libraries(holos_core PUBLIC Marisa::marisa)
endif()

if(HOLOS_WITH_ORT)
  target_sources(holos_core PRIVATE src/core/phonemize.cpp src/core/synth.cpp src/core/voices.cpp src/core/audio.cpp src/core/accentor.cpp src/core/lilstressor.cpp src/core/audio_io.cpp src/core/voice_encoder.cpp src/core/bundle.cpp src/core/bundle_synthesizer.cpp src/core/pipeline.cpp)
  target_compile_definitions(holos_core PUBLIC HOLOS_WITH_ORT=1)
  target_link_libraries(holos_core PRIVATE dr_wav)
  if(HOLOS_ORT_ROOT)
    target_include_directories(holos_core PUBLIC ${HOLOS_ORT_ROOT}/include ${HOLOS_ORT_ROOT}/include/onnxruntime/core/session)
    target_link_directories(holos_core PUBLIC ${HOLOS_ORT_ROOT}/lib)
  endif()
  target_link_libraries(holos_core PUBLIC onnxruntime)
endif()

# Rule-based verbalizer (digits/dates/time -> Ukrainian words); no external deps.
# Кастомні (клоновані) голоси — speakers/*.npy, сумісно з hybrid.
target_sources(holos_core PRIVATE src/core/verbalizer.cpp src/core/custom_voices.cpp)

# Neural verbalizers: lilnormalizer-uk (default), legacy Gemma (ONNX int8) and
# M2M100 (ONNX int8 + SentencePiece).
if(HOLOS_WITH_VERBALIZER)
  if(NOT HOLOS_WITH_ORT)
    message(FATAL_ERROR "HOLOS_WITH_VERBALIZER requires HOLOS_WITH_ORT=ON")
  endif()
  target_sources(holos_core PRIVATE src/core/verbalizer_neural.cpp
                                src/core/verbalizer_gemma.cpp
                                src/core/verbalizer_lil.cpp)
  target_compile_definitions(holos_core PUBLIC HOLOS_WITH_VERBALIZER=1)
  if(DEFINED VCPKG_TARGET_TRIPLET)
    find_path(SENTENCEPIECE_INCLUDE_DIR sentencepiece_processor.h
      PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include"
      NO_DEFAULT_PATH)
    find_library(SENTENCEPIECE_LIBRARY sentencepiece
      PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib"
      NO_DEFAULT_PATH)
  else()
    find_path(SENTENCEPIECE_INCLUDE_DIR sentencepiece_processor.h
      HINTS /usr/include /usr/local/include)
    find_library(SENTENCEPIECE_LIBRARY sentencepiece
      HINTS /usr/lib /usr/lib/x86_64-linux-gnu /usr/local/lib)
  endif()
  if(NOT SENTENCEPIECE_INCLUDE_DIR OR NOT SENTENCEPIECE_LIBRARY)
    message(FATAL_ERROR "SentencePiece not found (apt install libsentencepiece-dev) "
      "or configure with -DHOLOS_WITH_VERBALIZER=OFF")
  endif()
  target_include_directories(holos_core PUBLIC ${SENTENCEPIECE_INCLUDE_DIR})
  if(WIN32)
    # vcpkg's sentencepiece is a static lib without a CMake config; its
    # interface deps (protobuf-lite + absl) must be linked explicitly.
    find_package(Protobuf CONFIG REQUIRED)
    find_package(absl CONFIG REQUIRED)
    target_link_libraries(holos_core PUBLIC ${SENTENCEPIECE_LIBRARY}
      protobuf::libprotobuf-lite
      absl::strings absl::flags absl::flags_parse absl::log absl::check)
  else()
    target_link_libraries(holos_core PUBLIC ${SENTENCEPIECE_LIBRARY})
  endif()
endif()

# --- CLI --------------------------------------------------------------------
add_executable(holos-cli src/cli/holos_cli.cpp src/cli/cli_args.cpp)
target_link_libraries(holos-cli PRIVATE holos_core)
if(WIN32)
  target_link_libraries(holos-cli PRIVATE shell32)
  target_compile_definitions(holos-cli PRIVATE NOMINMAX)
endif()
target_compile_definitions(holos-cli PRIVATE HOLOS_VERSION="${PROJECT_VERSION}")

# --- MCP stdio proxy ---------------------------------------------------------
add_executable(holos-mcp src/mcp/holos_mcp.cpp)
target_link_libraries(holos-mcp PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(holos-mcp PRIVATE HOLOS_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_link_libraries(holos-mcp PRIVATE ws2_32)
  target_compile_definitions(holos-mcp PRIVATE NOMINMAX)
endif()

# --- dev tools (не входять у типову збірку) ---------------------------------
# stress-dump: stdin -> текст з U+0301 через holos::stress_text (той самий шлях,
# що в Phonemizer::phonemize). Потрібен для A/B-порівняння наголосів з апстрімом.
if(HOLOS_BUILD_TOOLS AND TARGET holos_core)
  add_executable(stress-dump tools/stress_dump.cpp)
  target_link_libraries(stress-dump PRIVATE holos_core)
endif()

# --- server (M2) ------------------------------------------------------------
if(HOLOS_WITH_SERVER)
  add_subdirectory(server)
endif()

# --- install (Docker runtime image) -----------------------------------------
include(GNUInstallDirs)
install(TARGETS holos-cli holos-mcp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(HOLOS_WITH_SERVER)
  install(TARGETS holos-server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
# ONNX Runtime shared libs для runtime-образу (копіюються у Dockerfile з /opt/ort).

# --- tests ------------------------------------------------------------------
if(HOLOS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

message(STATUS "holos-tts-core ${PROJECT_VERSION} | ORT=${HOLOS_WITH_ORT} CT2=${HOLOS_WITH_CT2} SERVER=${HOLOS_WITH_SERVER} TESTS=${HOLOS_BUILD_TESTS} TOOLS=${HOLOS_BUILD_TOOLS}")
