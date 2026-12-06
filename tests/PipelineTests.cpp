/*
Copyright (C) 2026 Rodrigo Jose Hernandez Cordoba

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
*/

#include <stdexcept>
#include "gtest/gtest.h"
#include "aeongames/Material.hpp"
#include "aeongames/Model.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ResourceCache.hpp"
#include "material.pb.h"
#include "model.pb.h"

namespace AeonGames
{
    TEST ( PipelineTests, BuiltinPointShadowSelectsBackendStages )
    {
        Pipeline pipeline;
        pipeline.LoadBuiltin ( BuiltinProgram::POINT_SHADOW );
        ASSERT_NE ( pipeline.GetShaderCode ( VERT, "Vulkan" ).find ( "[gl_ViewIndex]" ), std::string_view::npos );
        EXPECT_EQ ( pipeline.GetShaderCode ( VERT, "OpenGL" ).find ( "[gl_ViewIndex]" ), std::string_view::npos );
        EXPECT_FALSE ( pipeline.GetShaderCode ( GEOM, "OpenGL" ).empty() );
        EXPECT_TRUE ( pipeline.GetShaderCode ( GEOM, "Vulkan" ).empty() );
        EXPECT_TRUE ( pipeline.GetShaderCode ( GEOM, "Metal" ).empty() );
#ifdef AEON_TEST_HAVE_METAL
        EXPECT_NE ( pipeline.GetShaderCode ( VERT, "Metal" ).find ( "[[render_target_array_index]]" ), std::string_view::npos );
        ASSERT_NE ( pipeline.GetShaderInterface ( VERT, "Metal" ), nullptr );
#endif
    }

    TEST ( PipelineTests, BuiltinReloadDoesNotKeepPreviousStagesOrTopology )
    {
        Pipeline pipeline;
        pipeline.LoadBuiltin ( BuiltinProgram::EDITOR_GRID );
        EXPECT_EQ ( pipeline.GetTopologyClass(), Pipeline::TOPOLOGY_CLASS_LINE );
        pipeline.LoadBuiltin ( BuiltinProgram::LIGHTING );
        EXPECT_TRUE ( pipeline.GetShaderCode ( VERT ).empty() );
        EXPECT_EQ ( pipeline.GetComputeStageCount(), 2u );
#ifdef AEON_TEST_HAVE_METAL
        const auto* first = pipeline.GetShaderInterface ( COMP, "Metal", 0 );
        const auto* second = pipeline.GetShaderInterface ( COMP, "Metal", 1 );
        ASSERT_NE ( first, nullptr );
        ASSERT_NE ( second, nullptr );
        EXPECT_NE ( first, second );
        EXPECT_EQ ( first->stage, COMP );
        EXPECT_EQ ( second->stage, COMP );
#endif
        pipeline.LoadSurface ( "pbr" );
        EXPECT_EQ ( pipeline.GetTopologyClass(), Pipeline::TOPOLOGY_CLASS_TRIANGLE );
        EXPECT_EQ ( pipeline.GetComputeStageCount(), 0u );
    }

    TEST ( SurfaceShaderTests, SharesCookedPipelineAcrossMaterialInstances )
    {
        MaterialMsg paint;
        paint.set_surface_shader ( "striped_paint" );
        auto* tint = paint.add_property();
        tint->set_name ( "BaseColorFactor" );
        tint->mutable_vector4()->set_x ( 0.75f );
        const ResourceId second { "Material", "surface-test/second" };
        auto second_material = std::make_unique<Material>();
        second_material->LoadFromPBMsg ( paint );
        StoreResource ( second.GetPath(), UniqueAnyPtr {std::move ( second_material ) } );

        ModelMsg description;
        description.add_assembly()->mutable_material()->set_path ( "materials/striped_paint.txt" );
        description.add_assembly()->mutable_material()->set_path ( second.GetPathString() );
        description.add_assembly();
        Model model;
        model.LoadFromPBMsg ( description );
        ASSERT_EQ ( model.GetAssemblies().size(), 3u );
        const auto& assemblies = model.GetAssemblies();
        const Pipeline* custom = std::get<1> ( assemblies[0] ).Cast<Pipeline>();
        const Pipeline* stock = std::get<1> ( assemblies[2] ).Cast<Pipeline>();
        ASSERT_NE ( custom, nullptr );
        ASSERT_NE ( stock, nullptr );
        EXPECT_EQ ( custom, std::get<1> ( assemblies[1] ).Cast<Pipeline>() );
        EXPECT_EQ ( custom->GetBlendState().enabled, PipelineToggle::DISABLED );
        EXPECT_EQ ( custom->GetShaderCode ( VERT, "OpenGL" ), stock->GetShaderCode ( VERT, "OpenGL" ) );
        EXPECT_NE ( custom->GetShaderCode ( FRAG, "OpenGL" ), stock->GetShaderCode ( FRAG, "OpenGL" ) );
        second.Dispose();
    }

    TEST ( SurfaceShaderTests, RejectsInvalidOrMissingSelection )
    {
        MaterialMsg description;
        description.set_surface_shader ( "../pbr" );
        Material invalid;
        EXPECT_THROW ( invalid.LoadFromPBMsg ( description ), std::runtime_error );

        description.set_surface_shader ( "missing_surface_program" );
        const ResourceId material { "Material", "surface-test/missing" };
        auto instance = std::make_unique<Material>();
        instance->LoadFromPBMsg ( description );
        StoreResource ( material.GetPath(), UniqueAnyPtr {std::move ( instance ) } );
        ModelMsg model_description;
        model_description.add_assembly()->mutable_material()->set_path ( material.GetPathString() );
        Model model;
        EXPECT_THROW ( model.LoadFromPBMsg ( model_description ), std::runtime_error );
        material.Dispose();
    }
}
