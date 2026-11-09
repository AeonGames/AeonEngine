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
#include "SideKickLibrary.h"
#include "aeongames/AeonEngine.hpp"
#include "aeongames/Material.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/Model.hpp"
#include "aeongames/ProtoBufHelpers.hpp"
#include "aeongames/Skeleton.hpp"
#include "aeongames/Texture.hpp"
#include "animation.pb.h"
#include "material.pb.h"
#include "model.pb.h"
#include <archive.h>
#include <archive_entry.h>
#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <png.h>
#include <sqlite3.h>
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace AeonGames
{
    namespace
    {
        constexpr size_t kMaxAssetBytes = 128 * 1024 * 1024;
        constexpr size_t kMaxPackageBytes = size_t{2} * 1024 * 1024 * 1024;
        constexpr uint32_t kPaletteSize = 32;
        constexpr std::array<const char*, 38> kSlots
        {
            "HEAD", "HAIR", "EBRL", "EBRR", "EYEL", "EYER", "EARL", "EARR", "FCHR",
            "TORS", "AUPL", "AUPR", "ALWL", "ALWR", "HNDL", "HNDR", "HIPS", "LEGL",
            "LEGR", "FOTL", "FOTR", "AHED", "AFAC", "ABAC", "AHPF", "AHPB", "AHPL",
            "AHPR", "ASHL", "ASHR", "AEBL", "AEBR", "AKNL", "AKNR", "NOSE", "TETH",
            "TONG", "WRAP"
        };

        using Archive = std::unique_ptr<archive, decltype ( &archive_read_free ) >;
        using SqlDatabase = std::unique_ptr<sqlite3, decltype ( &sqlite3_close ) >;

        class Statement
        {
        public:
            Statement ( sqlite3* aDatabase, const char* aSql ) : mDatabase{aDatabase}
            {
                if ( sqlite3_prepare_v2 ( aDatabase, aSql, -1, &mStatement, nullptr ) != SQLITE_OK )
                {
                    throw std::runtime_error ( sqlite3_errmsg ( aDatabase ) );
                }
            }
            ~Statement()
            {
                sqlite3_finalize ( mStatement );
            }
            Statement ( const Statement& ) = delete;
            Statement& operator= ( const Statement& ) = delete;
            bool Step()
            {
                const int result = sqlite3_step ( mStatement );
                if ( result != SQLITE_ROW && result != SQLITE_DONE )
                {
                    throw std::runtime_error ( sqlite3_errmsg ( mDatabase ) );
                }
                return result == SQLITE_ROW;
            }
            int64_t Int ( int aColumn ) const
            {
                return sqlite3_column_int64 ( mStatement, aColumn );
            }
            std::string Text ( int aColumn ) const
            {
                const unsigned char* text = sqlite3_column_text ( mStatement, aColumn );
                return text ? reinterpret_cast<const char*> ( text ) : "";
            }
        private:
            sqlite3* mDatabase{};
            sqlite3_stmt* mStatement{};
        };

        bool SafePath ( const std::string& aPath )
        {
            const std::filesystem::path path{aPath};
            if ( path.empty() || path.is_absolute() || path.has_root_name() || aPath.find ( '\\' ) != std::string::npos )
            {
                return false;
            }
            for ( const auto& component : path )
            {
                if ( component == ".." )
                {
                    return false;
                }
            }
            return true;
        }

        std::string Slot ( const std::string& aName )
        {
            std::istringstream tokens{aName};
            std::string token;
            while ( std::getline ( tokens, token, '_' ) )
            {
                if ( token.size() == 6 && std::isdigit ( static_cast<unsigned char> ( token[0] ) ) &&
                     std::isdigit ( static_cast<unsigned char> ( token[1] ) ) )
                {
                    const std::string code = token.substr ( 2 );
                    if ( std::find ( kSlots.begin(), kSlots.end(), code ) != kSlots.end() )
                    {
                        return code;
                    }
                }
            }
            return {};
        }

        uint32_t HexColor ( const std::string& aText )
        {
            if ( aText.size() != 6 || !std::all_of ( aText.begin(), aText.end(), [] ( unsigned char aCharacter )
        {
            return std::isxdigit ( aCharacter ) != 0;
            } ) )
            {
                throw std::runtime_error ( "Invalid SIDEKICK RGB colour: " + aText );
            }
            return static_cast<uint32_t> ( std::stoul ( aText, nullptr, 16 ) );
        }

        SideKick::Palette NeutralPalette()
        {
            SideKick::Palette palette{"Neutral", {}};
            for ( uint32_t row = 0; row < 16; ++row )
            {
                for ( uint32_t column = 0; column < 16; ++column )
                {
                    const int64_t index = row * 16 + column;
                    palette.mColors.push_back ( {index, "Slot " + std::to_string ( column ) + ", " +
                                                 std::to_string ( row ), column, row, 0xb0b0b0} );
                }
            }
            return palette;
        }

        std::vector<uint8_t> Paint ( const SideKick::Palette& aPalette )
        {
            std::vector<uint8_t> pixels ( kPaletteSize * kPaletteSize * 4, 255 );
            for ( size_t offset = 0; offset < pixels.size(); offset += 4 )
            {
                pixels[offset] = pixels[offset + 2] = 176;
                pixels[offset + 1] = 176;
            }
            for ( const auto& color : aPalette.mColors )
            {
                if ( color.mU >= 16 || color.mV >= 16 || color.mValue > 0xffffff )
                {
                    throw std::runtime_error ( "Colour falls outside the 16x16 RGB palette grid." );
                }
                for ( uint32_t offset_y = 0; offset_y < 2; ++offset_y )
                {
                    for ( uint32_t offset_x = 0; offset_x < 2; ++offset_x )
                    {
                        const size_t offset = ( ( 31 - color.mV * 2 - offset_y ) * 32 +
                                                color.mU * 2 + offset_x ) * 4;
                        pixels[offset] = static_cast<uint8_t> ( color.mValue >> 16 );
                        pixels[offset + 1] = static_cast<uint8_t> ( color.mValue >> 8 );
                        pixels[offset + 2] = static_cast<uint8_t> ( color.mValue );
                    }
                }
            }
            return pixels;
        }

        template<typename Callback>
        void ForEachNode ( const aiNode& aRoot, const aiMatrix4x4& aParent, Callback aCallback )
        {
            struct Visit
            {
                const aiNode* mNode;
                aiMatrix4x4 mParent;
            };
            std::array<Visit, 1024> stack;
            size_t count{1};
            stack[0] = {&aRoot, aParent};
            while ( count != 0 )
            {
                const Visit visit = stack[--count];
                const aiMatrix4x4 global = visit.mParent * visit.mNode->mTransformation;
                aCallback ( *visit.mNode, global );
                if ( visit.mNode->mNumChildren > stack.size() - count )
                {
                    throw std::runtime_error ( "SIDEKICK FBX hierarchy exceeds the traversal limit." );
                }
                for ( size_t child = visit.mNode->mNumChildren; child != 0; --child )
                {
                    stack[count++] = {visit.mNode->mChildren[child - 1], global};
                }
            }
        }

        aiMatrix4x4 EngineSpace ( const aiScene& aScene )
        {
            double units{1.0};
            int32_t up_axis{1};
            int32_t up_sign{1};
            int32_t front_axis{2};
            int32_t front_sign{1};
            if ( aScene.mMetaData )
            {
                aScene.mMetaData->Get ( "UnitScaleFactor", units );
                aScene.mMetaData->Get ( "UpAxis", up_axis );
                aScene.mMetaData->Get ( "UpAxisSign", up_sign );
                aScene.mMetaData->Get ( "FrontAxis", front_axis );
                aScene.mMetaData->Get ( "FrontAxisSign", front_sign );
            }
            if ( up_axis < 0 || up_axis > 2 || front_axis < 0 || front_axis > 2 ||
                 up_axis == front_axis || !std::isfinite ( units ) || units <= 0 )
            {
                throw std::runtime_error ( "Invalid FBX coordinate-system metadata." );
            }
            aiVector3D up;
            aiVector3D forward;
            up[up_axis] = static_cast<float> ( up_sign );
            forward[front_axis] = static_cast<float> ( front_sign );
            const aiVector3D right = forward ^ up;
            const float scale = static_cast<float> ( units * 0.01 );
            return {right.x * scale, right.y * scale, right.z * scale, 0,
                    forward.x * scale, forward.y * scale, forward.z * scale, 0,
                    up.x * scale, up.y * scale, up.z * scale, 0,
                    0, 0, 0, 1};
        }

        void SetVector ( Vector3Msg& aMessage, const aiVector3D& aVector )
        {
            aMessage.set_x ( aVector.x );
            aMessage.set_y ( aVector.y );
            aMessage.set_z ( aVector.z );
        }

        void SetJoint ( JointMsg& aJoint, const aiMatrix4x4& aMatrix )
        {
            aiVector3D scale;
            aiVector3D translation;
            aiQuaternion rotation;
            aMatrix.Decompose ( scale, rotation, translation );
            SetVector ( *aJoint.mutable_scale(), scale );
            SetVector ( *aJoint.mutable_translation(), translation );
            aJoint.mutable_rotation()->set_x ( rotation.x );
            aJoint.mutable_rotation()->set_y ( rotation.y );
            aJoint.mutable_rotation()->set_z ( rotation.z );
            aJoint.mutable_rotation()->set_w ( rotation.w );
            aiMatrix4x4 inverse = aMatrix;
            inverse.Inverse().Decompose ( scale, rotation, translation );
            SetVector ( *aJoint.mutable_invertedscale(), scale );
            SetVector ( *aJoint.mutable_invertedtranslation(), translation );
            aJoint.mutable_invertedrotation()->set_x ( rotation.x );
            aJoint.mutable_invertedrotation()->set_y ( rotation.y );
            aJoint.mutable_invertedrotation()->set_z ( rotation.z );
            aJoint.mutable_invertedrotation()->set_w ( rotation.w );
        }

        MaterialMsg MakeMaterial ( const ResourceId& aPalette )
        {
            MaterialMsg message;
            auto* base = message.add_property();
            base->set_name ( "BaseColorFactor" );
            base->mutable_vector4()->set_x ( 1 );
            base->mutable_vector4()->set_y ( 1 );
            base->mutable_vector4()->set_z ( 1 );
            base->mutable_vector4()->set_w ( 1 );
            auto* metallic = message.add_property();
            metallic->set_name ( "MetallicFactor" );
            metallic->set_scalar_float ( 0 );
            auto* roughness = message.add_property();
            roughness->set_name ( "RoughnessFactor" );
            roughness->set_scalar_float ( 0.5f );
            auto* emissive = message.add_property();
            emissive->set_name ( "EmissiveFactor" );
            emissive->mutable_vector3();
            auto* sampler = message.add_sampler();
            sampler->set_name ( "DiffuseMap" );
            sampler->mutable_image()->set_id ( aPalette.GetPath() );
            sampler->set_min_filter ( SamplerMsg::FILTER_NEAREST );
            sampler->set_mag_filter ( SamplerMsg::FILTER_NEAREST );
            return message;
        }

        template<typename Message>
        void WriteMessage ( const std::filesystem::path& aFile, const char* aMagic, const Message& aMessage )
        {
            std::filesystem::create_directories ( aFile.parent_path() );
            std::ofstream output{aFile, std::ios::binary};
            if ( !output || !output.write ( aMagic, 8 ) || !aMessage.SerializeToOstream ( &output ) || !output.flush() )
            {
                throw std::runtime_error ( "Unable to write " + aFile.string() );
            }
        }

        void CopyResource ( const std::string& aSource, const std::filesystem::path& aDestination )
        {
            const size_t size = GetResourceSize ( aSource );
            if ( size == 0 )
            {
                throw std::runtime_error ( "Missing native resource " + aSource );
            }
            std::vector<uint8_t> bytes ( size );
            LoadResource ( aSource, bytes.data(), bytes.size() );
            std::filesystem::create_directories ( aDestination.parent_path() );
            std::ofstream output{aDestination, std::ios::binary};
            if ( !output || !output.write ( reinterpret_cast<const char * > ( bytes.data() ), bytes.size() ) || !output.flush() )
            {
                throw std::runtime_error ( "Unable to write " + aDestination.string() );
            }
        }
    }

    std::string SideKickLibrary::Key ( const std::string& aName ) const
    {
        return "sidekick/memory/" + std::to_string ( GetConsecutiveId() ) + "/" +
               std::to_string ( mGeneration ) + "/" + aName;
    }

    void SideKickLibrary::LoadFromMemory ( const void* aBuffer, size_t aBufferSize )
    {
        Archive input{archive_read_new(), archive_read_free};
        archive_read_support_filter_gzip ( input.get() );
        archive_read_support_format_tar ( input.get() );
        if ( !aBuffer || aBufferSize == 0 || archive_read_open_memory ( input.get(), aBuffer, aBufferSize ) != ARCHIVE_OK )
        {
            throw std::runtime_error ( "Unable to open Unity-package memory buffer." );
        }
        ReadArchive ( input.get(), "Memory package" );
    }

    void SideKickLibrary::ImportPackage ( const std::filesystem::path& aPackage )
    {
        const auto filename = std::filesystem::absolute ( aPackage ).lexically_normal();
        if ( std::find ( mPackages.begin(), mPackages.end(), filename ) != mPackages.end() )
        {
            return;
        }
        Archive input{archive_read_new(), archive_read_free};
        archive_read_support_filter_gzip ( input.get() );
        archive_read_support_format_tar ( input.get() );
        if ( archive_read_open_filename ( input.get(), filename.string().c_str(), 65536 ) != ARCHIVE_OK )
        {
            throw std::runtime_error ( "Unable to open Unity package " + filename.string() );
        }
        ReadArchive ( input.get(), filename.stem().string() );
        mPackages.push_back ( filename );
    }

    void SideKickLibrary::ReadArchive ( archive* aArchive, const std::string& aSource )
    {
        std::map<std::string, Asset> assets;
        archive_entry* entry{};
        size_t total{};
        int result{};
        while ( ( result = archive_read_next_header ( aArchive, &entry ) ) == ARCHIVE_OK )
        {
            const char* raw_path = archive_entry_pathname ( entry );
            if ( !raw_path || !SafePath ( raw_path ) || archive_entry_symlink ( entry ) || archive_entry_hardlink ( entry ) )
            {
                throw std::runtime_error ( "Unsafe Unity-package archive entry." );
            }
            const std::filesystem::path path{raw_path};
            if ( archive_entry_filetype ( entry ) != AE_IFREG ||
                 ( path.filename() != "asset" && path.filename() != "pathname" ) )
            {
                archive_read_data_skip ( aArchive );
                continue;
            }
            const auto size = archive_entry_size ( entry );
            if ( size < 0 || static_cast<uint64_t> ( size ) > kMaxAssetBytes ||
                 static_cast<uint64_t> ( size ) > kMaxPackageBytes - total || assets.size() >= 50000 )
            {
                throw std::runtime_error ( "Unity package exceeds the importer memory limits." );
            }
            total += static_cast<size_t> ( size );
            std::vector<uint8_t> bytes ( static_cast<size_t> ( size ) );
            size_t offset{};
            while ( offset < bytes.size() )
            {
                const auto read = archive_read_data ( aArchive, bytes.data() + offset, bytes.size() - offset );
                if ( read <= 0 )
                {
                    throw std::runtime_error ( "Truncated Unity-package entry." );
                }
                offset += static_cast<size_t> ( read );
            }
            Asset& asset = assets[path.parent_path().generic_string()];
            if ( path.filename() == "asset" )
            {
                asset.mBytes = std::move ( bytes );
            }
            else
            {
                asset.mPath.assign ( bytes.begin(), bytes.end() );
                const auto end = asset.mPath.find_first_of ( "\r\n\0", 0, 3 );
                if ( end != std::string::npos )
                {
                    asset.mPath.resize ( end );
                }
                if ( !SafePath ( asset.mPath ) )
                {
                    throw std::runtime_error ( "Unsafe Unity asset pathname." );
                }
            }
        }
        if ( result != ARCHIVE_EOF )
        {
            throw std::runtime_error ( "Unable to read Unity-package archive." );
        }
        std::vector<Preset> recipes;
        size_t part_count{};
        for ( const auto& record : assets )
        {
            const Asset& asset = record.second;
            const std::filesystem::path path{asset.mPath};
            if ( path.extension() == ".fbx" && !Slot ( path.stem().string() ).empty() && !asset.mBytes.empty() )
            {
                ++part_count;
            }
            if ( path.extension() == ".sk" && !asset.mBytes.empty() )
            {
                const YAML::Node recipe = YAML::Load ( std::string ( asset.mBytes.begin(), asset.mBytes.end() ) );
                Preset preset;
                preset.mName = recipe["Name"].as<std::string> ( path.stem().string() );
                preset.mPalette.mName = preset.mName;
                for ( const auto& part : recipe["Parts"] )
                {
                    preset.mParts.push_back ( part["Name"].as<std::string>() );
                }
                for ( const auto& color : recipe["ColorRows"] )
                {
                    preset.mPalette.mColors.push_back ( {color["ColorProperty"].as<int64_t>(), "", 0, 0,
                                                         HexColor ( color["MainColor"].as<std::string>() ) } );
                }
                recipes.push_back ( std::move ( preset ) );
            }
        }
        if ( part_count == 0 )
        {
            throw std::runtime_error ( "The Unity package contains no SIDEKICK part FBX files." );
        }
        if ( mNativeLibrary )
        {
            ++mGeneration;
            mParts.clear();
            mSourcePresets.clear();
            mAnimations.clear();
            mWarnings.clear();
            mSkeleton = {};
            mNativeSkeleton.clear();
            mNativeLibrary = false;
        }
        for ( auto& record : assets )
        {
            Asset& asset = record.second;
            const std::filesystem::path path{asset.mPath};
            const std::string name = path.stem().string();
            const std::string slot = Slot ( name );
            if ( path.extension() == ".fbx" && !slot.empty() && !asset.mBytes.empty() && mAssets.count ( name ) == 0 )
            {
                mParts.push_back ( {name, slot, aSource, {}} );
                mAssets.emplace ( name, std::move ( asset ) );
            }
        }
        mSourcePresets.insert ( mSourcePresets.end(), recipes.begin(), recipes.end() );
        std::sort ( mParts.begin(), mParts.end(), [] ( const Part & aLeft, const Part & aRight )
        {
            return aLeft.mName < aRight.mName;
        } );
        RefreshPresets();
    }

    void SideKickLibrary::OpenDatabase ( const std::filesystem::path& aDatabase )
    {
        sqlite3* raw_database{};
        const int opened = sqlite3_open_v2 ( aDatabase.string().c_str(), &raw_database, SQLITE_OPEN_READONLY, nullptr );
        SqlDatabase database{raw_database, sqlite3_close};
        if ( opened != SQLITE_OK )
        {
            throw std::runtime_error ( "Unable to open character database " + aDatabase.string() );
        }
        Statement schema{database.get(), "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='character_library'"};
        schema.Step();
        const bool native = schema.Int ( 0 ) != 0;
        std::string default_material;
        if ( native )
        {
            Unload();
            Statement library{database.get(), "SELECT skeleton, pipeline, material FROM character_library WHERE id=1"};
            if ( !library.Step() )
            {
                throw std::runtime_error ( "Database holds no character library." );
            }
            mNativeSkeleton = library.Text ( 0 );
            mSkeleton = {"Skeleton", mNativeSkeleton};
            mPipeline = library.Text ( 1 );
            default_material = library.Text ( 2 );
            mNativeLibrary = true;
            Statement parts{database.get(), "SELECT p.name, t.code, p.mesh FROM character_part p JOIN character_part_type t ON t.id=p.part_type_id ORDER BY p.name"};
            while ( parts.Step() )
            {
                mParts.push_back ( {parts.Text ( 0 ), parts.Text ( 1 ), "Native library", {"Mesh", parts.Text ( 2 ) }} );
            }
            Statement animations{database.get(), "SELECT name, path FROM character_animation ORDER BY name"};
            const size_t joint_count = mSkeleton.Get<Skeleton>()->GetJoints().size();
            while ( animations.Step() )
            {
                const std::string name = animations.Text ( 0 );
                const std::string path = animations.Text ( 1 );
                try
                {
                    const size_t size = GetResourceSize ( path );
                    if ( size == 0 )
                    {
                        throw std::runtime_error ( "resource is missing" );
                    }
                    std::vector<uint8_t> bytes ( size );
                    LoadResource ( path, bytes.data(), bytes.size() );
                    AnimationMsg clip;
                    LoadProtoBufObject ( clip, bytes.data(), bytes.size(), "AEONANM"_mgk );
                    const bool valid = clip.frame_size() > 0 && clip.framerate() > 0 &&
                                       std::isfinite ( clip.duration() ) && clip.duration() > 0 &&
                                       std::all_of ( clip.frame().begin(), clip.frame().end(), [joint_count] ( const FrameMsg & aFrame )
                    {
                        return static_cast<size_t> ( aFrame.bone_size() ) == joint_count;
                    } );
                    if ( !valid )
                    {
                        throw std::runtime_error ( "clip joint/frame dimensions do not match the " + std::to_string ( joint_count ) + "-joint skeleton" );
                    }
                    mAnimations.emplace ( name, ResourceId{"Animation", path} );
                }
                catch ( const std::exception& exception )
                {
                    mWarnings.push_back ( name + " skipped: " + exception.what() );
                }
            }
        }
        mColors.clear();
        mDatabasePalettes.clear();
        Statement slots{database.get(), native ? "SELECT id, name, u, v FROM character_color_slot" :
                        "SELECT id, name, u, v FROM sk_color_property"};
        while ( slots.Step() )
        {
            if ( slots.Int ( 2 ) < 0 || slots.Int ( 2 ) >= 16 || slots.Int ( 3 ) < 0 || slots.Int ( 3 ) >= 16 )
            {
                throw std::runtime_error ( "Invalid colour slot in character database." );
            }
            mColors.emplace ( slots.Int ( 0 ), Color{slots.Int ( 0 ), slots.Text ( 1 ),
                    static_cast<uint32_t> ( slots.Int ( 2 ) ), static_cast<uint32_t> ( slots.Int ( 3 ) ), 0xb0b0b0} );
        }
        std::map<int64_t, size_t> palette_indices;
        std::map<std::pair<int64_t, std::string>, size_t> palette_groups;
        Statement palettes{database.get(), native ? "SELECT id, name, species_id FROM character_palette ORDER BY name, id" :
                           "SELECT id, name, ptr_species FROM sk_color_preset ORDER BY name, id"};
        while ( palettes.Step() )
        {
            const auto group = palette_groups.emplace (
                                   std::make_pair ( palettes.Int ( 2 ), palettes.Text ( 1 ) ), mDatabasePalettes.size() );
            if ( group.second )
            {
                mDatabasePalettes.push_back ( {palettes.Text ( 1 ), {}} );
            }
            palette_indices.emplace ( palettes.Int ( 0 ), group.first->second );
        }
        Statement colors{database.get(), native ? "SELECT palette_id, slot_id, color FROM character_palette_entry ORDER BY palette_id, slot_id" :
                         "SELECT ptr_color_preset, ptr_color_property, color FROM sk_color_preset_row ORDER BY ptr_color_preset, ptr_color_property"};
        while ( colors.Step() )
        {
            const auto palette = palette_indices.find ( colors.Int ( 0 ) );
            const auto slot = mColors.find ( colors.Int ( 1 ) );
            if ( palette != palette_indices.end() && slot != mColors.end() )
            {
                Color color = slot->second;
                color.mValue = native ? static_cast<uint32_t> ( colors.Int ( 2 ) ) : HexColor ( colors.Text ( 2 ) );
                mDatabasePalettes[palette->second].mColors.push_back ( std::move ( color ) );
            }
        }
        if ( !default_material.empty() )
        {
            Material* material = ResourceId{"Material", default_material}.Get<Material>();
            Texture* texture = material ? material->GetSampler ( "DiffuseMap" ).Get<Texture>() : nullptr;
            if ( !texture || texture->GetWidth() != kPaletteSize || texture->GetHeight() != kPaletteSize ||
                 texture->GetType() != Texture::Type::UNSIGNED_BYTE ||
                 ( texture->GetFormat() != Texture::Format::RGB && texture->GetFormat() != Texture::Format::RGBA ) )
            {
                throw std::runtime_error ( "Native character material requires a 32x32 RGB/RGBA palette atlas." );
            }
            const size_t channels = texture->GetFormat() == Texture::Format::RGBA ? 4 : 3;
            const auto& pixels = texture->GetPixels();
            Palette defaults{"Default", {}};
            for ( const auto& entry : mColors )
            {
                Color color = entry.second;
                const size_t offset = ( ( kPaletteSize - 1 - color.mV * 2 ) * kPaletteSize + color.mU * 2 ) * channels;
                if ( offset + 2 >= pixels.size() )
                {
                    throw std::runtime_error ( "Native character palette is truncated." );
                }
                color.mValue = ( uint32_t{pixels[offset]} << 16 ) | ( uint32_t{pixels[offset + 1]} << 8 ) | pixels[offset + 2];
                defaults.mColors.push_back ( std::move ( color ) );
            }
            mDatabasePalettes.insert ( mDatabasePalettes.begin(), std::move ( defaults ) );
        }
        if ( native )
        {
            std::map<int64_t, size_t> presets;
            Statement outfits{database.get(), "SELECT id, name FROM character_outfit ORDER BY name"};
            while ( outfits.Step() )
            {
                presets.emplace ( outfits.Int ( 0 ), mSourcePresets.size() );
                Preset preset;
                preset.mName = outfits.Text ( 1 );
                mSourcePresets.push_back ( std::move ( preset ) );
            }
            Statement parts{database.get(), "SELECT o.outfit_id, p.name FROM character_outfit_part o JOIN character_part p ON p.id=o.part_id ORDER BY p.part_type_id"};
            while ( parts.Step() )
            {
                const auto preset = presets.find ( parts.Int ( 0 ) );
                if ( preset != presets.end() )
                {
                    mSourcePresets[preset->second].mParts.push_back ( parts.Text ( 1 ) );
                }
            }
        }
        mDatabase = std::filesystem::absolute ( aDatabase ).lexically_normal();
        RefreshPresets();
    }

    void SideKickLibrary::RefreshPresets()
    {
        mPalettes = mDatabasePalettes;
        if ( mPalettes.empty() )
        {
            mPalettes.push_back ( NeutralPalette() );
        }
        mPresets = mSourcePresets;
        for ( auto& preset : mPresets )
        {
            std::set<std::string> slots;
            preset.mMissingParts = 0;
            for ( const auto& name : preset.mParts )
            {
                const auto part = std::find_if ( mParts.begin(), mParts.end(), [&name] ( const Part & aPart )
                {
                    return aPart.mName == name;
                } );
                if ( part == mParts.end() )
                {
                    ++preset.mMissingParts;
                }
                else
                {
                    slots.insert ( part->mSlot );
                }
            }
            preset.mFullBody = slots.count ( "HEAD" ) && slots.count ( "TORS" ) && slots.count ( "HIPS" ) &&
                               slots.count ( "LEGL" ) && slots.count ( "LEGR" );
            if ( preset.mPalette.mColors.empty() || mColors.empty() )
            {
                preset.mPalette = mPalettes.front();
                continue;
            }
            for ( auto& color : preset.mPalette.mColors )
            {
                const auto slot = mColors.find ( color.mId );
                if ( slot == mColors.end() )
                {
                    throw std::runtime_error ( "Recipe references an unknown colour property." );
                }
                const uint32_t value = color.mValue;
                color = slot->second;
                color.mValue = value;
            }
            Palette complete = mPalettes.front();
            complete.Apply ( preset.mPalette );
            preset.mPalette = std::move ( complete );
            mPalettes.push_back ( preset.mPalette );
        }
    }

    ResourceId SideKickLibrary::ImportMesh ( Part& aPart )
    {
        if ( aPart.mMesh.GetPath() != 0 )
        {
            aPart.mMesh.Store();
            return aPart.mMesh;
        }
        const auto asset = mAssets.find ( aPart.mName );
        if ( asset == mAssets.end() )
        {
            throw std::runtime_error ( "No FBX data for " + aPart.mName );
        }
        Assimp::Importer importer;
        importer.SetPropertyBool ( AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false );
        const aiScene* scene = importer.ReadFileFromMemory ( asset->second.mBytes.data(), asset->second.mBytes.size(),
            aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_CalcTangentSpace |
            aiProcess_ValidateDataStructure, "fbx" );
        if ( !scene || !scene->mRootNode || scene->mNumMeshes == 0 )
        {
            throw std::runtime_error ( "Unable to import " + aPart.mName + ": " + importer.GetErrorString() );
        }
        const aiMatrix4x4 conversion = EngineSpace ( *scene );
        const aiMesh* source{};
        unsigned int mesh_index{};
        for ( unsigned int index = 0; index < scene->mNumMeshes; ++index )
        {
            if ( scene->mMeshes[index]->HasFaces() && ( !source || scene->mMeshes[index]->mNumVertices > source->mNumVertices ) )
            {
                source = scene->mMeshes[index];
                mesh_index = index;
            }
        }
        if ( !source )
        {
            throw std::runtime_error ( "SIDEKICK part contains no polygon mesh." );
        }
        const aiNode* rig{};
        aiMatrix4x4 rig_parent;
        aiMatrix4x4 mesh_world;
        ForEachNode ( *scene->mRootNode, aiMatrix4x4{}, [&] ( const aiNode & aNode, const aiMatrix4x4 & aGlobal )
        {
            if ( std::string ( aNode.mName.C_Str() ) == "root" )
            {
                rig = &aNode;
                rig_parent = aGlobal * aiMatrix4x4 ( aNode.mTransformation ).Inverse();
            }
            for ( unsigned int index = 0; index < aNode.mNumMeshes; ++index )
            {
                if ( aNode.mMeshes[index] == mesh_index )
                {
                    mesh_world = aGlobal;
                }
            }
        } );
        if ( !rig )
        {
            throw std::runtime_error ( "SIDEKICK FBX contains no shared root skeleton." );
        }
        mSkeletonMessage.set_version ( 1 );
        ForEachNode ( *rig, rig_parent, [&] ( const aiNode & aNode, const aiMatrix4x4 & aGlobal )
        {
            if ( mBones.count ( aNode.mName.C_Str() ) != 0 )
            {
                return;
            }
            if ( mBones.size() >= 256 )
            {
                throw std::runtime_error ( "SIDEKICK skeleton exceeds the packed 256-joint limit." );
            }
            JointMsg* joint = mSkeletonMessage.add_joint();
            joint->set_name ( aNode.mName.C_Str() );
            const auto parent = aNode.mParent ? mBones.find ( aNode.mParent->mName.C_Str() ) : mBones.end();
            joint->set_parentindex ( parent == mBones.end() ? -1 : static_cast<int32_t> ( parent->second ) );
            SetJoint ( *joint, conversion * aGlobal );
            mBones.emplace ( aNode.mName.C_Str(), static_cast<uint32_t> ( mBones.size() ) );
        } );
        mSkeleton = {"Skeleton", Key ( "skeleton/" + std::to_string ( mSkeletonMessage.joint_size() ) ) };
        if ( GetResource ( mSkeleton.GetPath() ).GetRaw() == nullptr )
        {
            auto skeleton = std::make_unique<Skeleton>();
            skeleton->LoadFromPBMsg ( mSkeletonMessage );
            StoreResource ( mSkeleton.GetPath(), UniqueAnyPtr{std::move ( skeleton ) } );
        }

        struct Influence
        {
            float mWeight{};
            uint8_t mBone{};
        };
        std::vector<std::array<Influence, 4>> influences ( source->mNumVertices );
        for ( unsigned int index = 0; index < source->mNumBones; ++index )
        {
            const aiBone& bone = *source->mBones[index];
            const auto target = mBones.find ( bone.mName.C_Str() );
            if ( target == mBones.end() )
            {
                throw std::runtime_error ( "Part " + aPart.mName + " needs joint " + bone.mName.C_Str() +
                                           ", absent from the " + std::to_string ( mBones.size() ) + "-joint skeleton." );
            }
            for ( unsigned int weight_index = 0; weight_index < bone.mNumWeights; ++weight_index )
            {
                const aiVertexWeight& weight = bone.mWeights[weight_index];
                if ( weight.mVertexId >= influences.size() || !std::isfinite ( weight.mWeight ) || weight.mWeight < 0 )
                {
                    throw std::runtime_error ( "Invalid FBX vertex weight." );
                }
                auto& weights = influences[weight.mVertexId];
                if ( weight.mWeight > weights.back().mWeight )
                {
                    weights.back() = {weight.mWeight, static_cast<uint8_t> ( target->second ) };
                    std::sort ( weights.begin(), weights.end(), [] ( const Influence & aLeft, const Influence & aRight )
                    {
                        return aLeft.mWeight > aRight.mWeight;
                    } );
                }
            }
        }
        struct Vertex
        {
            float mPosition[3];
            float mNormal[3];
            float mTangent[3];
            float mBitangent[3];
            float mUV[2];
            uint8_t mIndices[4];
            uint8_t mWeights[4];
        };
        static_assert ( sizeof ( Vertex ) == 64 );
        std::vector<Vertex> vertices ( source->mNumVertices );
        const aiMatrix4x4 world = conversion * mesh_world;
        aiMatrix3x3 normal_matrix{world};
        normal_matrix.Inverse().Transpose();
        aiVector3D minimum{std::numeric_limits<float>::max() };
        aiVector3D maximum{-std::numeric_limits<float>::max() };
        for ( unsigned int index = 0; index < source->mNumVertices; ++index )
        {
            Vertex& vertex = vertices[index];
            const aiVector3D position = world * source->mVertices[index];
            const aiVector3D normal = source->HasNormals() ? ( normal_matrix * source->mNormals[index] ).Normalize() : aiVector3D{0, 0, 1};
            const aiVector3D tangent = source->HasTangentsAndBitangents() ?
                                       ( normal_matrix * source->mTangents[index] ).Normalize() : aiVector3D{1, 0, 0};
            const aiVector3D bitangent = source->HasTangentsAndBitangents() ?
                                         ( normal_matrix * source->mBitangents[index] ).Normalize() : aiVector3D{0, 1, 0};
            for ( unsigned int axis = 0; axis < 3; ++axis )
            {
                if ( !std::isfinite ( position[axis] ) )
                {
                    throw std::runtime_error ( "Non-finite FBX vertex position." );
                }
                vertex.mPosition[axis] = position[axis];
                vertex.mNormal[axis] = normal[axis];
                vertex.mTangent[axis] = tangent[axis];
                vertex.mBitangent[axis] = bitangent[axis];
                minimum[axis] = std::min ( minimum[axis], position[axis] );
                maximum[axis] = std::max ( maximum[axis], position[axis] );
            }
            if ( source->HasTextureCoords ( 0 ) )
            {
                vertex.mUV[0] = source->mTextureCoords[0][index].x;
                vertex.mUV[1] = 1.0f - source->mTextureCoords[0][index].y;
            }
            const auto& weights = influences[index];
            float total{};
            for ( const auto& weight : weights )
            {
                total += weight.mWeight;
            }
            uint32_t packed_total{};
            for ( size_t influence = 0; influence < 4; ++influence )
            {
                vertex.mIndices[influence] = weights[influence].mBone;
                vertex.mWeights[influence] = total > 0 ? static_cast<uint8_t> ( weights[influence].mWeight * 255 / total ) : 0;
                packed_total += vertex.mWeights[influence];
            }
            vertex.mWeights[0] = static_cast<uint8_t> ( vertex.mWeights[0] + 255 - packed_total );
        }
        std::vector<uint32_t> indices;
        indices.reserve ( source->mNumFaces * 3 );
        for ( unsigned int index = 0; index < source->mNumFaces; ++index )
        {
            const aiFace& face = source->mFaces[index];
            if ( face.mNumIndices == 3 )
            {
                indices.insert ( indices.end(), face.mIndices, face.mIndices + 3 );
            }
        }
        MeshMsg message;
        message.set_version ( 1 );
        SetVector ( *message.mutable_center(), ( minimum + maximum ) * 0.5f );
        SetVector ( *message.mutable_radii(), ( maximum - minimum ) * 0.5f );
        const std::array<AttributeMsg::AttributeSemantic, 7> semantics
        {
            AttributeMsg::POSITION, AttributeMsg::NORMAL, AttributeMsg::TANGENT, AttributeMsg::BITANGENT,
            AttributeMsg::TEXCOORD, AttributeMsg::WEIGHT_INDEX, AttributeMsg::WEIGHT_VALUE
        };
        for ( size_t index = 0; index < semantics.size(); ++index )
        {
            AttributeMsg* attribute = message.add_attribute();
            attribute->set_semantic ( semantics[index] );
            attribute->set_size ( index < 4 ? 3 : index == 4 ? 2 : 4 );
            attribute->set_type ( index < 5 ? AttributeMsg::FLOAT : AttributeMsg::UNSIGNED_BYTE );
            attribute->set_flags ( index == 5 ? AttributeMsg::INTEGER : index == 6 ? AttributeMsg::NORMALIZED : AttributeMsg::NONE );
        }
        message.set_vertexstride ( sizeof ( Vertex ) );
        message.set_vertexcount ( vertices.size() );
        message.set_indexsize ( sizeof ( uint32_t ) );
        message.set_indexcount ( indices.size() );
        message.set_vertexbuffer ( vertices.data(), vertices.size() * sizeof ( Vertex ) );
        message.set_indexbuffer ( indices.data(), indices.size() * sizeof ( uint32_t ) );
        auto mesh = std::make_unique<Mesh>();
        mesh->LoadFromPBMsg ( message );
        aPart.mMesh = {"Mesh", Key ( "meshes/" + aPart.mName ) };
        StoreResource ( aPart.mMesh.GetPath(), UniqueAnyPtr{std::move ( mesh ) } );
        mMeshes.emplace ( aPart.mName, std::move ( message ) );
        return aPart.mMesh;
    }

    ResourceId SideKickLibrary::Compose ( const Character& aCharacter )
    {
        if ( aCharacter.mParts.empty() )
        {
            throw std::runtime_error ( "Select at least one character part." );
        }
        std::ostringstream identity;
        identity << Key ( "character/" );
        std::set<std::string> selected ( aCharacter.mParts.begin(), aCharacter.mParts.end() );
        if ( selected.size() != aCharacter.mParts.size() )
        {
            throw std::runtime_error ( "A character cannot name the same part more than once." );
        }
        for ( const auto& name : selected )
        {
            identity << name << ';';
        }
        for ( const auto& color : aCharacter.mPalette.mColors )
        {
            identity << color.mU << ',' << color.mV << ':' << color.mValue << ';';
        }
        const ResourceId model_id{"Model", identity.str() };
        if ( GetResource ( model_id.GetPath() ).GetRaw() )
        {
            return model_id;
        }
        ModelMsg model_message;
        std::set<std::string> slots;
        for ( const auto& name : selected )
        {
            const auto part = std::find_if ( mParts.begin(), mParts.end(), [&name] ( const Part & aPart )
            {
                return aPart.mName == name;
            } );
            if ( part == mParts.end() )
            {
                throw std::runtime_error ( "Unavailable character part: " + name );
            }
            if ( !slots.insert ( part->mSlot ).second )
            {
                throw std::runtime_error ( "More than one part selected for slot " + part->mSlot );
            }
            model_message.add_assembly()->mutable_mesh()->set_id ( ImportMesh ( *part ).GetPath() );
        }
        const auto pixels = Paint ( aCharacter.mPalette );
        auto texture = std::make_unique<Texture>();
        texture->Resize ( 32, 32, pixels.data(), Texture::Format::RGBA, Texture::Type::UNSIGNED_BYTE );
        const ResourceId texture_id{"Texture", identity.str() + "/palette"};
        StoreResource ( texture_id.GetPath(), UniqueAnyPtr{std::move ( texture ) } );
        auto material = std::make_unique<Material>();
        material->LoadFromPBMsg ( MakeMaterial ( texture_id ) );
        const ResourceId material_id{"Material", identity.str() + "/material"};
        StoreResource ( material_id.GetPath(), UniqueAnyPtr{std::move ( material ) } );
        model_message.mutable_skeleton()->set_id ( mSkeleton.GetPath() );
        model_message.mutable_default_pipeline()->set_path ( mPipeline );
        model_message.mutable_default_material()->set_id ( material_id.GetPath() );
        mSkeleton.Store();
        for ( const auto& animation : mAnimations )
        {
            auto* reference = model_message.add_animation();
            reference->set_name ( animation.first );
            reference->mutable_reference()->set_path ( GetResourceString ( animation.second.GetPath() ) );
        }
        auto model = std::make_unique<Model>();
        model->LoadFromPBMsg ( model_message );
        StoreResource ( model_id.GetPath(), UniqueAnyPtr{std::move ( model ) } );
        return model_id;
    }

    void SideKickLibrary::Export ( const Character& aCharacter, const std::filesystem::path& aDirectory )
    {
        Compose ( aCharacter );
        if ( std::filesystem::exists ( aDirectory ) && !std::filesystem::is_empty ( aDirectory ) )
        {
            throw std::runtime_error ( "Native export requires an empty destination directory." );
        }
        ModelMsg model;
        model.mutable_default_pipeline()->set_path ( mPipeline );
        model.mutable_skeleton()->set_path ( "skeletons/character.skl" );
        model.mutable_default_material()->set_path ( "materials/character.mtl" );
        for ( const auto& name : aCharacter.mParts )
        {
            if ( name.empty() || !std::all_of ( name.begin(), name.end(), [] ( unsigned char aCharacter )
        {
            return std::isalnum ( aCharacter ) || aCharacter == '_' || aCharacter == '-';
            } ) )
            {
                throw std::runtime_error ( "Unsafe character part filename." );
            }
            const std::string filename = "meshes/" + name + ".msh";
            const auto message = mMeshes.find ( name );
            if ( message != mMeshes.end() )
            {
                WriteMessage ( aDirectory / filename, "AEONMSH", message->second );
            }
            else
            {
                const auto part = std::find_if ( mParts.begin(), mParts.end(), [&name] ( const Part & aPart )
                {
                    return aPart.mName == name;
                } );
                CopyResource ( GetResourceString ( part->mMesh.GetPath() ), aDirectory / filename );
            }
            model.add_assembly()->mutable_mesh()->set_path ( filename );
        }
        if ( mSkeletonMessage.joint_size() != 0 )
        {
            WriteMessage ( aDirectory / "skeletons/character.skl", "AEONSKL", mSkeletonMessage );
        }
        else
        {
            CopyResource ( mNativeSkeleton, aDirectory / "skeletons/character.skl" );
        }
        for ( const auto& animation : mAnimations )
        {
            const std::string filename = "animations/" + std::to_string ( animation.second.GetPath() ) + ".anm";
            CopyResource ( GetResourceString ( animation.second.GetPath() ), aDirectory / filename );
            auto* reference = model.add_animation();
            reference->set_name ( animation.first );
            reference->mutable_reference()->set_path ( filename );
        }
        const auto pixels = Paint ( aCharacter.mPalette );
        std::filesystem::create_directories ( aDirectory / "textures" );
        png_image image{};
        image.version = PNG_IMAGE_VERSION;
        image.width = image.height = 32;
        image.format = PNG_FORMAT_RGBA;
        if ( !png_image_write_to_file ( &image, ( aDirectory / "textures/palette.png" ).string().c_str(), 0, pixels.data(), 0, nullptr ) )
        {
            const std::string error = image.message;
            png_image_free ( &image );
            throw std::runtime_error ( "Unable to export palette: " + error );
        }
        png_image_free ( &image );
        MaterialMsg material = MakeMaterial ( {} );
        material.mutable_sampler ( 0 )->mutable_image()->set_path ( "textures/palette.png" );
        WriteMessage ( aDirectory / "materials/character.mtl", "AEONMTL", material );
        WriteMessage ( aDirectory / "character.mdl", "AEONMDL", model );
    }

    const std::vector<SideKick::Part>& SideKickLibrary::GetParts() const
    {
        return mParts;
    }
    const std::vector<SideKick::Preset>& SideKickLibrary::GetPresets() const
    {
        return mPresets;
    }
    const std::vector<SideKick::Palette>& SideKickLibrary::GetPalettes() const
    {
        return mPalettes;
    }
    const std::vector<std::filesystem::path>& SideKickLibrary::GetPackages() const
    {
        return mPackages;
    }
    const std::filesystem::path& SideKickLibrary::GetDatabase() const
    {
        return mDatabase;
    }
    const std::vector<std::string>& SideKickLibrary::GetWarnings() const
    {
        return mWarnings;
    }

    std::vector<std::string> SideKickLibrary::GetAnimations() const
    {
        std::vector<std::string> names;
        for ( const auto& animation : mAnimations )
        {
            names.push_back ( animation.first );
        }
        return names;
    }

    void SideKickLibrary::Unload()
    {
        ++mGeneration;
        mParts.clear();
        mPresets.clear();
        mSourcePresets.clear();
        mPalettes.clear();
        mDatabasePalettes.clear();
        mColors.clear();
        mAssets.clear();
        mAnimations.clear();
        mWarnings.clear();
        mMeshes.clear();
        mBones.clear();
        mSkeletonMessage.Clear();
        mSkeleton = {};
        mNativeSkeleton.clear();
        mPipeline = "shaders/clustered_phong";
        mPackages.clear();
        mDatabase.clear();
        mNativeLibrary = false;
    }
}