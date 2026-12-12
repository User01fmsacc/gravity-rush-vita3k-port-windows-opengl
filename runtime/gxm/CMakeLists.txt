# runtime/gxm - SceGxm + SceDisplay -> Vulkan 1.1: static lib rt_gxm (alias gr_gxm) exporting rt_exports_gxm[]
cmake_minimum_required(VERSION 3.20)
if(NOT PROJECT_NAME)
  project(rt_gxm_standalone C CXX)
endif()
set(GXM_DIR ${CMAKE_CURRENT_LIST_DIR})
get_filename_component(GXM_PORT_ROOT ${GXM_DIR}/../.. ABSOLUTE)
set(GXM_TP ${GXM_PORT_ROOT}/third_party)

# Renderer backend selection. Standalone builds default to Vulkan too.
if(NOT GR_RENDERER)
  set(GR_RENDERER "vulkan")
endif()
string(TOLOWER "${GR_RENDERER}" GR_RENDERER)
if(GR_RENDERER STREQUAL "gl")
  message(FATAL_ERROR "GR_RENDERER=gl is not implemented yet; see plan.md Phase 3. Use GR_RENDERER=vulkan.")
elseif(NOT GR_RENDERER STREQUAL "vulkan")
  message(FATAL_ERROR "Unknown GR_RENDERER='${GR_RENDERER}' (expected vulkan or gl)")
endif()
set(GXM_BACKEND_SOURCES gxm_vk_core.cpp gxm_vk_draw.cpp)
set(GXM_BACKEND_DEFS VK_NO_PROTOTYPES GR_RENDERER_VULKAN=1)
set(GXM_BACKEND_INCLUDES ${GXM_TP}/volk ${GXM_TP}/Vulkan-Headers/include)
set(GXM_BACKEND_LIBS ${GXM_TP}/volk/volk.c)

add_library(rt_gxm STATIC
  gxm_api.cpp gxm_display.cpp gxm_gxp.cpp gxm_tex.cpp gxm_pvrtc.c ${GXM_BACKEND_SOURCES}
  ${GXM_BACKEND_LIBS})
target_compile_features(rt_gxm PRIVATE cxx_std_17)
set_target_properties(rt_gxm PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_include_directories(rt_gxm PUBLIC ${GXM_PORT_ROOT}/runtime ${GXM_DIR}
  PUBLIC ${GXM_BACKEND_INCLUDES})
target_compile_definitions(rt_gxm PRIVATE ${GXM_BACKEND_DEFS} GXM_DEFAULT_SHADER_DIR="${GXM_PORT_ROOT}/shadertool/out")
if(MSVC)
else()
  target_compile_options(rt_gxm PRIVATE -O2 -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable -Wno-missing-field-initializers -Wno-sign-compare -fno-strict-aliasing)
endif()
find_package(Threads REQUIRED)
target_link_libraries(rt_gxm PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
add_library(gr_gxm ALIAS rt_gxm)   # name requested in the original task
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR AND EXISTS ${GXM_DIR}/test/CMakeLists.txt)
  add_subdirectory(test)
endif()
