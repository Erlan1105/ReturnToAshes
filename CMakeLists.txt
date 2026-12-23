cmake_minimum_required(VERSION 3.24)
project(ReturnToAshes VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
include(extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake)

add_commonlibsse_plugin(ReturnToAshes USE_ADDRESS_LIBRARY AUTHOR "Jonathas" SOURCES src/main.cpp)

target_precompile_headers(ReturnToAshes PRIVATE extern/CommonLibSSE-NG/include/SKSE/Impl/PCH.h)
target_compile_options(ReturnToAshes PRIVATE
	"$<$<CXX_COMPILER_ID:MSVC>:/FI${CMAKE_CURRENT_SOURCE_DIR}/src/StringViewLiterals.h>")
