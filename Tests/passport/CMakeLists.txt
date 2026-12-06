cmake_minimum_required(VERSION 3.16)
project(ImmutablePassportCoreTests C CXX)  # the Auth and Wallet cores together

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(AUTH ${CMAKE_CURRENT_SOURCE_DIR}/../../Plugins/ImmutableAuth/Source/ImmutableAuthCore)
set(WALLET ${CMAKE_CURRENT_SOURCE_DIR}/../../Plugins/ImmutableWallet/Source/ImmutableWalletCore)

set(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../../Plugins/ImmutableCommon/Source/ImmutableCommon)
file(GLOB CORE_SOURCES CONFIGURE_DEPENDS ${AUTH}/Private/*.cpp ${WALLET}/Private/*.cpp ${COMMON}/Private/Value.cpp)
file(GLOB XKCP_SOURCES ${WALLET}/ThirdParty/xkcp/*.c)
add_library(passport_core STATIC ${CORE_SOURCES} ${XKCP_SOURCES})
target_include_directories(passport_core PRIVATE ${WALLET}/ThirdParty/xkcp)
target_include_directories(passport_core PUBLIC ${AUTH}/Public ${WALLET}/Public ${COMMON}/Public)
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
