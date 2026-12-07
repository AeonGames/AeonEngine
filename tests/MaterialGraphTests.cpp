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
#include "aeongames/MaterialGraph.hpp"
#include "aeongames/Material.hpp"
#include "aeongames/Model.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ProtoBufHelpers.hpp"
#include "material_graph.pb.h"

namespace AeonGames
{
    namespace
    {
        MaterialGraphMsg ExampleGraph()
        {
            return LoadProtoBufObject<MaterialGraphMsg> ( "assets/shadercode/paint_graph.txt", "AEONMGR"_mgk );
        }

        void ExpectGraphError ( const MaterialGraphMsg& aGraph, std::string_view aContext )
        {
            try
            {
                CompileMaterialGraph ( aGraph );
                ADD_FAILURE() << "Accepted an invalid material graph";
            }
            catch ( const std::runtime_error& error )
            {
                EXPECT_NE ( std::string_view {error.what() }.find ( aContext ), std::string_view::npos ) << error.what();
            }
        }
    }

    TEST ( MaterialGraphTests, RoundTripAndReorderingPreserveReachableHook )
    {
        auto graph = ExampleGraph();
        auto* unused = graph.add_node();
        unused->set_id ( 90 );
        unused->set_type ( "texture_sample" );
        unused->mutable_position()->set_x ( 320.5 );
        unused->mutable_position()->set_y ( -18.0 );
        MaterialGraphMsg round_trip;
        ASSERT_TRUE ( round_trip.ParseFromString ( graph.SerializeAsString() ) );
        EXPECT_EQ ( round_trip.node ( 4 ).position().x(), 320.5 );
        EXPECT_EQ ( round_trip.node ( 4 ).position().y(), -18.0 );
        round_trip.mutable_node ( 4 )->clear_position();
        round_trip.mutable_node()->SwapElements ( 0, 4 );
        round_trip.mutable_link()->SwapElements ( 0, 2 );
        const std::string source = CompileMaterialGraph ( graph );
        EXPECT_EQ ( source, CompileMaterialGraph ( round_trip ) );
        EXPECT_EQ ( source.find ( "node_90" ), std::string::npos );
        const auto sample = source.find ( "vec3 node_10_color" );
        const auto multiply = source.find ( "vec3 node_20_color" );
        const auto surface = source.find ( "Surface node_30_surface" );
        EXPECT_LT ( sample, multiply );
        EXPECT_LT ( multiply, surface );
        EXPECT_LT ( surface, source.find ( "return node_30_surface" ) );
    }

    TEST ( MaterialGraphTests, InvalidLinksIdentifyTheirNodeAndPort )
    {
        auto graph = ExampleGraph();
        graph.mutable_link ( 0 )->mutable_source()->set_port ( "value" );
        ExpectGraphError ( graph, "node 20 (multiply): type mismatch on input 'color'" );
        graph.mutable_link ( 0 )->mutable_source()->set_port ( "missing" );
        ExpectGraphError ( graph, "node 10 (texture_sample): unknown port 'missing'" );
        graph.mutable_link()->DeleteSubrange ( 0, 1 );
        ExpectGraphError ( graph, "node 20 (multiply): missing required input 'color'" );
    }

    TEST ( MaterialGraphTests, DetectsCyclesOutsideTheOutputSubgraph )
    {
        auto graph = ExampleGraph();
        graph.mutable_link ( 0 )->mutable_source()->set_node ( 20 );
        graph.mutable_link()->DeleteSubrange ( 1, 1 );
        ExpectGraphError ( graph, "node 20 (multiply): cycle through input 'color'" );
    }

    TEST ( MaterialGraphTests, SampleMaterialsShareTheCookedGraphPipeline )
    {
        Model copper, blue;
        copper.LoadFromFile ( "models/graph_copper_sign.txt" );
        blue.LoadFromFile ( "models/graph_blue_sign.txt" );
        const auto& copper_assembly = copper.GetAssemblies().at ( 0 );
        const auto& blue_assembly = blue.GetAssemblies().at ( 0 );
        const auto* pipeline = std::get<1> ( copper_assembly ).Cast<Pipeline>();
        ASSERT_NE ( pipeline, nullptr );
        EXPECT_EQ ( pipeline, std::get<1> ( blue_assembly ).Cast<Pipeline>() );
        const auto* copper_material = std::get<2> ( copper_assembly ).Cast<Material>();
        const auto* blue_material = std::get<2> ( blue_assembly ).Cast<Material>();
        ASSERT_NE ( copper_material, nullptr );
        ASSERT_NE ( blue_material, nullptr );
        EXPECT_NE ( copper_material->GetUniformBuffer(), blue_material->GetUniformBuffer() );
        EXPECT_NE ( pipeline->GetShaderCode ( FRAG, "OpenGL" ).find ( "node_20_color" ), std::string_view::npos );
#ifdef AEON_TEST_HAVE_METAL
        EXPECT_NE ( pipeline->GetShaderInterface ( FRAG, "Metal" ), nullptr );
#endif
    }
}
