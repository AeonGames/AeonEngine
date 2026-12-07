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

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "MaterialGraphTool.h"
#include "aeongames/MaterialGraph.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ProtoBufHelpers.hpp"
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : PROTOBUF_WARNINGS )
#endif
#include "material_graph.pb.h"
#ifdef _MSC_VER
#pragma warning( pop )
#endif

namespace AeonGames
{
    int MaterialGraphTool::operator() ( int aArgc, char** aArgv )
    {
        constexpr auto kUsage = "Usage: aeontool material-graph <graph-file> <output.glsl>";
        if ( aArgc == 3 && std::string_view {aArgv[2]} == "--help" )
        {
            std::cout << kUsage << std::endl;
            return 0;
        }
        if ( aArgc != 4 )
        {
            throw std::runtime_error ( kUsage );
        }
        std::string source;
        try
        {
            MaterialGraphMsg graph;
            LoadProtoBufObject ( graph, aArgv[2], "AEONMGR"_mgk );
            source = CompileMaterialGraph ( graph );
        }
        catch ( const std::runtime_error& error )
        {
            throw std::runtime_error ( std::string {aArgv[2]} + ": " + error.what() );
        }
        const std::filesystem::path output {aArgv[3]};
        if ( output.extension() != ".glsl" )
        {
            throw std::runtime_error ( "Expected a .glsl output: " + output.string() );
        }
        if ( output.has_parent_path() )
        {
            std::filesystem::create_directories ( output.parent_path() );
        }
        std::ofstream stream ( output, std::ios::binary );
        stream << source;
        stream.close();
        if ( !stream )
        {
            throw std::runtime_error ( "Could not write material graph hook: " + output.string() );
        }
        return 0;
    }
}
