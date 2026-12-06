/*
Copyright (C) 2016-2019,2021,2025,2026 Rodrigo Jose Hernandez Cordoba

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

#include <unordered_map>
#include "aeongames/AeonEngine.hpp"
#include "aeongames/CRC.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ProtoBufHelpers.hpp"
#include "aeongames/ResourceCache.hpp"
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : PROTOBUF_WARNINGS )
#endif
#include "pipeline.pb.h"
#include "property.pb.h"
#ifdef _MSC_VER
#pragma warning( pop )
#endif

namespace AeonGames
{
#if 0
    static const std::unordered_map<PipelineMsg_Topology, Topology> TopologyMap
    {
        {PipelineMsg_Topology::PipelineMsg_Topology_POINT_LIST, POINT_LIST},
        {PipelineMsg_Topology::PipelineMsg_Topology_LINE_STRIP, LINE_STRIP},
        {PipelineMsg_Topology::PipelineMsg_Topology_LINE_LIST, LINE_LIST},
        {PipelineMsg_Topology::PipelineMsg_Topology_TRIANGLE_STRIP, TRIANGLE_STRIP},
        {PipelineMsg_Topology::PipelineMsg_Topology_TRIANGLE_FAN, TRIANGLE_FAN},
        {PipelineMsg_Topology::PipelineMsg_Topology_TRIANGLE_LIST, TRIANGLE_LIST},
        {PipelineMsg_Topology::PipelineMsg_Topology_LINE_LIST_WITH_ADJACENCY, LINE_LIST_WITH_ADJACENCY},
        {PipelineMsg_Topology::PipelineMsg_Topology_LINE_STRIP_WITH_ADJACENCY, LINE_STRIP_WITH_ADJACENCY},
        {PipelineMsg_Topology::PipelineMsg_Topology_TRIANGLE_LIST_WITH_ADJACENCY, TRIANGLE_LIST_WITH_ADJACENCY},
        {PipelineMsg_Topology::PipelineMsg_Topology_TRIANGLE_STRIP_WITH_ADJACENCY, TRIANGLE_STRIP_WITH_ADJACENCY},
        {PipelineMsg_Topology::PipelineMsg_Topology_PATCH_LIST, PATCH_LIST},
    };

    static const std::unordered_map<UniformDescriptorMsg_Type, UniformType> UniformTypeMap
    {
        {UniformDescriptorMsg_Type::UniformDescriptorMsg_Type_SCALAR_FLOAT, SCALAR_FLOAT},
        {UniformDescriptorMsg_Type::UniformDescriptorMsg_Type_SCALAR_UINT, SCALAR_UINT},
        {UniformDescriptorMsg_Type::UniformDescriptorMsg_Type_SCALAR_INT, SCALAR_INT},
        {UniformDescriptorMsg_Type::UniformDescriptorMsg_Type_VECTOR_FLOAT_2, VECTOR_FLOAT_2},
        {UniformDescriptorMsg_Type::UniformDescriptorMsg_Type_VECTOR_FLOAT_3, VECTOR_FLOAT_3},
        {UniformDescriptorMsg_Type::UniformDescriptorMsg_Type_VECTOR_FLOAT_4, VECTOR_FLOAT_4},
    };
#endif
    Pipeline::Pipeline() = default;

    Pipeline::~Pipeline()
        = default;

    namespace
    {
        std::string LoadShaderArtifact ( const std::string& aPath )
        {
            const size_t size = GetResourceSize ( aPath );
            if ( size == 0 )
            {
                throw std::runtime_error ( "Missing or empty shader stage artifact: " + aPath );
            }
            std::string source ( size, '\0' );
            LoadResource ( aPath, source.data(), source.size() );
            return source;
        }

#ifdef AEON_HAVE_METAL_SHADERS
        void LoadMetalInterface ( PipelineMsg& aDescription, const std::string& aStagePath,
                                  PipelineMsg_ShaderInterface_Stage aStage, uint32_t aComputeIndex = 0 )
        {
            const std::string path = aStagePath + ".interface";
            auto* interface = ( *aDescription.mutable_shader_interface() ) ["Metal"].add_stage();
            if ( !interface->ParseFromString ( LoadShaderArtifact ( path ) ) ||
                 interface->stage() != aStage || interface->entry_point().empty() )
            {
                throw std::runtime_error ( "Invalid Metal shader stage interface: " + path );
            }
            interface->set_compute_stage_index ( aComputeIndex );
        }
#endif

        void LoadGraphicsStages ( PipelineMsg& aDescription, const std::string& aVertex,
                                  const std::string& aFragment, const std::string& aMultiviewVertex = {},
                                  const std::string& aGeometry = {} )
        {
            ( *aDescription.mutable_vert() ) [""] = LoadShaderArtifact ( aVertex );
            ( *aDescription.mutable_frag() ) [""] = LoadShaderArtifact ( aFragment );
            if ( !aMultiviewVertex.empty() )
            {
                ( *aDescription.mutable_vert() ) ["Vulkan"] = LoadShaderArtifact ( aMultiviewVertex );
                ( *aDescription.mutable_geom() ) ["OpenGL"] = LoadShaderArtifact ( aGeometry );
            }
#ifdef AEON_HAVE_METAL_SHADERS
            const auto& metal_vertex = aMultiviewVertex.empty() ? aVertex : aMultiviewVertex;
            ( *aDescription.mutable_vert() ) ["Metal"] = LoadShaderArtifact ( metal_vertex + ".metal" );
            ( *aDescription.mutable_frag() ) ["Metal"] = LoadShaderArtifact ( aFragment + ".metal" );
            LoadMetalInterface ( aDescription, metal_vertex, PipelineMsg_ShaderInterface_Stage_STAGE_VERTEX );
            LoadMetalInterface ( aDescription, aFragment, PipelineMsg_ShaderInterface_Stage_STAGE_FRAGMENT );
#endif
        }

        void LoadComputeStages ( PipelineMsg& aDescription, std::initializer_list<const char*> aSources )
        {
            auto& stages = ( *aDescription.mutable_comp() ) [""];
#ifdef AEON_HAVE_METAL_SHADERS
            auto& metal_stages = ( *aDescription.mutable_comp() ) ["Metal"];
#endif
            for ( const char * name : aSources )
            {
                const std::string path = std::string {"shaders/builtin/"} + name;
                stages.add_stage ( LoadShaderArtifact ( path ) );
#ifdef AEON_HAVE_METAL_SHADERS
                LoadMetalInterface ( aDescription, path, PipelineMsg_ShaderInterface_Stage_STAGE_COMPUTE,
                                     static_cast<uint32_t> ( metal_stages.stage_size() ) );
                metal_stages.add_stage ( LoadShaderArtifact ( path + ".metal" ) );
#endif
            }
        }
    }

    void Pipeline::LoadSurface ( std::string_view aName )
    {
        PipelineMsg description;
        LoadGraphicsStages ( description, "shaders/surfaces/mesh.vert",
                             "shaders/surfaces/" + std::string {aName} + ".frag" );
        if ( aName != "pbr" )
        {
            auto* blend = description.mutable_blend();
            blend->set_enabled ( PipelineMsg_Toggle_DISABLED );
            blend->set_color_write_mask ( PipelineBlendState{}.color_write_mask );
        }
        LoadFromPBMsg ( description );
    }

    void Pipeline::LoadBuiltin ( BuiltinProgram aProgram )
    {
        PipelineMsg description;
        const std::string directory = "shaders/builtin/";
        const auto graphics = [&] ( const char* aName )
        {
            const std::string base = directory + aName;
            LoadGraphicsStages ( description, base + ".vert", base + ".frag" );
        };
        switch ( aProgram )
        {
        case BuiltinProgram::LIGHTING:
            LoadComputeStages ( description, {"lighting.0.comp", "lighting.1.comp"} );
            break;
        case BuiltinProgram::SKINNING:
            LoadComputeStages ( description, {"skinning.comp"} );
            break;
        case BuiltinProgram::DEPTH_PREPASS:
            graphics ( "cluster_mark" );
            break;
        case BuiltinProgram::SHADOW:
            graphics ( "shadow_depth" );
            break;
        case BuiltinProgram::POINT_SHADOW:
            LoadGraphicsStages ( description, directory + "point_shadow_depth.vert", directory + "point_shadow_depth.frag",
                                 directory + "point_shadow_depth_mv.vert", directory + "point_shadow_depth.geom" );
            break;
        case BuiltinProgram::HIZ:
            LoadComputeStages ( description, {"hiz_build.comp"} );
            break;
        case BuiltinProgram::VISIBILITY_CULL:
            LoadComputeStages ( description, {"cull.comp"} );
            break;
        case BuiltinProgram::SKYBOX:
            graphics ( "skybox" );
            break;
        case BuiltinProgram::TONEMAP:
            graphics ( "tonemap" );
            break;
        default:
            throw std::runtime_error ( "Invalid built-in shader program" );
        }
        LoadFromPBMsg ( description );
    }

    const Pipeline& GetBuiltinPipeline ( BuiltinProgram aProgram )
    {
        uint32_t key;
        switch ( aProgram )
        {
        case BuiltinProgram::LIGHTING:
            key = "builtin:lighting"_crc32;
            break;
        case BuiltinProgram::SKINNING:
            key = "builtin:skinning"_crc32;
            break;
        default:
            throw std::runtime_error ( "Built-in program does not use the shared pipeline cache" );
        }
        if ( const auto * pipeline = GetResource ( key ).Get<Pipeline>() )
        {
            return *pipeline;
        }
        auto pipeline = std::make_unique<Pipeline>();
        pipeline->LoadBuiltin ( aProgram );
        const auto* stored = StoreResource ( key, UniqueAnyPtr {std::move ( pipeline ) } ).Get<Pipeline>();
        if ( stored == nullptr )
        {
            throw std::runtime_error ( "Built-in shader pipeline cache key is already in use" );
        }
        return *stored;
    }

    uint32_t Pipeline::GetTopologyClass() const
    {
        return mTopologyClass;
    }

    const PipelineRasterState& Pipeline::GetRasterState() const
    {
        return mRasterState;
    }

    const PipelineDepthStencilState& Pipeline::GetDepthStencilState() const
    {
        return mDepthStencilState;
    }

    const PipelineBlendState& Pipeline::GetBlendState() const
    {
        return mBlendState;
    }

    const PipelineMultisampleState& Pipeline::GetMultisampleState() const
    {
        return mMultisampleState;
    }

#if 0
    const std::string& Pipeline::GetVertexShaderCode() const
    {
        return mVertexShaderCode;
    }
    const std::string& Pipeline::GetFragmentShaderCode() const
    {
        return mFragmentShaderCode;
    }

    const std::vector<std::tuple<UniformType, std::string >> & Pipeline::GetUniformDescriptors() const
    {
        return mUniformDescriptors;
    }

    const std::vector<std::string>& Pipeline::GetSamplerDescriptors() const
    {
        return mSamplerDescriptors;
    }

    std::string Pipeline::GetProperties () const
    {
        std::string properties{};
        for ( auto& i : mUniformDescriptors )
        {
            switch ( std::get<0> ( i ) )
            {
            case SCALAR_FLOAT:
                properties += "float " + std::get<1> ( i ) + ";\n";
                break;
            case SCALAR_UINT:
                properties += "uint " + std::get<1> ( i ) + ";\n";
                break;
            case SCALAR_INT:
                properties += "int " + std::get<1> ( i ) + ";\n";
                break;
            case VECTOR_FLOAT_2:
                properties += "vec2 " + std::get<1> ( i ) + ";\n";
                break;
            case VECTOR_FLOAT_3:
                properties += "vec3 " + std::get<1> ( i ) + ";\n";
                break;
            case VECTOR_FLOAT_4:
                properties += "vec4 " + std::get<1> ( i ) + ";\n";
                break;
            default:
                std::cout << LogLevel::Error << "Unknown Type." << std::endl;
                throw std::runtime_error ( "Unknown Type." );
            }
        }
        return properties;
    }

    static const std::array<const char*, 8> AttributeStrings
    {
        {
            "VertexPosition", // 0
            "VertexNormal",   // 1
            "VertexTangent",  // 2
            "VertexBitangent",// 3
            "VertexUV",      // 4
            "VertexWeightIndices", // 5
            "VertexWeights", // 6
            "VertexColor"    // 7
        }
    };

    static const std::array<const char*, 8> AttributeTypes
    {
        {
            "vec3",
            "vec3",
            "vec3",
            "vec3",
            "vec2",
            "uvec4",
            "vec4",
            "vec3"
        }
    };

    uint32_t Pipeline::GetAttributeBitmap() const
    {
        static const std::regex AttributeRegex
        {
            "\\bVertexPosition\\b|"
            "\\bVertexNormal\\b|"
            "\\bVertexTangent\\b|"
            "\\bVertexBitangent\\b|"
            "\\bVertexUV\\b|"
            "\\bVertexWeightIndices\\b|"
            "\\bVertexWeights\\b|"
            "\\bVertexColor\\b" };

        std::smatch attribute_matches;
        uint32_t attributes{};
        std::string code{mVertexShaderCode};
        while ( std::regex_search ( code, attribute_matches, AttributeRegex ) )
        {
            for ( uint32_t i = 0; i < AttributeStrings.size(); ++i )
            {
                if ( attribute_matches.str().substr ( 6 ) == AttributeStrings[i] + 6 )
                {
                    if ( ! ( attributes & ( 1 << i ) ) )
                    {
                        attributes |= ( 1 << i );
                    }
                    break;
                }
            }
            code = attribute_matches.suffix();
        }
        return attributes;
    }

    std::string Pipeline::GetAttributes() const
    {
        std::string attribute_code{};
        uint32_t attributes{ GetAttributeBitmap() };
        for ( uint32_t i = 0; i < AttributeStrings.size(); ++i )
        {
            if ( attributes & ( 1 << i ) )
            {
                attribute_code.append ( "layout(location = " );
                attribute_code.append ( std::to_string ( i ) );
                attribute_code.append ( ") in " );
                attribute_code.append ( AttributeTypes[i] );
                attribute_code.append ( " " );
                attribute_code.append ( AttributeStrings[i] );
                attribute_code.append ( ";\n" );
            }
        }
        return attribute_code;
    }
#endif

    namespace
    {
        /** True when @p aRenderer is one of the comma-separated names in the
         *  selector key @p aKey (e.g. "Vulkan,Metal"). */
        bool RendererInSet ( const std::string& aKey, std::string_view aRenderer )
        {
            const std::string_view key{ aKey };
            size_t start = 0;
            while ( true )
            {
                const size_t comma = key.find ( ',', start );
                const size_t end = ( comma == std::string_view::npos ) ? key.size() : comma;
                if ( key.substr ( start, end - start ) == aRenderer )
                {
                    return true;
                }
                if ( comma == std::string_view::npos )
                {
                    return false;
                }
                start = comma + 1;
            }
        }

        /** Resolve a stage's per-renderer variant: a non-empty selector whose set
         *  contains @p aRenderer wins (even when its value is empty/disabling, so
         *  it overrides the default rather than inheriting it); otherwise the
         *  default "" selector is used. Returns nullptr when neither exists. The
         *  tool guarantees non-empty selectors are disjoint, so at most one
         *  matches. */
        template<typename Map>
        const typename Map::mapped_type* ResolveVariant ( const Map& aVariants, std::string_view aRenderer )
        {
            for ( const auto& entry : aVariants )
            {
                if ( !entry.first.empty() && RendererInSet ( entry.first, aRenderer ) )
                {
                    return &entry.second;
                }
            }
            const auto it = aVariants.find ( std::string{} );
            return ( it != aVariants.end() ) ? &it->second : nullptr;
        }
    }

    const std::string_view Pipeline::GetShaderCode ( ShaderType aType, std::string_view aRenderer ) const
    {
        const std::string* code = ResolveVariant ( mShaderVariants[aType], aRenderer );
        return code ? std::string_view{ *code } :
               std::string_view{};
    }

    uint32_t Pipeline::GetComputeStageCount ( std::string_view aRenderer ) const
    {
        const std::vector<std::string>* stages = ResolveVariant ( mComputeVariants, aRenderer );
        return stages ? static_cast<uint32_t> ( stages->size() ) : 0u;
    }

    const std::string_view Pipeline::GetComputeShaderCode ( uint32_t aIndex, std::string_view aRenderer ) const
    {
        const std::vector<std::string>* stages = ResolveVariant ( mComputeVariants, aRenderer );
        return ( stages && aIndex < stages->size() ) ? std::string_view{ ( *stages ) [aIndex] } :
               std::string_view{};
    }

    const ShaderInterface* Pipeline::GetShaderInterface ( ShaderType aType,
            std::string_view aRenderer, uint32_t aComputeStageIndex ) const
    {
        const std::vector<ShaderInterface>* interfaces = ResolveVariant ( mShaderInterfaces, aRenderer );
        if ( interfaces == nullptr )
        {
            return nullptr;
        }
        for ( const ShaderInterface& shader_interface : *interfaces )
        {
            if ( shader_interface.stage == aType &&
                 ( aType != ShaderType::COMP || shader_interface.compute_stage_index == aComputeStageIndex ) )
            {
                return &shader_interface;
            }
        }
        return nullptr;
    }

    void Pipeline::LoadFromMemory ( const void* aBuffer, size_t aBufferSize )
    {
        LoadFromProtoBufObject<Pipeline, PipelineMsg, "AEONPLN"_mgk> ( *this, aBuffer, aBufferSize );
    }

    void Pipeline::LoadFromPBMsg ( const PipelineMsg& aPipelineMsg )
    {
        mRasterState = {};
        mDepthStencilState = {};
        mBlendState = {};
        mMultisampleState = {};
        // Transparent draw pipelines should not write depth by default: they are
        // ordered back-to-front and rely on the depth buffer for visibility of the
        // underlying opaque scene, not for self-z writing that causes flicker.
        // Explicit per-pipeline depth-write settings still win when authors opt in.
        bool transparent_default_depth_write = false;
        for ( auto& variants : mShaderVariants )
        {
            variants.clear();
        }
        mComputeVariants.clear();
        mShaderInterfaces.clear();
        auto copy_stage = [] ( std::unordered_map<std::string, std::string>& aDst, const auto & aSrc )
        {
            for ( const auto& entry : aSrc )
            {
                aDst[entry.first] = entry.second;
            }
        };
        copy_stage ( mShaderVariants[VERT], aPipelineMsg.vert() );
        copy_stage ( mShaderVariants[FRAG], aPipelineMsg.frag() );
        copy_stage ( mShaderVariants[TESC], aPipelineMsg.tesc() );
        copy_stage ( mShaderVariants[TESE], aPipelineMsg.tese() );
        copy_stage ( mShaderVariants[GEOM], aPipelineMsg.geom() );
        for ( const auto& entry : aPipelineMsg.comp() )
        {
            std::vector<std::string>& stages = mComputeVariants[entry.first];
            stages.assign ( entry.second.stage().begin(), entry.second.stage().end() );
        }
        for ( const auto& entry : aPipelineMsg.shader_interface() )
        {
            std::vector<ShaderInterface>& interfaces = mShaderInterfaces[entry.first];
            interfaces.reserve ( entry.second.stage_size() );
            for ( const auto& source : entry.second.stage() )
            {
                ShaderInterface shader_interface{};
                shader_interface.stage = static_cast<ShaderType> ( source.stage() );
                shader_interface.compute_stage_index = source.compute_stage_index();
                shader_interface.entry_point = source.entry_point();
                shader_interface.local_size = { source.local_size_x(), source.local_size_y(), source.local_size_z() };
                shader_interface.fragment_output_count = source.fragment_output_count();
                shader_interface.resources.reserve ( source.resource_size() );
                for ( const auto& source_resource : source.resource() )
                {
                    ShaderResource resource{};
                    resource.name = source_resource.name();
                    resource.name_hash = crc32i ( resource.name.data(), resource.name.size() );
                    resource.set = source_resource.set();
                    resource.binding = source_resource.binding();
                    resource.count = source_resource.count();
                    resource.type = static_cast<ShaderResourceType> ( source_resource.type() );
                    shader_interface.resources.push_back ( std::move ( resource ) );
                }
                shader_interface.inputs.reserve ( source.input_size() );
                for ( const auto& source_input : source.input() )
                {
                    ShaderInput input{};
                    input.name = source_input.name();
                    input.name_hash = crc32i ( input.name.data(), input.name.size() );
                    input.location = source_input.location();
                    input.components = source_input.components();
                    input.scalar_type = static_cast<ShaderInputScalarType> ( source_input.scalar_type() );
                    shader_interface.inputs.push_back ( std::move ( input ) );
                }
                interfaces.push_back ( std::move ( shader_interface ) );
            }
        }
        if ( aPipelineMsg.has_raster_state() )
        {
            const auto& state = aPipelineMsg.raster_state();
            mRasterState.cull_mode = static_cast<PipelineCullMode> ( state.cull_mode() );
            mRasterState.front_face = static_cast<PipelineFrontFace> ( state.front_face() );
            mRasterState.polygon_mode = static_cast<PipelinePolygonMode> ( state.polygon_mode() );
            mRasterState.depth_clamp = static_cast<PipelineToggle> ( state.depth_clamp() );
            mRasterState.rasterizer_discard = static_cast<PipelineToggle> ( state.rasterizer_discard() );
            mRasterState.depth_bias = static_cast<PipelineToggle> ( state.depth_bias() );
            mRasterState.depth_bias_constant = state.depth_bias_constant();
            mRasterState.depth_bias_clamp = state.depth_bias_clamp();
            mRasterState.depth_bias_slope = state.depth_bias_slope();
            mRasterState.line_width = state.line_width();
        }
        if ( aPipelineMsg.has_blend() )
        {
            const auto& state = aPipelineMsg.blend();
            mBlendState.enabled = static_cast<PipelineToggle> ( state.enabled() );
            mBlendState.color_write_mask = state.color_write_mask();
            mBlendState.source_color = static_cast<PipelineBlendFactor> ( state.source_color() );
            mBlendState.destination_color = static_cast<PipelineBlendFactor> ( state.destination_color() );
            mBlendState.color_operation = static_cast<PipelineBlendOp> ( state.color_operation() );
            mBlendState.source_alpha = static_cast<PipelineBlendFactor> ( state.source_alpha() );
            mBlendState.destination_alpha = static_cast<PipelineBlendFactor> ( state.destination_alpha() );
            mBlendState.alpha_operation = static_cast<PipelineBlendOp> ( state.alpha_operation() );
            transparent_default_depth_write = ( mBlendState.enabled == PipelineToggle::ENABLED );
        }
        if ( aPipelineMsg.has_depth_stencil() )
        {
            const auto& state = aPipelineMsg.depth_stencil();
            mDepthStencilState.depth_test = static_cast<PipelineToggle> ( state.depth_test() );
            const bool explicit_depth_write = state.depth_write() != 0;
            const bool defaulted_transparent_depth_write = transparent_default_depth_write && !explicit_depth_write;
            if ( defaulted_transparent_depth_write )
            {
                mDepthStencilState.depth_write = PipelineToggle::DISABLED;
            }
            else
            {
                mDepthStencilState.depth_write = static_cast<PipelineToggle> ( state.depth_write() );
            }
            mDepthStencilState.depth_compare = static_cast<PipelineCompareOp> ( state.depth_compare() );
            mDepthStencilState.depth_bounds_test = static_cast<PipelineToggle> ( state.depth_bounds_test() );
            mDepthStencilState.min_depth_bounds = state.min_depth_bounds();
            mDepthStencilState.max_depth_bounds = state.max_depth_bounds();
            mDepthStencilState.stencil_test = static_cast<PipelineToggle> ( state.stencil_test() );
            mDepthStencilState.stencil_compare = static_cast<PipelineCompareOp> ( state.stencil_compare() );
            mDepthStencilState.stencil_front_fail = static_cast<PipelineStencilOp> ( state.stencil_front_fail() );
            mDepthStencilState.stencil_front_depth_fail = static_cast<PipelineStencilOp> ( state.stencil_front_depth_fail() );
            mDepthStencilState.stencil_front_pass = static_cast<PipelineStencilOp> ( state.stencil_front_pass() );
            mDepthStencilState.stencil_back_fail = static_cast<PipelineStencilOp> ( state.stencil_back_fail() );
            mDepthStencilState.stencil_back_depth_fail = static_cast<PipelineStencilOp> ( state.stencil_back_depth_fail() );
            mDepthStencilState.stencil_back_pass = static_cast<PipelineStencilOp> ( state.stencil_back_pass() );
            mDepthStencilState.stencil_reference = state.stencil_reference();
            mDepthStencilState.stencil_compare_mask = state.stencil_compare_mask();
            mDepthStencilState.stencil_write_mask = state.stencil_write_mask();
        }
        else if ( transparent_default_depth_write )
        {
            mDepthStencilState.depth_write = PipelineToggle::DISABLED;
        }
        if ( aPipelineMsg.has_multisample() )
        {
            const auto& state = aPipelineMsg.multisample();
            mMultisampleState.sample_count = static_cast<PipelineSampleCount> ( state.sample_count() );
            mMultisampleState.sample_shading = static_cast<PipelineToggle> ( state.sample_shading() );
            mMultisampleState.min_sample_shading = state.min_sample_shading();
            mMultisampleState.alpha_to_coverage = static_cast<PipelineToggle> ( state.alpha_to_coverage() );
            mMultisampleState.alpha_to_one = static_cast<PipelineToggle> ( state.alpha_to_one() );
        }
        if ( aPipelineMsg.has_topology_class() )
        {
            mTopologyClass = static_cast<uint32_t> ( aPipelineMsg.topology_class() );
            mTopologyClass = mTopologyClass == 0 ? TOPOLOGY_CLASS_TRIANGLE : mTopologyClass;
        }
        else
        {
            mTopologyClass = TOPOLOGY_CLASS_TRIANGLE;
        }
    }

    void Pipeline::Unload()
    {
        for ( auto& variants : mShaderVariants )
        {
            variants.clear();
        }
        mComputeVariants.clear();
        mShaderInterfaces.clear();
        mRasterState = {};
        mDepthStencilState = {};
        mBlendState = {};
        mMultisampleState = {};
    }
}
