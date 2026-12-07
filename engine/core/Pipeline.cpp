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
#include <fstream>
#include "aeongames/AeonEngine.hpp"
#include "aeongames/CRC.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ResourceCache.hpp"
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : PROTOBUF_WARNINGS )
#endif
#ifdef AEON_HAVE_METAL_SHADERS
#include "shader_interface.pb.h"
#endif
#ifdef _MSC_VER
#pragma warning( pop )
#endif

namespace AeonGames
{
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
        ShaderInterface ParseMetalInterface ( const std::string& aData, const std::string& aPath,
                                              ShaderType aStage, uint32_t aComputeIndex = 0 )
        {
            ShaderInterfaceMsg source;
            if ( !source.ParseFromString ( aData ) ||
                 static_cast<ShaderType> ( source.stage() ) != aStage || source.entry_point().empty() )
            {
                throw std::runtime_error ( "Invalid Metal shader stage interface: " + aPath );
            }
            ShaderInterface result{};
            result.stage = aStage;
            result.compute_stage_index = aComputeIndex;
            result.entry_point = source.entry_point();
            result.local_size = { source.local_size_x(), source.local_size_y(), source.local_size_z() };
            result.fragment_output_count = source.fragment_output_count();
            for ( const auto& resource : source.resource() )
            {
                result.resources.push_back ( {resource.name(), crc32i ( resource.name().data(), resource.name().size() ),
                                              resource.set(), resource.binding(), resource.count(),
                                              static_cast<ShaderResourceType> ( resource.type() ) } );
            }
            for ( const auto& input : source.input() )
            {
                result.inputs.push_back ( {input.name(), crc32i ( input.name().data(), input.name().size() ),
                                           input.location(), input.components(),
                                           static_cast<ShaderInputScalarType> ( input.scalar_type() ) } );
            }
            return result;
        }

        ShaderInterface LoadMetalInterface ( const std::string& aStagePath, ShaderType aStage, uint32_t aComputeIndex = 0 )
        {
            const std::string path = aStagePath + ".interface";
            return ParseMetalInterface ( LoadShaderArtifact ( path ), path, aStage, aComputeIndex );
        }
#endif
    }

    void Pipeline::LoadGraphicsStages ( const std::string& aVertex, const std::string& aFragment,
                                        const std::string& aMultiviewVertex, const std::string& aGeometry )
    {
        mShaderVariants[VERT][""] = LoadShaderArtifact ( aVertex );
        mShaderVariants[FRAG][""] = LoadShaderArtifact ( aFragment );
        if ( !aMultiviewVertex.empty() )
        {
            mShaderVariants[VERT]["Vulkan"] = LoadShaderArtifact ( aMultiviewVertex );
            mShaderVariants[GEOM]["OpenGL"] = LoadShaderArtifact ( aGeometry );
        }
#ifdef AEON_HAVE_METAL_SHADERS
        const auto& metal_vertex = aMultiviewVertex.empty() ? aVertex : aMultiviewVertex;
        mShaderVariants[VERT]["Metal"] = LoadShaderArtifact ( metal_vertex + ".metal" );
        mShaderVariants[FRAG]["Metal"] = LoadShaderArtifact ( aFragment + ".metal" );
        mShaderInterfaces["Metal"] = { LoadMetalInterface ( metal_vertex, VERT ), LoadMetalInterface ( aFragment, FRAG ) };
#endif
    }

    void Pipeline::LoadComputeStages ( std::initializer_list<const char*> aSources )
    {
        auto& stages = mComputeVariants[""];
#ifdef AEON_HAVE_METAL_SHADERS
        auto& metal_stages = mComputeVariants["Metal"];
        auto& interfaces = mShaderInterfaces["Metal"];
#endif
        for ( const char * name : aSources )
        {
            const std::string path = std::string {"shaders/builtin/"} + name;
            stages.push_back ( LoadShaderArtifact ( path ) );
#ifdef AEON_HAVE_METAL_SHADERS
            interfaces.push_back ( LoadMetalInterface ( path, COMP, static_cast<uint32_t> ( metal_stages.size() ) ) );
            metal_stages.push_back ( LoadShaderArtifact ( path + ".metal" ) );
#endif
        }
    }

    void Pipeline::LoadSurface ( std::string_view aName )
    {
        if ( aName == "simple_phong" )
        {
            LoadBuiltin ( BuiltinProgram::SIMPLE_PHONG );
            return;
        }
        if ( aName == "unlit" )
        {
            LoadBuiltin ( BuiltinProgram::BINDLESS_UNLIT );
            return;
        }
        Unload();
        LoadGraphicsStages ( "shaders/surfaces/mesh.vert",
                             "shaders/surfaces/" + std::string {aName} + ".frag" );
        if ( aName != "pbr" )
        {
            mBlendState.enabled = PipelineToggle::DISABLED;
        }
    }

    void Pipeline::LoadCookedSurface ( const std::filesystem::path& aFragment )
    {
        const auto read = [] ( const std::filesystem::path & aPath )
        {
            std::ifstream stream ( aPath, std::ios::binary );
            if ( !stream )
            {
                throw std::runtime_error ( "Unable to open cooked shader: " + aPath.string() );
            }
            std::string contents ( ( std::istreambuf_iterator<char> ( stream ) ), std::istreambuf_iterator<char>() );
            if ( contents.empty() || stream.bad() )
            {
                throw std::runtime_error ( "Unable to read cooked shader: " + aPath.string() );
            }
            return contents;
        };

        Unload();
        const std::string vertex = "shaders/surfaces/mesh.vert";
        mShaderVariants[VERT][""] = LoadShaderArtifact ( vertex );
        mShaderVariants[FRAG][""] = read ( aFragment );
        mBlendState.enabled = PipelineToggle::DISABLED;
#ifdef AEON_HAVE_METAL_SHADERS
        auto metal = aFragment;
        metal += ".metal";
        auto interface_path = aFragment;
        interface_path += ".interface";
        mShaderVariants[VERT]["Metal"] = LoadShaderArtifact ( vertex + ".metal" );
        mShaderVariants[FRAG]["Metal"] = read ( metal );
        mShaderInterfaces["Metal"] = { LoadMetalInterface ( vertex, VERT ),
                                       ParseMetalInterface ( read ( interface_path ), interface_path.string(), FRAG )
                                     };
#endif
    }

    void Pipeline::LoadBuiltin ( BuiltinProgram aProgram )
    {
        Unload();
        const std::string directory = "shaders/builtin/";
        const auto graphics = [&] ( const char* aName )
        {
            const std::string base = directory + aName;
            LoadGraphicsStages ( base + ".vert", base + ".frag" );
        };
        switch ( aProgram )
        {
        case BuiltinProgram::LIGHTING:
            LoadComputeStages ( {"lighting.0.comp", "lighting.1.comp"} );
            break;
        case BuiltinProgram::SKINNING:
            LoadComputeStages ( {"skinning.comp"} );
            break;
        case BuiltinProgram::DEPTH_PREPASS:
            graphics ( "cluster_mark" );
            break;
        case BuiltinProgram::SHADOW:
            graphics ( "shadow_depth" );
            break;
        case BuiltinProgram::POINT_SHADOW:
            LoadGraphicsStages ( directory + "point_shadow_depth.vert", directory + "point_shadow_depth.frag",
                                 directory + "point_shadow_depth_mv.vert", directory + "point_shadow_depth.geom" );
            break;
        case BuiltinProgram::HIZ:
            LoadComputeStages ( {"hiz_build.comp"} );
            break;
        case BuiltinProgram::VISIBILITY_CULL:
            LoadComputeStages ( {"cull.comp"} );
            break;
        case BuiltinProgram::SKYBOX:
            graphics ( "skybox" );
            break;
        case BuiltinProgram::TONEMAP:
            graphics ( "tonemap" );
            mDepthStencilState.depth_test = PipelineToggle::DISABLED;
            mDepthStencilState.depth_write = PipelineToggle::DISABLED;
            mBlendState.enabled = PipelineToggle::DISABLED;
            break;
        case BuiltinProgram::SOLID_COLOR:
            graphics ( "solid_color" );
            mTopologyClass = TOPOLOGY_CLASS_LINE;
            break;
        case BuiltinProgram::DEBUG_GRID:
            graphics ( "debug_grid" );
            break;
        case BuiltinProgram::EDITOR_GRID:
            graphics ( "editor_grid" );
            mTopologyClass = TOPOLOGY_CLASS_LINE;
            break;
        case BuiltinProgram::BINDLESS_UNLIT:
            LoadGraphicsStages ( "shaders/surfaces/mesh.vert", directory + "bindless_unlit.frag" );
            break;
        case BuiltinProgram::SIMPLE_PHONG:
            graphics ( "simple_phong" );
            mUsesMaterialUniform = true;
            break;
        case BuiltinProgram::PLAIN_RED:
            graphics ( "plain_red" );
            break;
        case BuiltinProgram::NOOP_COMPUTE:
            LoadComputeStages ( {"noop_compute.comp"} );
            break;
        case BuiltinProgram::CLUSTER_BUILD:
            LoadComputeStages ( {"cluster_build.comp"} );
            break;
        case BuiltinProgram::LIGHT_CULL:
            LoadComputeStages ( {"light_cull.comp"} );
            break;
        default:
            throw std::runtime_error ( "Invalid built-in shader program" );
        }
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

    void Pipeline::SetBlendState ( const PipelineBlendState& aState )
    {
        mBlendState = aState;
    }

    void Pipeline::SetDepthStencilState ( const PipelineDepthStencilState& aState )
    {
        mDepthStencilState = aState;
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
        mTopologyClass = TOPOLOGY_CLASS_TRIANGLE;
        mUsesMaterialUniform = false;
    }
}
