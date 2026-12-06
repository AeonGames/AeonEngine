/*
Copyright (C) 2016-2021,2025,2026 Rodrigo Jose Hernandez Cordoba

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
#include "aeongames/Material.hpp"
#include "aeongames/ProtoBufUtils.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ProtoBufHelpers.hpp"
#include "aeongames/LogLevel.hpp"
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : PROTOBUF_WARNINGS )
#endif
#include "material.pb.h"
#ifdef _MSC_VER
#pragma warning( pop )
#endif

namespace AeonGames
{
    Material::Material()
        = default;
    Material::~Material()
        = default;

    Material::Material ( const Material& aMaterial ) :
        mVariables{aMaterial.mVariables}, mSamplers{aMaterial.mSamplers}, mSurfaceShader{aMaterial.mSurfaceShader} {}
    Material& Material::operator= ( const Material& aMaterial )
    {
        mVariables = aMaterial.mVariables;
        mSamplers = aMaterial.mSamplers;
        mSurfaceShader = aMaterial.mSurfaceShader;
        return *this;
    }

    const std::vector<uint8_t>& Material::GetUniformBuffer() const
    {
        return mUniformBuffer;
    }

    std::string_view Material::GetSurfaceShader() const
    {
        return mSurfaceShader;
    }

    size_t Material::LoadVariables ( const MaterialMsg& aMaterialMsg )
    {
        size_t size = 0;
        mVariables.reserve ( aMaterialMsg.property().size() );
        for ( auto& i : aMaterialMsg.property() )
        {
            switch ( i.value_case() )
            {
            case UniformVariableMsg::ValueCase::kScalarFloat:
                size += ( size % sizeof ( float ) ) ? sizeof ( float ) - ( size % sizeof ( float ) ) : 0; // Align to float
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( float );
                break;
            case UniformVariableMsg::ValueCase::kScalarUint:
                size += ( size % sizeof ( uint32_t ) ) ? sizeof ( uint32_t ) - ( size % sizeof ( uint32_t ) ) : 0; // Align to uint
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( uint32_t );
                break;
            case UniformVariableMsg::ValueCase::kScalarInt:
                size += ( size % sizeof ( int32_t ) ) ? sizeof ( int32_t ) - ( size % sizeof ( int32_t ) ) : 0; // Align to int
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( int32_t );
                break;
            case UniformVariableMsg::ValueCase::kVector2:
                size += ( size % ( sizeof ( float ) * 2 ) ) ? ( sizeof ( float ) * 2 ) - ( size % ( sizeof ( float ) * 2 ) ) : 0; // Align to 2 floats
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( float ) * 2;
                break;
            case UniformVariableMsg::ValueCase::kVector3:
                size += ( size % ( sizeof ( float ) * 4 ) ) ? ( sizeof ( float ) * 4 ) - ( size % ( sizeof ( float ) * 4 ) ) : 0; // Align to 4 floats
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( float ) * 3;
                break;
            case UniformVariableMsg::ValueCase::kVector4:
                size += ( size % ( sizeof ( float ) * 4 ) ) ? ( sizeof ( float ) * 4 ) - ( size % ( sizeof ( float ) * 4 ) ) : 0; // Align to 4 floats
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( float ) * 4;
                break;
            case UniformVariableMsg::ValueCase::kMatrix4X4:
                size += ( size % ( sizeof ( float ) * 4 ) ) ? ( sizeof ( float ) * 4 ) - ( size % ( sizeof ( float ) * 4 ) ) : 0; // Align to 4 floats
                mVariables.emplace_back ( i.name(),  size );
                size += sizeof ( float ) * 16;
                break;
            default:
                break;
            }
        }
        size += ( size % ( sizeof ( float ) * 4 ) ) ? ( sizeof ( float ) * 4 ) - ( size % ( sizeof ( float ) * 4 ) ) : 0; // align the final value to 4 floats
        return size;
    }

    void Material::LoadSamplers ( const MaterialMsg& aMaterialMsg )
    {
        mSamplers.reserve ( aMaterialMsg.sampler().size() );
        for ( auto& i : aMaterialMsg.sampler() )
        {
            SamplerState state{};
            state.min_filter = static_cast<SamplerFilter> ( i.min_filter() );
            state.mag_filter = static_cast<SamplerFilter> ( i.mag_filter() );
            state.mipmap_mode = static_cast<SamplerMipmapMode> ( i.mipmap_mode() );
            state.address_mode_u = static_cast<SamplerAddressMode> ( i.address_mode_u() );
            state.address_mode_v = static_cast<SamplerAddressMode> ( i.address_mode_v() );
            state.address_mode_w = static_cast<SamplerAddressMode> ( i.address_mode_w() );
            state.anisotropy_enable = i.anisotropy_enable();
            state.max_anisotropy = i.max_anisotropy() == 0.0f ? 1.0f : i.max_anisotropy();
            state.mip_lod_bias = i.mip_lod_bias();
            state.min_lod = i.min_lod();
            state.max_lod = i.max_lod() == 0.0f ? 1.0f : i.max_lod();
            state.compare_enable = i.compare_enable();
            state.compare_op = static_cast<SamplerCompareOp> ( i.compare_op() );
            state.border_color = static_cast<SamplerBorderColor> ( i.border_color() );
            state.mipmap_enable = i.mipmap_enable();
            // The texture is referenced lazily: renderers load it on demand via
            // ResourceId::Get<Texture>() when the material is bound. Parsing the
            // material must not perform texture I/O, so no eager Store() here.
            mSamplers.emplace_back ( crc32i ( i.name().c_str(), i.name().size() ),
                                     ResourceId{"Texture"_crc32, GetReferenceMsgId ( i.image() ) },
                                     state );
        }
    }

    static size_t GetUniformValueOffset ( const Material::UniformValue& aValue, size_t& aLastOffset )
    {
        return std::visit ( [&aLastOffset] ( auto&& arg )
        {
            size_t value_size = sizeof ( std::decay_t<decltype ( arg ) > );
            size_t size = aLastOffset;
            aLastOffset += value_size;
            if ( value_size <= 4 )
            {
                size += ( size % 4 ) ? 4 - ( size % 4 ) : 0;
            }
            else if ( value_size <= 8 )
            {
                size += ( size % 8 ) ? 8 - ( size % 8 ) : 0;
            }
            else
            {
                size += ( size % 16 ) ? 16 - ( size % 16 ) : 0;
            }
            return size;
        }, aValue );
    }

    size_t Material::LoadVariables ( std::initializer_list<UniformKeyValue> aUniforms )
    {
        size_t size = 0;
        mVariables.reserve ( aUniforms.size() );
        for ( auto& i : aUniforms )
        {
            mVariables.emplace_back ( std::get<0> ( i ),  GetUniformValueOffset ( std::get<1> ( i ), size ) );
        }
        size += ( size % ( 16 ) ) ? ( 16 ) - ( size % ( 16 ) ) : 0; // align the final value to 4 floats
        return size;
    }

    void Material::LoadSamplers ( std::initializer_list<SamplerKeyValue> aSamplers )
    {
        mSamplers.reserve ( aSamplers.size() );
        for ( auto& i : aSamplers )
        {
            // Referenced lazily; renderers load the texture on demand. See the
            // MaterialMsg overload above for why there is no eager Store().
            mSamplers.emplace_back ( std::get<0> ( i ), std::get<1> ( i ), std::get<2> ( i ) );
        }
    }

    size_t GetUniformValueSize ( const Material::UniformValue& aValue )
    {
        return std::visit ( [] ( auto&& arg )
        {
            return sizeof ( std::decay_t<decltype ( arg ) > );
        }, aValue );
    }

    const void* GetUniformValuePointer ( const Material::UniformValue& aValue )
    {
        if ( std::holds_alternative<Vector2> ( aValue ) )
        {
            return std::get<Vector2> ( aValue ).GetVector();
        }
        else if ( std::holds_alternative<Vector3> ( aValue ) )
        {
            return std::get<Vector3> ( aValue ).GetVector3();
        }
        if ( std::holds_alternative<Vector4> ( aValue ) )
        {
            return std::get<Vector4> ( aValue ).GetVector4();
        }
        if ( std::holds_alternative<Matrix4x4> ( aValue ) )
        {
            return std::get<Matrix4x4> ( aValue ).GetMatrix4x4();
        }
        return std::visit ( [] ( const auto & value )
        {
            return reinterpret_cast<const void*> ( &value );
        }, aValue );
    }

    void Material::LoadFromMemory ( const void* aBuffer, size_t aBufferSize )
    {
        LoadFromProtoBufObject<Material, MaterialMsg, "AEONMTL"_mgk> ( *this, aBuffer, aBufferSize );
    }

    void Material::LoadFromPBMsg ( const MaterialMsg& aMaterialMsg )
    {
        const std::string& surface = aMaterialMsg.surface_shader();
        const auto is_lowercase = [] ( char aChar )
        {
            return aChar >= 'a' && aChar <= 'z';
        };
        if ( aMaterialMsg.has_surface_shader() &&
             ( surface.empty() || !is_lowercase ( surface.front() ) ||
               !std::all_of ( surface.begin() + 1, surface.end(), [&is_lowercase] ( char aChar )
    {
        return is_lowercase ( aChar ) || ( aChar >= '0' && aChar <= '9' ) || aChar == '_';
        } ) ) )
        {
            throw std::runtime_error ( "Invalid material surface shader name: '" + surface + "'" );
        }
        mSurfaceShader = surface;
        size_t size = LoadVariables ( aMaterialMsg );
        if ( size )
        {
            mUniformBuffer.resize ( size );
            for ( auto& i : aMaterialMsg.property() )
            {
                Set ( UniformVariableToKeyValue ( i ) );
            }
        }
        LoadSamplers ( aMaterialMsg );
    }

    void Material::Set ( size_t aIndex, const UniformValue& aValue )
    {
        memcpy ( mUniformBuffer.data() + mVariables.at ( aIndex ).GetOffset(), GetUniformValuePointer ( aValue ), GetUniformValueSize ( aValue ) );
    }

    void Material::Set ( const UniformKeyValue& aValue )
    {
        auto i = std::find_if ( mVariables.begin(), mVariables.end(),
                                [&aValue] ( const UniformVariable & variable )
        {
            return variable.GetName() == std::get<std::string> ( aValue );
        } );
        if ( i != mVariables.end() )
        {
            size_t value_size = GetUniformValueSize ( std::get<UniformValue> ( aValue ) );
            // Do some bounds checking
            auto j = i + 1;
            if ( ( ( j != mVariables.end() ) ? ( j->GetOffset() - i->GetOffset() ) : ( mUniformBuffer.size() - i->GetOffset() ) ) < value_size )
            {
                std::cout << LogLevel::Error << "Value type size exceeds original type size." << std::endl;
                throw std::runtime_error ( "Value type size exceeds original type size." );
            }
            memcpy ( mUniformBuffer.data() + i->GetOffset(), GetUniformValuePointer ( std::get<UniformValue> ( aValue ) ), value_size );
        }
    }

    void Material::SetSampler ( const std::string& aName, const ResourceId& aValue )
    {
        uint32_t name_hash = crc32i ( aName.c_str(), aName.size() );
        auto i = std::find_if ( mSamplers.begin(), mSamplers.end(),
                                [name_hash] ( const SamplerKeyValue & aTuple )
        {
            return std::get<0> ( aTuple ) == name_hash;
        } );
        if ( i != mSamplers.end() )
        {
            std::get<1> ( *i ) = aValue;
        }
    }

    void Material::SetSampler ( const std::string& aName, const ResourceId& aValue, const SamplerState& aState )
    {
        uint32_t name_hash = crc32i ( aName.c_str(), aName.size() );
        auto i = std::find_if ( mSamplers.begin(), mSamplers.end(),
                                [name_hash] ( const SamplerKeyValue & aTuple )
        {
            return std::get<0> ( aTuple ) == name_hash;
        } );
        if ( i != mSamplers.end() )
        {
            std::get<1> ( *i ) = aValue;
            std::get<2> ( *i ) = aState;
        }
    }

    const std::vector<Material::SamplerKeyValue>& Material::GetSamplers() const
    {
        return mSamplers;
    }

    ResourceId Material::GetSampler ( const std::string& aName )
    {
        uint32_t name_hash = crc32i ( aName.c_str(), aName.size() );
        auto i = std::find_if ( mSamplers.begin(), mSamplers.end(),
                                [name_hash] ( const SamplerKeyValue & aTuple )
        {
            return std::get<0> ( aTuple ) == name_hash;
        } );
        if ( i != mSamplers.end() )
        {
            return std::get<1> ( *i );
        }
        return ResourceId{"Texture"_crc32, 0};
    }

    void Material::Unload()
    {
        mVariables.clear();
        mSamplers.clear();
        mUniformBuffer.clear();
        mSurfaceShader.clear();
    }
}
