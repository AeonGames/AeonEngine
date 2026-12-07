# Cook individual stages and their backend-specific reflection.
set(SHADER_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(SHADER_OUTPUT_DIR ${CMAKE_SOURCE_DIR}/game/shaders)
set(SURFACE_OUTPUT_DIR ${SHADER_OUTPUT_DIR}/surfaces)

find_program(GLSLANG_VALIDATOR_EXECUTABLE NAMES glslangValidator glslang
             HINTS "$ENV{VULKAN_SDK}/Bin" "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/glslang"
             REQUIRED)

if(TARGET worldeditor)
    configure_file("${CMAKE_SOURCE_DIR}/tools/worldeditor/MaterialGraphCookConfig.h.in"
                   "${CMAKE_BINARY_DIR}/tools/worldeditor/MaterialGraphCookConfig.h" @ONLY)
endif()

set(surface_vertex "${SHADER_SOURCE_DIR}/static_mesh.vert")
set(vertex_artifact "${SURFACE_OUTPUT_DIR}/mesh.vert")
add_custom_command(
    OUTPUT "${vertex_artifact}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${SURFACE_OUTPUT_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy "${surface_vertex}" "${vertex_artifact}"
    DEPENDS "${surface_vertex}"
    VERBATIM
)
set(SHADER_ARTIFACTS "${vertex_artifact}")

if(BUILD_METAL_RENDERER)
    function(add_metal_shader_stage source stage)
        get_filename_component(name "${source}" NAME)
        set(msl "${source}.metal")
        set(interface "${source}.interface")
        add_custom_command(
            OUTPUT "${msl}" "${interface}"
            COMMAND $<TARGET_FILE:metal-shader-tool>
                    --stage "${stage}" --input "${source}" --output "${msl}" --interface "${interface}"
                    --work-dir "${CMAKE_CURRENT_BINARY_DIR}/stage-metal/${name}"
                    --glslang "${GLSLANG_VALIDATOR_EXECUTABLE}"
                    --spirv-cross "${SPIRV_CROSS_EXECUTABLE}"
                    --metal-compiler "${METAL_COMPILER_EXECUTABLE}"
                    --sdk-root "${METAL_SDK_ROOT}"
            DEPENDS metal-shader-tool "${source}"
            COMMENT "Compiling Metal shader stage ${name}"
            VERBATIM
        )
        set(SHADER_ARTIFACTS ${SHADER_ARTIFACTS} "${msl}" "${interface}" PARENT_SCOPE)
    endfunction()
    add_metal_shader_stage("${vertex_artifact}" vert)
endif()

function(add_surface_shader name)
    if(NOT name MATCHES "^[a-z][a-z0-9_]*$")
        message(FATAL_ERROR "Invalid surface shader name '${name}'")
    endif()
    set(template "${SHADER_SOURCE_DIR}/clustered_lit.frag")
    set(stock "${SHADER_SOURCE_DIR}/pbr_surface.glsl")
    set(hook "")
    if(ARGC EQUAL 2)
        get_filename_component(hook "${ARGV1}" ABSOLUTE BASE_DIR "${SHADER_SOURCE_DIR}")
    endif()
    set(fragment "${SURFACE_OUTPUT_DIR}/${name}.frag")
    add_custom_command(
        OUTPUT "${fragment}"
        COMMAND ${CMAKE_COMMAND}
                "-DTEMPLATE=${template}" "-DSTOCK=${stock}" "-DHOOK=${hook}"
                "-DVERTEX=${surface_vertex}" "-DOUTPUT=${fragment}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/surfaces/${name}"
                "-DVALIDATOR=${GLSLANG_VALIDATOR_EXECUTABLE}"
                "-DVALIDATE_OPENGL=${BUILD_OPENGL_RENDERER}"
                "-DVALIDATE_VULKAN=${BUILD_VULKAN_RENDERER}"
                "-DVALIDATE_METAL=${BUILD_METAL_RENDERER}"
                -P "${SHADER_SOURCE_DIR}/ComposeSurface.cmake"
        DEPENDS "${SHADER_SOURCE_DIR}/ComposeSurface.cmake"
                "${template}" "${stock}" "${hook}" "${vertex_artifact}" "${GLSLANG_VALIDATOR_EXECUTABLE}"
        COMMENT "Composing and validating surface shader ${name}"
        VERBATIM
    )
    list(APPEND SHADER_ARTIFACTS "${fragment}")
    if(BUILD_METAL_RENDERER)
        add_metal_shader_stage("${fragment}" frag)
    endif()
    set(SHADER_ARTIFACTS ${SHADER_ARTIFACTS} PARENT_SCOPE)
endfunction()

add_surface_shader(pbr)
add_surface_shader(striped_paint striped_paint.glsl)

set(graph_source "${SHADER_SOURCE_DIR}/paint_graph.txt")
set(graph_hook "${CMAKE_CURRENT_BINARY_DIR}/graphs/paint_graph.glsl")
add_custom_command(
    OUTPUT "${graph_hook}"
    COMMAND $<TARGET_FILE:aeontool> material-graph "${graph_source}" "${graph_hook}"
    DEPENDS aeontool "${graph_source}"
    COMMENT "Compiling material graph paint_graph"
    VERBATIM
)
add_surface_shader(paint_graph "${graph_hook}")

set(BUILTIN_SHADER_STAGES
    lighting.0.comp lighting.1.comp skinning.comp hiz_build.comp cull.comp
    cluster_mark.vert cluster_mark.frag shadow_depth.vert shadow_depth.frag
    point_shadow_depth.vert point_shadow_depth.geom point_shadow_depth_mv.vert point_shadow_depth.frag
    skybox.vert skybox.frag tonemap.vert tonemap.frag
    solid_color.vert solid_color.frag debug_grid.vert debug_grid.frag
    editor_grid.vert editor_grid.frag bindless_unlit.frag
    simple_phong.vert simple_phong.frag plain_red.vert plain_red.frag
    noop_compute.comp cluster_build.comp light_cull.comp
)
foreach(stage IN LISTS BUILTIN_SHADER_STAGES)
    set(source "${SHADER_SOURCE_DIR}/${stage}")
    set(artifact "${SHADER_OUTPUT_DIR}/builtin/${stage}")
    add_custom_command(
        OUTPUT "${artifact}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_OUTPUT_DIR}/builtin"
        COMMAND ${CMAKE_COMMAND} -E copy "${source}" "${artifact}"
        DEPENDS "${source}"
        VERBATIM
    )
    list(APPEND SHADER_ARTIFACTS "${artifact}")
    if(BUILD_METAL_RENDERER AND NOT stage MATCHES "^point_shadow_depth\\.(vert|geom)$")
        get_filename_component(extension "${stage}" LAST_EXT)
        string(SUBSTRING "${extension}" 1 -1 kind)
        add_metal_shader_stage("${artifact}" "${kind}")
    endif()
endforeach()

add_custom_target(shader-pipelines DEPENDS ${SHADER_ARTIFACTS})
