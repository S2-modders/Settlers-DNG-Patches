cmake_minimum_required(VERSION 3.13)

# always cross-compile with MinGW-w64 unless another toolchain is given
if(NOT CMAKE_TOOLCHAIN_FILE)
	set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/mingw32.cmake)
endif()

project(SettlersDNGPatches LANGUAGES CXX)

# compile_commands.json for IntelliSense / clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()

#add_definitions(-DUNICODE -D_UNICODE)

add_subdirectory(utilities)

add_library(${PROJECT_NAME} SHARED
	d3d9.cpp
	Config.cpp
	FileDecrypt.cpp
	GameEntry.cpp
	Lobby.cpp
	MainPatch.cpp
	MainPatchASM.cpp
	VersionBanner.cpp
	d3d9.def
)

# ws2_32: needed by httplib, winmm: timeBeginPeriod (#pragma comment(lib, ...) is ignored by MinGW)
target_link_libraries(${PROJECT_NAME} PRIVATE CppUtils ws2_32 winmm)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

# the game (and Windows) only guarantees 4-byte stack alignment
target_compile_options(${PROJECT_NAME} PRIVATE -mincoming-stack-boundary=2)

target_link_options(${PROJECT_NAME} PRIVATE
	# don't depend on libgcc/libstdc++/libwinpthread DLLs
	-static -static-libgcc -static-libstdc++
	# map undecorated .def names to the stdcall-decorated symbols (foo -> _foo@N)
	-Wl,--enable-stdcall-fixup
	$<$<CONFIG:Release,MinSizeRel>:-s>
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_20)

set_target_properties(${PROJECT_NAME} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib

    OUTPUT_NAME "d3d9"
	PREFIX ""
	SUFFIX ".dll"
)

target_precompile_headers(${PROJECT_NAME} PRIVATE pch.h)
