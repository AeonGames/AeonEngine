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

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include "aeongames/MaterialGraph.hpp"
#include "aeongames/ProtoBufClasses.hpp"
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
    namespace
    {
        using Node = MaterialGraphMsg::Node;
        using SocketType = MaterialSocketType;
        constexpr size_t kMaxNodes = kMaterialGraphMaxNodes;
        constexpr size_t kMaxInputs = 5;

        [[noreturn]] void NodeError ( const Node& aNode, const std::string& aError )
        {
            throw std::runtime_error ( "Material graph node " + std::to_string ( aNode.id() ) +
                                       " (" + aNode.type() + "): " + aError );
        }

        std::string PortName ( const Node& aNode, std::string_view aPort )
        {
            return "node_" + std::to_string ( aNode.id() ) + "_" + std::string {aPort};
        }

        using Inputs = std::array<std::string, kMaxInputs>;

        struct TextureSampleNode
        {
            static constexpr MaterialSocket kOutputs[] { {"color", SocketType::COLOR}, {"value", SocketType::SCALAR} };
            static constexpr MaterialNodeType kType {"texture_sample", "Texture Sample", {}, kOutputs,
                MaterialNodeType::Setting::TEXTURE_SLOT};

            static void Emit ( std::ostream& aCode, const Node& aNode, const Inputs& )
            {
                constexpr std::array<const char*, 5> samplers {"DiffuseMap", "MetallicMap", "RoughnessMap", "OcclusionMap", "EmissiveMap"};
                const auto slot = aNode.texture_slot();
                const std::string sample = PortName ( aNode, "sample" );
                aCode << "      vec4 " << sample << " = ";
                if ( slot == Node::DIFFUSE )
                {
                    aCode << "diffuse_sample;\n";
                }
                else
                {
                    aCode << "texture ( " << samplers[slot] << ", inputs.uv );\n";
                }
                const bool srgb = slot == Node::DIFFUSE || slot == Node::EMISSIVE;
                aCode << "      vec3 " << PortName ( aNode, "color" ) << " = "
                      << ( srgb ? "srgb_to_linear ( " : "" ) << sample << ".rgb" << ( srgb ? " )" : "" ) << ";\n"
                      << "      float " << PortName ( aNode, "value" ) << " = " << sample << ".r;\n";
            }
        };

        struct MultiplyNode
        {
            static constexpr MaterialSocket kInputs[] { {"color", SocketType::COLOR, true}, {"factor", SocketType::SCALAR} };
            static constexpr MaterialSocket kOutputs[] { {"color", SocketType::COLOR} };
            static constexpr MaterialNodeType kType {"multiply", "Multiply", kInputs, kOutputs,
                MaterialNodeType::Setting::FACTOR};

            static void Emit ( std::ostream& aCode, const Node& aNode, const Inputs& aInputs )
            {
                aCode << "      vec3 " << PortName ( aNode, "color" ) << " = " << aInputs[0] << " * ";
                if ( aInputs[1].empty() )
                {
                    aCode << std::scientific << std::setprecision ( 9 ) << ( aNode.has_factor() ? aNode.factor() : 1.0f );
                }
                else
                {
                    aCode << aInputs[1];
                }
                aCode << ";\n";
            }
        };

        struct PrincipledPbrNode
        {
            static constexpr MaterialSocket kInputs[]
            {
                {"base_color", SocketType::COLOR}, {"metallic", SocketType::SCALAR}, {"roughness", SocketType::SCALAR},
                {"occlusion", SocketType::SCALAR}, {"emissive", SocketType::COLOR}
            };
            static constexpr MaterialSocket kOutputs[] { {"surface", SocketType::SURFACE} };
            static constexpr MaterialNodeType kType {"principled_pbr", "Principled PBR", kInputs, kOutputs};
            static_assert ( std::size ( kInputs ) == kMaxInputs );

            static void Emit ( std::ostream& aCode, const Node& aNode, const Inputs& aInputs )
            {
                const std::string surface = PortName ( aNode, "surface" );
                aCode << "      Surface " << surface << " = evaluate_pbr_surface ( inputs, diffuse_sample );\n";
                for ( size_t index = 0; index < std::size ( kInputs ); ++index )
                {
                    if ( !aInputs[index].empty() )
                    {
                        aCode << "      " << surface << '.' << kInputs[index].id << " = ";
                        if ( kInputs[index].type == SocketType::SCALAR )
                        {
                            aCode << "clamp ( " << aInputs[index] << ", " << ( kInputs[index].id == "roughness" ? "0.045" : "0.0" ) << ", 1.0 )";
                        }
                        else
                        {
                            aCode << aInputs[index];
                            if ( kInputs[index].id == "base_color" )
                            {
                                aCode << " * BaseColorFactor.rgb";
                            }
                        }
                        aCode << ";\n";
                    }
                }
            }
        };

        struct MaterialOutputNode
        {
            static constexpr MaterialSocket kInputs[] { {"surface", SocketType::SURFACE, true} };
            static constexpr MaterialNodeType kType {"material_output", "Material Output", kInputs, {}};

            static void Emit ( std::ostream& aCode, const Node&, const Inputs& aInputs )
            {
                aCode << "      return " << aInputs[0] << ";\n";
            }
        };

        template<class... NodeTypes>
        struct NodeRegistry
        {
            static constexpr std::array kTypes {NodeTypes::kType...};
            static constexpr std::array kEmitters {NodeTypes::Emit...};
        };
        using Registry = NodeRegistry<TextureSampleNode, MultiplyNode, PrincipledPbrNode, MaterialOutputNode>;
        constexpr auto& kTypes = Registry::kTypes;

        struct Edge
        {
            size_t node{kMaxNodes};
            size_t port{};
        };

        struct NodeState
        {
            const Node* node{};
            size_t type{};
            std::array<Edge, kMaxInputs> inputs{};
        };
    }

    std::span<const MaterialNodeType> GetMaterialNodeTypes()
    {
        return kTypes;
    }

    std::string CompileMaterialGraph ( const MaterialGraphMsg& aGraph )
    {
        const auto count = static_cast<size_t> ( aGraph.node_size() );
        if ( count > kMaxNodes )
        {
            throw std::runtime_error ( "Material graph exceeds the 256 node limit" );
        }
        if ( static_cast<size_t> ( aGraph.link_size() ) > count * kMaxInputs )
        {
            throw std::runtime_error ( "Material graph has more links than input sockets" );
        }
        std::array<NodeState, kMaxNodes> nodes;
        size_t index = 0;
        for ( const auto& node : aGraph.node() )
        {
            if ( node.id() == 0 )
            {
                NodeError ( node, "ID must be nonzero" );
            }
            const auto type = std::ranges::find ( kTypes, node.type(), &MaterialNodeType::id );
            if ( type == kTypes.end() )
            {
                NodeError ( node, "unknown node type" );
            }
            if ( node.has_texture_slot() &&
                 ( type->id != TextureSampleNode::kType.id || !MaterialGraphMsg_Node_TextureSlot_IsValid ( node.texture_slot() ) ) )
            {
                NodeError ( node, "invalid texture_slot" );
            }
            if ( node.has_factor() && ( type->id != MultiplyNode::kType.id || !std::isfinite ( node.factor() ) ) )
            {
                NodeError ( node, "invalid factor" );
            }
            nodes[index++] = {&node, static_cast<size_t> ( type - kTypes.begin() ), {}};
        }
        const auto active = std::span {nodes}.first ( count );
        const auto node_id = [] ( const NodeState & aState )
        {
            return aState.node->id();
        };
        // The graph is bounded; insertion sort keeps traversal preparation non-recursive.
        for ( size_t i = 1; i < count; ++i )
        {
            const NodeState entry = nodes[i];
            size_t j = i;
            while ( j != 0 && node_id ( entry ) < node_id ( nodes[j - 1] ) )
            {
                nodes[j] = nodes[j - 1];
                --j;
            }
            nodes[j] = entry;
        }
        size_t output = kMaxNodes;
        for ( size_t i = 0; i < count; ++i )
        {
            const auto& entry = nodes[i];
            if ( i != 0 && node_id ( entry ) == node_id ( nodes[i - 1] ) )
            {
                NodeError ( *entry.node, "duplicate ID" );
            }
            if ( kTypes[entry.type].id == MaterialOutputNode::kType.id )
            {
                if ( output != kMaxNodes )
                {
                    NodeError ( *entry.node, "only one Material Output is allowed" );
                }
                output = i;
            }
        }
        if ( output == kMaxNodes )
        {
            throw std::runtime_error ( "Material graph requires a Material Output node" );
        }
        const auto find_node = [&] ( const MaterialGraphMsg::PortRef & aRef )
        {
            const auto found = std::ranges::lower_bound ( active, aRef.node(), {}, node_id );
            if ( found == active.end() || node_id ( *found ) != aRef.node() )
            {
                throw std::runtime_error ( "Material graph link references missing node " + std::to_string ( aRef.node() ) +
                                           " port '" + aRef.port() + "'" );
            }
            return static_cast<size_t> ( found - active.begin() );
        };
        const auto find_port = [] ( const Node & aNode, std::span<const MaterialSocket> aPorts, const std::string & aId )
        {
            const auto found = std::ranges::find ( aPorts, aId, &MaterialSocket::id );
            if ( found == aPorts.end() )
            {
                NodeError ( aNode, "unknown port '" + aId + "'" );
            }
            return static_cast<size_t> ( found - aPorts.begin() );
        };
        for ( const auto& link : aGraph.link() )
        {
            const size_t source = find_node ( link.source() );
            auto& target = nodes[find_node ( link.target() )];
            const auto outputs = kTypes[nodes[source].type].outputs;
            const auto inputs = kTypes[target.type].inputs;
            const size_t producer = find_port ( *nodes[source].node, outputs, link.source().port() );
            const size_t consumer = find_port ( *target.node, inputs, link.target().port() );
            if ( outputs[producer].type != inputs[consumer].type )
            {
                NodeError ( *target.node, "type mismatch on input '" + link.target().port() + "'" );
            }
            if ( target.inputs[consumer].node != kMaxNodes )
            {
                NodeError ( *target.node, "multiple links on input '" + link.target().port() + "'" );
            }
            target.inputs[consumer] = {source, producer};
        }
        for ( const auto& entry : active )
        {
            const auto inputs = kTypes[entry.type].inputs;
            for ( size_t i = 0; i < inputs.size(); ++i )
            {
                if ( inputs[i].required && entry.inputs[i].node == kMaxNodes )
                {
                    NodeError ( *entry.node, "missing required input '" + std::string {inputs[i].id} + "'" );
                }
            }
        }

        enum class Visit { UNSEEN, ACTIVE, DONE };
        struct Frame
        {
            size_t node;
            size_t next_input;
        };
        std::array<Visit, kMaxNodes> visits{};
        std::array<Frame, kMaxNodes> stack;
        std::array<size_t, kMaxNodes> order;
        size_t emitted = 0;
        const auto traverse = [&] ( size_t aRoot, bool aEmit )
        {
            size_t depth = 0;
            visits[aRoot] = Visit::ACTIVE;
            stack[depth++] = {aRoot, 0};
            while ( depth != 0 )
            {
                auto& frame = stack[depth - 1];
                const auto& entry = nodes[frame.node];
                if ( frame.next_input < kTypes[entry.type].inputs.size() )
                {
                    const size_t port = frame.next_input++;
                    const auto edge = entry.inputs[port];
                    if ( edge.node == kMaxNodes || visits[edge.node] == Visit::DONE )
                    {
                        continue;
                    }
                    if ( visits[edge.node] == Visit::ACTIVE )
                    {
                        NodeError ( *entry.node, "cycle through input '" + std::string {kTypes[entry.type].inputs[port].id} + "'" );
                    }
                    visits[edge.node] = Visit::ACTIVE;
                    stack[depth++] = {edge.node, 0};
                }
                else
                {
                    visits[frame.node] = Visit::DONE;
                    if ( aEmit )
                    {
                        order[emitted++] = frame.node;
                    }
                    --depth;
                }
            }
        };
        traverse ( output, true );
        for ( size_t i = 0; i < count; ++i )
        {
            if ( visits[i] == Visit::UNSEEN )
            {
                traverse ( i, false );
            }
        }

        std::ostringstream code;
        code.imbue ( std::locale::classic() );
        code << "Surface evaluate_surface ( SurfaceInputs inputs, vec4 diffuse_sample )\n{\n";
        for ( size_t n = 0; n < emitted; ++n )
        {
            const auto& entry = nodes[order[n]];
            Inputs inputs;
            for ( size_t i = 0; i < kTypes[entry.type].inputs.size(); ++i )
            {
                const auto edge = entry.inputs[i];
                if ( edge.node != kMaxNodes )
                {
                    const auto& source = nodes[edge.node];
                    inputs[i] = PortName ( *source.node, kTypes[source.type].outputs[edge.port].id );
                }
            }
            code << "      // Node " << entry.node->id() << " (" << kTypes[entry.type].label << ")\n";
            Registry::kEmitters[entry.type] ( code, *entry.node, inputs );
        }
        code << "}\n";
        return code.str();
    }
}
