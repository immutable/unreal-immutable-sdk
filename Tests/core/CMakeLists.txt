cmake_minimum_required(VERSION 3.16)
project(ImmutableAudienceCoreTests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../Plugins/ImmutableAudience/Source/ImmutableAudience/ImmutableAudienceCore)

file(GLOB CORE_SOURCES CONFIGURE_DEPENDS ${CORE}/Private/*.cpp)
list(FILTER CORE_SOURCES EXCLUDE REGEX "ImmutableAudienceCoreModule\\.cpp$")  # needs Unreal headers
set(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../../Plugins/ImmutableCommon/Source/ImmutableCommon)
add_library(audience_core STATIC ${CORE_SOURCES} ${COMMON}/Private/Value.cpp)
target_include_directories(audience_core PUBLIC ${CORE}/Public ${COMMON}/Public)
if(MSVC)
  target_compile_options(audience_core PRIVATE /W4 /WX)
else()
  target_compile_options(audience_core PRIVATE -Wall -Wextra -Werror -fno-exceptions)
endif()

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_executable(core_tests ${TEST_SOURCES})
target_link_libraries(core_tests PRIVATE audience_core)
target_compile_definitions(core_tests PRIVATE FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures")

enable_testing()
add_test(NAME core_tests COMMAND core_tests)
