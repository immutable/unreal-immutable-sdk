cmake_minimum_required(VERSION 3.16)
project(ImmutablePassportCoreTests C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../Plugins/ImmutablePassport/Source/ImmutablePassportCore)

file(GLOB CORE_SOURCES CONFIGURE_DEPENDS ${CORE}/Private/*.cpp)
list(FILTER CORE_SOURCES EXCLUDE REGEX "ImmutablePassportCoreModule\\.cpp$")  # needs Unreal headers
file(GLOB XKCP_SOURCES ${CORE}/ThirdParty/xkcp/*.c)
add_library(passport_core STATIC ${CORE_SOURCES} ${XKCP_SOURCES})
target_include_directories(passport_core PRIVATE ${CORE}/ThirdParty/xkcp)
target_include_directories(passport_core PUBLIC ${CORE}/Public)
# Warnings are errors for our C++ only; the vendored XKCP C code is compiled as shipped.
if(MSVC)
  target_compile_options(passport_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/WX;/wd4324>")
else()
  target_compile_options(passport_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Werror;-fno-exceptions>")
endif()

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_executable(passport_tests ${TEST_SOURCES})
target_link_libraries(passport_tests PRIVATE passport_core)
target_compile_definitions(passport_tests PRIVATE GOLDEN_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/golden/golden.json")

enable_testing()
add_test(NAME passport_tests COMMAND passport_tests)
