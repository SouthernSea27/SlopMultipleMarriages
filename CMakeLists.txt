cmake_minimum_required(VERSION 3.21)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" MM_VERSION LIMIT_COUNT 1)
string(STRIP "${MM_VERSION}" MM_VERSION)
project(SlopMultipleMarriages VERSION ${MM_VERSION} LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)

set(COMMONLIB_DIR "C:/dev/FSR4_Skyrim/extern/CommonLibSSE-NG" CACHE PATH "CommonLibSSE-NG checkout")
if(EXISTS "${COMMONLIB_DIR}/CMakeLists.txt")
	add_subdirectory("${COMMONLIB_DIR}" CommonLibSSE EXCLUDE_FROM_ALL)
else()
	include(FetchContent)
	FetchContent_Declare(
		CommonLibSSE
		GIT_REPOSITORY https://github.com/CharmedBaryon/CommonLibSSE-NG.git
		GIT_TAG b93280e832f263dbef44e44cbe2936622a02f91a)
	FetchContent_MakeAvailable(CommonLibSSE)
endif()

find_package(spdlog CONFIG REQUIRED)

file(GLOB MM_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(SlopMultipleMarriages SHARED ${MM_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/src/version.rc")
target_include_directories(SlopMultipleMarriages PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_precompile_headers(SlopMultipleMarriages PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include/PCH.h")
target_link_libraries(SlopMultipleMarriages PRIVATE CommonLibSSE::CommonLibSSE spdlog::spdlog)
target_compile_definitions(SlopMultipleMarriages PRIVATE SKYRIM UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
	MM_VERSION_MAJOR=${PROJECT_VERSION_MAJOR} MM_VERSION_MINOR=${PROJECT_VERSION_MINOR} MM_VERSION_PATCH=${PROJECT_VERSION_PATCH}
	MM_VERSION_STRING="${PROJECT_VERSION}")
target_compile_options(SlopMultipleMarriages PRIVATE /MP /W4 /permissive- /Zc:preprocessor /Zc:__cplusplus /utf-8 /wd4200)
