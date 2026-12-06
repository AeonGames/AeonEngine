# Generates the .txt pipeline files under game/shaders/ from the shader
# source files (.vert/.frag/...) checked in under this directory.
#
# Each pipeline is declared with explicit per-stage source files so that
# several pipelines can share a single fragment (or vertex) shader without
# having to duplicate the file on disk.
#
# Entry format: "<pipeline-name>|<stage>=<file>|<stage>=<file>|..."
# Supported stages: vert, frag, comp, tesc, tese, geom.
# A field may also be "topology=<CLASS>" to set the pipeline topology class
# (a PipelineMsg::TopologyClass enum name, e.g. TRIANGLE or LINE).
#
# To regenerate the pipeline .txt files, build the `shader-pipelines`
# target (e.g. `make shader-pipelines`).

set(SHADER_SOURCE_DIR   ${CMAKE_CURRENT_SOURCE_DIR})
set(PIPELINE_OUTPUT_DIR ${CMAKE_SOURCE_DIR}/game/shaders)
set(SURFACE_OUTPUT_DIR  ${PIPELINE_OUTPUT_DIR}/surfaces)

find_program(GLSLANG_VALIDATOR_EXECUTABLE NAMES glslangValidator glslang
             HINTS "$ENV{VULKAN_SDK}/Bin" "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/glslang"
             REQUIRED)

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
        set(hook "${SHADER_SOURCE_DIR}/${ARGV1}")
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

set(BUILTIN_SHADER_STAGES
    lighting.0.comp lighting.1.comp skinning.comp hiz_build.comp cull.comp
    cluster_mark.vert cluster_mark.frag shadow_depth.vert shadow_depth.frag
    point_shadow_depth.vert point_shadow_depth.geom point_shadow_depth_mv.vert point_shadow_depth.frag
    skybox.vert skybox.frag tonemap.vert tonemap.frag
)
foreach(stage IN LISTS BUILTIN_SHADER_STAGES)
    set(source "${SHADER_SOURCE_DIR}/${stage}")
    set(artifact "${PIPELINE_OUTPUT_DIR}/builtin/${stage}")
    add_custom_command(
        OUTPUT "${artifact}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PIPELINE_OUTPUT_DIR}/builtin"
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

set(PIPELINES
    "clustered_phong|vert=static_mesh.vert|frag=${SURFACE_OUTPUT_DIR}/pbr.frag"
    "bindless_unlit|vert=static_mesh.vert|frag=bindless_unlit.frag"
    "cluster_build|comp=cluster_build.comp"
    "light_cull|comp=light_cull.comp"
    "cull|comp=cull.comp"
    "hiz_build|comp=hiz_build.comp"
    "cluster_mark|vert=cluster_mark.vert|frag=cluster_mark.frag"
    "cluster_mark_comp|comp=cluster_mark_comp.comp"
    "lighting|comp=lighting.0.comp|comp=lighting.1.comp"
    "skinning|comp=skinning.comp"
    "shadow_depth|vert=shadow_depth.vert|frag=shadow_depth.frag"
    "point_shadow_depth|vert=point_shadow_depth.vert|geom=point_shadow_depth.geom|frag=point_shadow_depth.frag|Vulkan,Metal:vert=point_shadow_depth_mv.vert|Vulkan,Metal:geom"
    # Fullscreen HDR resolve: exposure + ACES tone map + sRGB encode from the
    # off-screen linear HDR target to the swapchain.
    "tonemap|vert=tonemap.vert|frag=tonemap.frag|topology=TRIANGLE"
    # Equirectangular HDR environment drawn behind the scene as a skybox.
    "skybox|vert=skybox.vert|frag=skybox.frag|topology=TRIANGLE"
    # Engine debug + example pipelines (sources recovered from the previously
    # hand-committed game/shaders/*.txt, now generated like every other pipeline).
    "debug_grid|vert=debug_grid.vert|frag=debug_grid.frag|topology=TRIANGLE"
    "solid_color|vert=solid_color.vert|frag=solid_color.frag|topology=LINE"
    "simple_phong|vert=simple_phong.vert|frag=simple_phong.frag"
    "plain_red|vert=plain_red.vert|frag=plain_red.frag"
    "noop_compute|comp=noop_compute.comp"
)

set(GENERATED_PIPELINES)
foreach(entry IN LISTS PIPELINES)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 name)
    list(LENGTH parts parts_len)

    set(stage_args)
    set(stage_deps)
    math(EXPR last_index "${parts_len} - 1")
    foreach(i RANGE 1 ${last_index})
        list(GET parts ${i} pair)
        # Each field is one of:
        #   stage=file            default variant (all renderers)
        #   Set:stage=file        variant for the renderer set Set (comma list)
        #   Set:stage             disable the stage for the renderer set Set
        #   topology=CLASS        pipeline topology class (e.g. TRIANGLE, LINE)
        # Set uses ',' to list renderers ('|' is the entry field separator).
        if(pair MATCHES "^topology=(.+)$")
            list(APPEND stage_args --topology ${CMAKE_MATCH_1})
        elseif(pair MATCHES "^([^=]+)=(.+)$")
            set(lhs "${CMAKE_MATCH_1}")
            set(file_path "${CMAKE_MATCH_2}")
            if(NOT IS_ABSOLUTE "${file_path}")
                set(file_path "${SHADER_SOURCE_DIR}/${file_path}")
            endif()
            if(lhs MATCHES "^([^:]+):([A-Za-z]+)$")
                list(APPEND stage_args --variant ${CMAKE_MATCH_2} ${CMAKE_MATCH_1} ${file_path})
            else()
                list(APPEND stage_args --${lhs} ${file_path})
            endif()
            list(APPEND stage_deps ${file_path})
        elseif(pair MATCHES "^([^:]+):([A-Za-z]+)$")
            list(APPEND stage_args --disable ${CMAKE_MATCH_2} ${CMAKE_MATCH_1})
        else()
            message(FATAL_ERROR "Invalid pipeline stage spec '${pair}' in pipeline '${name}'")
        endif()
    endforeach()

    set(out_file ${PIPELINE_OUTPUT_DIR}/${name}.txt)
    if(BUILD_METAL_RENDERER)
        set(base_file ${CMAKE_CURRENT_BINARY_DIR}/metal-base/${name}.txt)
        set(metal_work_dir ${CMAKE_CURRENT_BINARY_DIR}/metal/${name})
        add_custom_command(
            OUTPUT  ${base_file}
            COMMAND $<TARGET_FILE:aeontool> pipeline
                    ${stage_args}
                    -o ${base_file}
            DEPENDS aeontool ${stage_deps}
            COMMENT "Packing base pipeline ${name}.txt"
            VERBATIM
        )
        add_custom_command(
            OUTPUT  ${out_file}
            COMMAND $<TARGET_FILE:metal-shader-tool>
                    --input ${base_file}
                    --output ${out_file}
                    --work-dir ${metal_work_dir}
                    --glslang ${GLSLANG_VALIDATOR_EXECUTABLE}
                    --spirv-cross ${SPIRV_CROSS_EXECUTABLE}
                    --metal-compiler ${METAL_COMPILER_EXECUTABLE}
                    --sdk-root ${METAL_SDK_ROOT}
            DEPENDS metal-shader-tool ${base_file}
            COMMENT "Generating Metal variants for ${name}.txt"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT  ${out_file}
            COMMAND $<TARGET_FILE:aeontool> pipeline
                    ${stage_args}
                    -o ${out_file}
            DEPENDS aeontool ${stage_deps}
            COMMENT "Packing pipeline ${name}.txt"
            VERBATIM
        )
    endif()
    list(APPEND GENERATED_PIPELINES ${out_file})
endforeach()

# Packed binary (.pln) forms of a subset of the generated pipelines. The engine
# loads the .txt at runtime; the .pln are produced for tooling/parity only.
#
# Each .pln conversion is attached to the same shader-pipelines target as the
# .txt it reads (the target is declared below, after this loop). Keeping the
# packing and the conversion in one target is what makes a parallel clean build
# correct: the Make generator then emits both rules in a single build.make, where
# each .pln depends on its .txt as a plain file prerequisite, so the packing
# always runs before the matching conversion at any -j. When the .pln lived in a
# separate target the .txt became a cross-target dependency, ordered only at the
# target level; a high-parallelism clean build could outrun that ordering and try
# to convert a not-yet-packed pipeline ("File .../<name>.txt Not Found").
set(PIPELINE_BINARY_NAMES
    simple_phong plain_red noop_compute cluster_build
    light_cull cluster_mark lighting skinning)
set(PIPELINE_BINARIES)
foreach(name IN LISTS PIPELINE_BINARY_NAMES)
    add_custom_command(
        OUTPUT  ${PIPELINE_OUTPUT_DIR}/${name}.pln
        COMMAND $<TARGET_FILE:aeontool> convert
                -i ${PIPELINE_OUTPUT_DIR}/${name}.txt
                -o ${PIPELINE_OUTPUT_DIR}/${name}.pln
        DEPENDS ${PIPELINE_OUTPUT_DIR}/${name}.txt aeontool ProtoBufClasses
        COMMENT "Converting game/shaders/${name}.txt"
        VERBATIM
    )
    list(APPEND PIPELINE_BINARIES ${PIPELINE_OUTPUT_DIR}/${name}.pln)
endforeach()

# One target owns every generated pipeline artifact: all the .txt (including the
# runtime-only ones with no .pln) and the .pln binaries. Building it on a fresh
# checkout brings the whole game/shaders/ tree up to date.
add_custom_target(shader-pipelines
    DEPENDS ${GENERATED_PIPELINES} ${PIPELINE_BINARIES} ${SHADER_ARTIFACTS}
    SOURCES ${GENERATED_PIPELINES} ${SHADER_ARTIFACTS}
    COMMENT "Generating shader stages and legacy pipeline files"
)
