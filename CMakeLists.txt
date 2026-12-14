cmake_minimum_required(VERSION 3.25)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(Vroum3d)

include(FetchContent)
include(CTest)

enable_testing()

option(VROUM3D_DOCS "Generate vroum3d doxygen documentation" ON)

set(SPIRV_REFLECT_EXECUTABLE OFF)
set(SPIRV_REFLECT_STATIC_LIB ON)

if(NOT DEFINED KTX_FEATURE_TESTS)
  set(KTX_FEATURE_TESTS OFF)
endif()

FetchContent_Declare(
  spirv_reflect
  GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Reflect
mingw-w64-ucrt-x86_64-neovim
  GIT_TAG main
)

FetchContent_Declare(
	ktx_software
	GIT_REPOSITORY https://github.com/khronosgroup/ktx-software
	GIT_TAG main
)

FetchContent_Declare(
  meshoptimizer
  GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
  GIT_TAG master
)

FetchContent_Declare(
  tinygltf
  GIT_REPOSITORY https://github.com/syoyo/tinygltf
  GIT_TAG v3.0.1
)

FetchContent_Declare(
  stb
  GIT_REPOSITORY https://github.com/nothings/stb
  GIT_TAG master
)
FetchContent_MakeAvailable(stb)

FetchContent_MakeAvailable(spirv_reflect)
FetchContent_MakeAvailable(ktx_software)
FetchContent_MakeAvailable(tinygltf)
FetchContent_MakeAvailable(meshoptimizer)

if(NOT DEFINED KTX_FEATURE_TESTS)
  set(KTX_FEATURE_TESTS OFF)
endif()

if(NOT DEFINED TINYGLTF3_BUILD_TESTS)
  set(TINYGLTF3_BUILD_TESTS OFF)
endif()

set(VULKAN_LIB "vulkan")

find_package(SDL3 REQUIRED CONFIG REQUIRED COMPONENTS SDL3)
find_package(volk CONFIG REQUIRED)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  set(VROUM3D_TESTS ON)
  set(VROUM3D_EXAMPLES ON)
endif()


if(${MSYS})
	set(EXEC_LINK_OPTS "-mconsole")
  set(VROUM3D_COMPILE_DEF ${VROUM3D_COMPILE_DEF} MSYS)
set(CMAKE_CXX_STANDARD 20)
endif()

if(VROUM3D_ALLOCATOR_DRY_ALLOC)
  set(VROUM3D_COMPILE_DEF ${VROUM3D_COMPILE_DEF} VROUM3D_ALLOCATOR_DRY_ALLOC)
endif()

if("${ENABLE_GPROF}")
  message("GNU Gprof enabled")
  set(EXEC_LINK_OPTS ${EXEC_LINK_OPTS} -pg)
  set(VROUM3D_CXXFLAGS ${VROUM3D_CXXFLAGS} -pg)
endif()

add_library(stb ext/stb_impl.cpp)
target_include_directories(stb PUBLIC ${stb_SOURCE_DIR})

find_package(SDL3 REQUIRED CONFIG REQUIRED COMPONENTS SDL3-shared)

add_library(tinygltf
  ${tinygltf_SOURCE_DIR}/tiny_gltf_v3.c
)

target_compile_definitions(tinygltf PUBLIC TINYGLTF3_ENABLE_FS)

target_include_directories(tinygltf PUBLIC ${tinygltf_SOURCE_DIR}/)

add_library(mikktspace STATIC ext/mikktspace.c)
target_include_directories(mikktspace PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ext)

add_library(vroum3d STATIC
	vroum3d/core/instance.cpp
	vroum3d/core/vkutil.cpp
	vroum3d/core/pipeline.cpp
	vroum3d/core/objects.cpp
	vroum3d/core/pipeline_info.cpp
  vroum3d/core/allocator.cpp

	vroum3d/gui/base.cpp
	vroum3d/gui/element.cpp
	vroum3d/gui/font.cpp

  vroum3d/pbr/geometry_processor.cpp
  vroum3d/pbr/gltf.cpp
  vroum3d/pbr/model_asset.cpp
  vroum3d/pbr/pbr_renderer.cpp
  vroum3d/pbr/scene.cpp

  vroum3d/raytracing/pipeline.cpp
  vroum3d/raytracing/acceleration_structure.cpp

  vroum3d/debug.cpp
)

target_compile_features(vroum3d PUBLIC cxx_std_20)
set_property(TARGET vroum3d PROPERTY CXX_STANDARD_REQUIRED ON)

if(VROUM3D_ENABLE_SYNCVAL)
  set(VROUM3D_COMPILE_DEF ${VROUM3D_COMPILE_DEF} VROUM3D_ENABLE_SYNCVAL)
endif()

target_compile_definitions(vroum3d PUBLIC ${VROUM3D_COMPILE_DEF} VK_NO_PROTOTYPES)


make_directory("${SHADERS_BINARY_DIR}")


if("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU")
  set(VROUM3D_CXXFLAGS ${VROUM3D_CXXFLAGS} -Wall -Werror -Wextra)
elseif("${CMAKE_CXX_COMPILER_ID}" STREQUAL "MSVC")
	set(VROUM3D_CXXFLAGS ${VROUM3D_CXXFLAGS} /Wall)
endif()

target_compile_options(vroum3d PRIVATE ${VROUM3D_CXXFLAGS})
target_link_libraries(vroum3d PUBLIC SDL3::SDL3 volk::volk spirv-reflect-static meshoptimizer tinygltf stb mikktspace ktx)
target_include_directories(vroum3d INTERFACE vroum3d ext)

find_package(Vulkan REQUIRED COMPONENTS glslc)

add_library(vroum3d_shaders INTERFACE)

function(add_shader sh)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(GLSLC_FLAGS "-g")
  else()
    set(GLSLC_FLAGS "-O")
  endif()

  set(SHADERS_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
  set(SHADERS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")

  set(SH_SRC "${SHADERS_SOURCE_DIR}/${sh}")
  set(SH_SPV "${SHADERS_BINARY_DIR}/${sh}.spv")
  set(SH_DEP "${SH_SPV}.d")

  file(MAKE_DIRECTORY "${SHADERS_BINARY_DIR}")

  add_custom_command(
    OUTPUT "${SH_SPV}"
    COMMAND "glslc"
            "--target-env=vulkan1.4"
            "${GLSLC_FLAGS}"
            "-MD" "-MF" "${SH_DEP}"
            "${SH_SRC}"
            "-o" "${SH_SPV}"
    DEPENDS "${SH_SRC}"
    DEPFILE "${SH_DEP}"
    VERBATIM
  )

  add_custom_target("shader_${sh}" ALL
    DEPENDS "${SH_SPV}"
  )

  add_dependencies(vroum3d_shaders "shader_${sh}")
endfunction()

function(add_example ex_name)

	add_executable(${ex_name} "examples/${ex_name}.cpp")

	target_link_libraries(${ex_name} vroum3d vroum3d_shaders)

	target_link_options(${ex_name} PRIVATE ${EXEC_LINK_OPTS})

	target_compile_options(${ex_name} PRIVATE ${VROUM3D_CXXFLAGS})
endfunction()

if(VROUM3D_EXAMPLES)
  add_example(gui)
  add_example(gui_empty)
  add_example(gui_font)
  add_example(gui_grid)
  add_example(gui_dyn_text)
  add_example(gui_widgets)
  add_example(gui_text_entry)
  add_example(empty_pipeline)
  add_example(instance)
  add_example(pipeman)
  add_example(simple_pipeline)
  add_example(static)
  add_example(bench_allocator)
  add_example(accel_struct)
  add_example(ray_query)
  add_example(pbr_scene)

  set(VROUM3D_SHADERS ON)
endif()

find_package(Doxygen)
if (DOXYGEN_FOUND AND VROUM3D_DOCS)
  doxygen_add_docs(
    docs
    vroum3d/
    CONFIG_FILE ${CMAKE_CURRENT_SOURCE_DIR}/docs/Doxyfile.in
  )
endif()


function(add_exec_test test_name)

	add_executable(test_${test_name} "tests/${test_name}.cpp")

	target_link_libraries(test_${test_name} vroum3d vroum3d_shaders)

	target_link_options(test_${test_name} PRIVATE ${EXEC_LINK_OPTS})

	target_compile_options(test_${test_name} PRIVATE "${VROUM3D_CXXFLAGS}")
	target_compile_definitions(test_${test_name} PRIVATE "VROUM3D_TESTING")

	add_test(NAME ${test_name} COMMAND test_${test_name})
endfunction()

if(VROUM3D_TESTS)
  add_exec_test(allocator_log)
  add_exec_test(allocator)
  add_exec_test(allocator_nooverlap)
  add_exec_test(allocator_fsb)
  add_exec_test(bag_simple)
  add_exec_test(buffer)
  add_exec_test(vecs)
  add_exec_test(mats)
  add_exec_test(pipeline)
  add_exec_test(descriptor_sets)
  add_exec_test(compute_pipeline)
  add_exec_test(large_buffers)
  add_exec_test(submit_semaphore)
  add_exec_test(gui_elements)
  add_exec_test(geometry_processor)
  add_exec_test(pbr_scene)

  set(VROUM3D_SHADERS ON)
endif()

if(VROUM3D_SHADERS)
  add_shader(empty.frag)
  add_shader(empty.vert)
  add_shader(simple.frag)
  add_shader(simple.vert)
  add_shader(static.frag)
  add_shader(static.vert)
  add_shader(zero.comp)
  add_shader(ray_query.frag)
  add_shader(ray_query.vert)
endif()

add_shader(gui_simple.vert)
add_shader(gui_fill.frag)
add_shader(gui_uv.vert)
add_shader(gui_textured.frag)
add_shader(gui_text.frag)
add_shader(cluster_cull.comp)
add_shader(hiz_reduce.comp)
add_shader(pbr.frag)
add_shader(pbr.vert)
add_shader(shadow.frag)
add_shader(shadow.vert)
add_shader(shadow_uv.vert)

