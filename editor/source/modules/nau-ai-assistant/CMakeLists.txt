set(TargetName NauAIAssistant)

nau_collect_files(Sources
  DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/src
  RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
  MASK "*.cpp" "*.hpp"
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/src PREFIX "Sources" FILES ${Sources})

add_library(
    ${TargetName} SHARED
    ${Sources}
)

target_include_directories(${TargetName} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/editor/external/magic_enum/include"
    "${CMAKE_SOURCE_DIR}/editor/external/libcurl/include"
)

target_compile_definitions(${TargetName} PRIVATE
    NAU_MODULE_NAME=${TargetName}
    NAU_MODULE_BUILD
)

target_link_options(${TargetName}
    PUBLIC $<$<CXX_COMPILER_ID:MSVC>:/FORCE:MULTIPLE>

    # Note that since MSVC 2019, /DEBUG:FULL linking times have improved significantly,
    # /DEBUG:FASTLINK isn't always faster than /DEBUG:FULL.
    # We'd rather have more clear debug picture than a small chance of faster building.
    PRIVATE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/DEBUG:FULL>

    # OPT:REF can reduce the size of executable, for it eliminates functions and data that are never referenced.
    PRIVATE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/OPT:REF>

    # OPT:NOICF  makes it easier to read stack traces and set breakpoints in functions.
    PRIVATE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/OPT:ICF>
)

if(MSVC)
    target_compile_options(${TargetName} PRIVATE "-wd4595" "$<$<CONFIG:Release>:/Zi>")
endif()

set_target_properties(${TargetName} PROPERTIES AUTOMOC TRUE)

target_link_libraries(${TargetName} PRIVATE
    Qt6::Widgets
    advanceddocking
    NauEditorCore
    NauEditorEngine
    NauEditorEngineLog
    NauEditorPluginManager

    # Needed for the get_selection tool (USD scene selection).
    NauSceneEditor
    NauUsdAssetEditorCommon
    NauUsdSceneSynchronizer
    NauFramework
    usd
    usdUtils
    usdGeom
    UsdProxy
    UsdTranslator

    libcurl
    openssl
    Advapi32
)

nau_add_compile_options(${TargetName} ENABLE_RTTI)

set_target_properties (${TargetName} PROPERTIES FOLDER "${NauEditorFolder}/source/modules")

set_target_properties(${TargetName} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug/NauEditor)
set_target_properties(${TargetName} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release/NauEditor)

if (TARGET NauKernel_Import AND TARGET NauFramework_Import)
  add_dependencies(${TargetName} NauKernel_Import NauFramework_Import)
endif()

# Copy the Mozilla CA bundle next to the module DLL so libcurl (OpenSSL backend)
# can verify TLS certificates of the LLM endpoint.
add_custom_command(TARGET ${TargetName} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/certs/ca-bundle.crt"
        "$<TARGET_FILE_DIR:${TargetName}>/ca-bundle.crt"
)

# Standalone smoke test for the OpenAI-compatible backend (network + SSE + tool calls).
add_executable(NauAIAssistantSmokeTest
    ${CMAKE_CURRENT_SOURCE_DIR}/smoke/smoke_main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backend/openai_compatible_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backend/sse_parser.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/tool_registry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/file_read_tool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/file_write_tool.cpp
)
target_include_directories(NauAIAssistantSmokeTest PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/editor/external/libcurl/include"
)
target_compile_features(NauAIAssistantSmokeTest PUBLIC cxx_std_20)
target_link_libraries(NauAIAssistantSmokeTest PRIVATE Qt6::Core libcurl openssl)
set_target_properties(NauAIAssistantSmokeTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug/NauAIAssistantSmokeTest)
set_target_properties(NauAIAssistantSmokeTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release/NauAIAssistantSmokeTest)

# Headless harness that runs the real AgentSession loop against DeepSeek.
add_executable(NauAIAssistantAgentHarness
    ${CMAKE_CURRENT_SOURCE_DIR}/smoke/agent_harness.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/agent_session.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/context_manager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/session_store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/agent/tool_registry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backend/openai_compatible_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/backend/sse_parser.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/file_read_tool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/file_write_tool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/list_files_tool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/tools/ask_user_tool.cpp
)
target_include_directories(NauAIAssistantAgentHarness PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/editor/external/libcurl/include"
)
target_compile_features(NauAIAssistantAgentHarness PUBLIC cxx_std_20)
set_target_properties(NauAIAssistantAgentHarness PROPERTIES AUTOMOC TRUE)
target_link_libraries(NauAIAssistantAgentHarness PRIVATE Qt6::Core libcurl openssl)
set_target_properties(NauAIAssistantAgentHarness PROPERTIES RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/Debug/NauAIAssistantAgentHarness)
set_target_properties(NauAIAssistantAgentHarness PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/Release/NauAIAssistantAgentHarness)
