# Copyright (C) 2016-2018,2025,2026 Rodrigo Jose Hernandez Cordoba
#
# Licensed under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License. You may obtain a copy of
# the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations under
# the License.

include_directories(${GTEST_INCLUDE_DIR}
                    ${CMAKE_SOURCE_DIR}/include
                    ${CMAKE_SOURCE_DIR}/engine/include
                    ${CMAKE_SOURCE_DIR}/engine/images/hdr
                    ${CMAKE_CURRENT_BINARY_DIR}
                    ${PROTOBUF_INCLUDE_DIR}
                    ${ZLIB_INCLUDE_DIR}
                    ${CMAKE_BINARY_DIR}/engine
                    ${CMAKE_BINARY_DIR}/proto)
set(TESTED_SRCS
    ${CMAKE_SOURCE_DIR}/engine/include/Decoder.h
    ${CMAKE_SOURCE_DIR}/include/aeongames/DependencyMap.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/Scene.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/CRC.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/KeyCode.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/Quaternion.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/Package.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/ResourceCache.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/Archive.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/Container.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/Database.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/DatabaseSchema.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/CharacterLibrary.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/UserPath.hpp
    ${CMAKE_SOURCE_DIR}/include/aeongames/UniqueAnyPtr.hpp)
set(TEST_SRCS
    Main.cpp
    RenderTestWindow.h
    AABBTests.cpp
    FrustumTests.cpp
    ArchiveTests.cpp
    ContainerTests.cpp
    DecoderTests.cpp
    DependencyMapTests.cpp
    CRCTests.cpp
    KeyCodeTests.cpp
    DesktopInputTests.cpp
    DatabaseTests.cpp
    DatabaseSchemaTests.cpp
    CharacterLibraryTests.cpp
    SceneTests.cpp
    MatrixTests.cpp
    TransformTests.cpp
    QuaternionTests.cpp
    PackageTests.cpp
    ResourceCacheTests.cpp
    ResourceIdTests.cpp
    UniqueAnyPtrTests.cpp
    CollisionTests.cpp
    ComputeTests.cpp
    ReadbackTests.cpp
    RendererParityTests.cpp
    SkinnedDrawTests.cpp
    PipelineTests.cpp
    MaterialGraphTests.cpp
    SamplerTests.cpp
    MeshLayoutTests.cpp
    ShadowSettingsTests.cpp
    OctreeTests.cpp
    HdrDecoderTests.cpp
    CubePrefilterTests.cpp
    ${CMAKE_SOURCE_DIR}/engine/images/hdr/RadianceImage.cpp)

if(APPLE)
  list(APPEND TEST_SRCS RenderTestWindowMac.mm)
  set_source_files_properties(RenderTestWindowMac.mm
                              PROPERTIES
                                COMPILE_FLAGS "-fobjc-arc"
                                SKIP_PRECOMPILE_HEADERS ON)
endif()

source_group("Tested" FILES ${TESTED_SRCS})
source_group("Tests" FILES ${TEST_SRCS})

add_executable(unit-tests ${TEST_SRCS} ${TESTED_SRCS})
add_dependencies(unit-tests DesktopInput AeonEngineComponents)
if(TARGET SideKick)
  find_package(assimp CONFIG REQUIRED)
  find_package(LibArchive REQUIRED)
  target_sources(unit-tests PRIVATE SideKickTests.cpp)
  target_include_directories(unit-tests PRIVATE ${LibArchive_INCLUDE_DIRS})
  target_link_libraries(unit-tests assimp::assimp ${LibArchive_LIBRARIES})
  add_dependencies(unit-tests SideKick)
  if(TARGET PngImage)
    add_dependencies(unit-tests PngImage)
  endif()
endif()
if(TARGET SQLiteDatabase)
  add_dependencies(unit-tests SQLiteDatabase)
endif()

if(GTEST_LIBRARY AND GTEST_LIBRARY_DEBUG)
  set(GTEST_LIBRARIES optimized ${GTEST_LIBRARY} debug ${GTEST_LIBRARY_DEBUG})
else()
  if(GTEST_LIBRARY_DEBUG)
    set(GTEST_LIBRARIES ${GTEST_LIBRARY_DEBUG})
  endif()
  if(GTEST_LIBRARY)
    set(GTEST_LIBRARIES ${GTEST_LIBRARY})
  endif()
endif()

if(GMOCK_LIBRARY AND GMOCK_LIBRARY_DEBUG)
  set(GMOCK_LIBRARIES optimized ${GMOCK_LIBRARY} debug ${GMOCK_LIBRARY_DEBUG})
else()
  if(GMOCK_LIBRARY_DEBUG)
    set(GMOCK_LIBRARIES ${GMOCK_LIBRARY_DEBUG})
  endif()
  if(GMOCK_LIBRARY)
    set(GMOCK_LIBRARIES ${GMOCK_LIBRARY})
  endif()
endif()

target_link_libraries(unit-tests
                      AeonEngine
                      ProtoBufClasses
                      Threads::Threads
                      ${GTEST_LIBRARIES}
                      ${GMOCK_LIBRARIES}
                      ${ZLIB_LIBRARIES})

if(APPLE)
  target_link_libraries(unit-tests "-framework AppKit" "-framework QuartzCore")
endif()

if(BUILD_METAL_RENDERER)
  add_dependencies(unit-tests MetalRenderer)
  target_compile_definitions(unit-tests PRIVATE AEON_TEST_HAVE_METAL)
endif()
if(BUILD_OPENGL_RENDERER)
  target_compile_definitions(unit-tests PRIVATE AEON_TEST_HAVE_OPENGL)
  if(WIN32)
    target_link_libraries(unit-tests opengl32)
  endif()
endif()

if(UNIX AND NOT APPLE)
  # The GPU tests host renderer surfaces on an off-screen X11 window, created
  # with a GLX visual because the OpenGL back-end derives its framebuffer config
  # from the window's visual.
  find_package(X11 REQUIRED)
  find_package(OpenGL REQUIRED)
  target_link_libraries(unit-tests ${X11_LIBRARIES} ${OPENGL_LIBRARIES})
endif()

if(BUILD_VULKAN_RENDERER)
  # Link the Vulkan loader so the compute tests can probe for a usable Vulkan
  # driver before exercising the VulkanRenderer backend. This lets headless CI
  # runners (which ship a loader but no compatible driver) skip the GPU tests
  # gracefully instead of crashing.
  find_package(Vulkan)
  if(Vulkan_FOUND)
    target_link_libraries(unit-tests Vulkan::Vulkan)
    target_compile_definitions(unit-tests PRIVATE AEON_TEST_HAVE_VULKAN)
    if(NOT APPLE)
      target_compile_definitions(unit-tests PRIVATE AEON_TEST_HAVE_VULKAN_WINDOW)
    endif()
  endif()
endif()
if(MSVC)
  # VCPKG compiles GTest/GMock DLLs.
  set_target_properties(
    unit-tests
    PROPERTIES
      COMPILE_FLAGS
      "-DSOURCE_PATH=\"\\\"${CMAKE_SOURCE_DIR}\\\"\" -DGTEST_LINKED_AS_SHARED_LIBRARY -D_CRT_SECURE_NO_WARNINGS -wd4251 -wd4275"
    )
else()
  set_target_properties(
    unit-tests
    PROPERTIES COMPILE_FLAGS "-DSOURCE_PATH=\"\\\"${CMAKE_SOURCE_DIR}\\\"\"")
endif()
add_test(NAME unit-tests COMMAND unit-tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
