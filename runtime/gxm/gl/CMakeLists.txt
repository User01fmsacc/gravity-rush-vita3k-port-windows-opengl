# runtime/gxm/gl - standalone OpenGL 4.4+ capability/core test (plan.md Phase 3).
# Builds without the game, the Vulkan backend, or generated code:
#   cmake -S . -B build-gl -G Ninja -DGR_BUILD_DESKTOP=OFF -DGR_ENABLE_GXM=OFF \
#         -DGR_BUILD_GL_TEST=ON
#   cmake --build build-gl --target gxm_gl_test
get_filename_component(GXM_PORT_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../.. ABSOLUTE)

add_executable(gxm_gl_test gl_api.cpp gl_test.cpp)
target_compile_features(gxm_gl_test PRIVATE cxx_std_17)
set_target_properties(gxm_gl_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if(MSVC)
else()
  target_compile_options(gxm_gl_test PRIVATE -O2 -Wall -Wno-unused-function -Wno-unused-parameter)
endif()

if(WIN32)
  set(SDL2_ROOT ${GXM_PORT_ROOT}/third_party/SDL2-2.32.10/x86_64-w64-mingw32)
  target_include_directories(gxm_gl_test PRIVATE ${SDL2_ROOT}/include/SDL2)
  target_link_libraries(gxm_gl_test PRIVATE ${SDL2_ROOT}/lib/libSDL2.dll.a)
  target_link_libraries(gxm_gl_test PRIVATE -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
  add_custom_command(TARGET gxm_gl_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL2_ROOT}/bin/SDL2.dll $<TARGET_FILE_DIR:gxm_gl_test>)
elseif(APPLE)
  find_package(SDL2 2.32 CONFIG REQUIRED)
  target_link_libraries(gxm_gl_test PRIVATE SDL2::SDL2)
else()
  message(FATAL_ERROR "gxm_gl_test currently supports Windows and macOS only")
endif()

# ---- backend seam test: real gxm_gl_* objects, stubbed textures/platform ----
if(GR_BUILD_GL_SEAM_TEST)
  if(NOT EXISTS "${GXM_PORT_ROOT}/third_party/Vulkan-Headers/include/vulkan/vulkan_core.h")
    message(FATAL_ERROR "GR_BUILD_GL_SEAM_TEST needs third_party/Vulkan-Headers (types only)")
  endif()
  add_executable(gxm_gl_seam_test gl_api.cpp gxm_gl_core.cpp gxm_gl_draw.cpp gl_seam_test.cpp)
  target_compile_features(gxm_gl_seam_test PRIVATE cxx_std_17)
  set_target_properties(gxm_gl_seam_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  target_include_directories(gxm_gl_seam_test PRIVATE
    ${GXM_PORT_ROOT}/runtime ${GXM_PORT_ROOT}/runtime/gxm
    ${GXM_PORT_ROOT}/third_party/Vulkan-Headers/include)
  target_compile_definitions(gxm_gl_seam_test PRIVATE GR_RENDERER_GL=1 VK_NO_PROTOTYPES)
  if(MSVC)
  else()
    target_compile_options(gxm_gl_seam_test PRIVATE -O2 -Wall -Wno-unused-function -Wno-unused-parameter)
  endif()
  if(WIN32)
    target_include_directories(gxm_gl_seam_test PRIVATE ${SDL2_ROOT}/include/SDL2)
    target_link_libraries(gxm_gl_seam_test PRIVATE ${SDL2_ROOT}/lib/libSDL2.dll.a)
    target_link_libraries(gxm_gl_seam_test PRIVATE -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    add_custom_command(TARGET gxm_gl_seam_test POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL2_ROOT}/bin/SDL2.dll $<TARGET_FILE_DIR:gxm_gl_seam_test>)
  elseif(APPLE)
    target_link_libraries(gxm_gl_seam_test PRIVATE SDL2::SDL2)
  else()
    message(FATAL_ERROR "gxm_gl_seam_test currently supports Windows and macOS only")
  endif()
endif()
