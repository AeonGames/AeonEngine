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
#include "aeongames/SideKick.hpp"
#include "aeongames/Database.hpp"
#include "aeongames/Material.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/Model.hpp"
#include "aeongames/Skeleton.hpp"
#include "aeongames/StringId.hpp"
#include "aeongames/Texture.hpp"
#include "animation.pb.h"
#include "skeleton.pb.h"
#include "material.pb.h"
#include <gtest/gtest.h>
#include <archive.h>
#include <archive_entry.h>
#include <assimp/Exporter.hpp>
#include <assimp/scene.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <sstream>

namespace AeonGames
{
    namespace
    {
        std::string TriangleFbx ( bool aExtraJoint = false )
        {
            aiScene scene;
            scene.mRootNode = new aiNode ( "Scene" );
            scene.mRootNode->mNumChildren = 2;
            scene.mRootNode->mChildren = new aiNode*[2] {new aiNode ( "root" ), new aiNode ( "mesh" ) };
            for ( unsigned int index = 0; index < 2; ++index )
            {
                scene.mRootNode->mChildren[index]->mParent = scene.mRootNode;
            }
            scene.mRootNode->mChildren[1]->mNumMeshes = 1;
            scene.mRootNode->mChildren[1]->mMeshes = new unsigned int[1] {0};
            scene.mNumMaterials = 1;
            scene.mMaterials = new aiMaterial*[1] {new aiMaterial};
            scene.mNumMeshes = 1;
            scene.mMeshes = new aiMesh*[1] {new aiMesh};
            aiMesh& mesh = *scene.mMeshes[0];
            mesh.mPrimitiveTypes = aiPrimitiveType_TRIANGLE;
            mesh.mNumVertices = 3;
            mesh.mVertices = new aiVector3D[3] {{0, 0, 0}, {100, 0, 0}, {0, 200, 0}};
            mesh.mNormals = new aiVector3D[3] {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
            mesh.mTextureCoords[0] = new aiVector3D[3] {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
            mesh.mNumUVComponents[0] = 2;
            mesh.mNumFaces = 1;
            mesh.mFaces = new aiFace[1];
            mesh.mFaces[0].mNumIndices = 3;
            mesh.mFaces[0].mIndices = new unsigned int[3] {0, 1, 2};
            mesh.mNumBones = 1;
            mesh.mBones = new aiBone*[1] {new aiBone};
            mesh.mBones[0]->mName = aiString ( aExtraJoint ? "hair_dyn" : "root" );
            if ( aExtraJoint )
            {
                aiNode* root = scene.mRootNode->mChildren[0];
                root->mNumChildren = 1;
                root->mChildren = new aiNode*[1] {new aiNode ( "hair_dyn" ) };
                root->mChildren[0]->mParent = root;
            }
            mesh.mBones[0]->mNumWeights = 3;
            mesh.mBones[0]->mWeights = new aiVertexWeight[3] {{0, 1}, {1, 1}, {2, 1}};
            Assimp::Exporter exporter;
            const aiExportDataBlob* blob = exporter.ExportToBlob ( &scene, "fbxa" );
            if ( !blob )
            {
                throw std::runtime_error ( exporter.GetErrorString() );
            }
            return {static_cast<const char*> ( blob->data ), blob->size};
        }

        std::vector<uint8_t> Tar ( const std::vector<std::pair<std::string, std::string>>& aEntries )
        {
            std::vector<uint8_t> bytes ( 4 * 1024 * 1024 );
            size_t used{};
            std::unique_ptr<archive, decltype ( &archive_write_free ) > output{archive_write_new(), archive_write_free};
            archive_write_set_format_pax_restricted ( output.get() );
            archive_write_add_filter_gzip ( output.get() );
            if ( archive_write_open_memory ( output.get(), bytes.data(), bytes.size(), &used ) != ARCHIVE_OK )
            {
                throw std::runtime_error ( "Unable to create synthetic Unity package." );
            }
            for ( const auto& record : aEntries )
            {
                std::unique_ptr<archive_entry, decltype ( &archive_entry_free ) > entry{archive_entry_new(), archive_entry_free};
                archive_entry_set_pathname ( entry.get(), record.first.c_str() );
                archive_entry_set_filetype ( entry.get(), AE_IFREG );
                archive_entry_set_perm ( entry.get(), 0644 );
                archive_entry_set_size ( entry.get(), record.second.size() );
                if ( archive_write_header ( output.get(), entry.get() ) != ARCHIVE_OK ||
                     archive_write_data ( output.get(), record.second.data(), record.second.size() ) != static_cast<la_ssize_t> ( record.second.size() ) )
                {
                    throw std::runtime_error ( "Unable to write synthetic Unity package." );
                }
            }
            if ( archive_write_close ( output.get() ) != ARCHIVE_OK )
            {
                throw std::runtime_error ( "Unable to close synthetic Unity package." );
            }
            bytes.resize ( used );
            return bytes;
        }

        std::vector<uint8_t> TestPackage()
        {
            const std::string recipe = "Name: Test\nParts:\n- Name: SK_TEST_BASE_01_01HEAD_HU01\n  PartType: Head\nColorRows: []\n";
            return Tar (
            {
                {"00000000000000000000000000000001/asset", TriangleFbx() },
                {"00000000000000000000000000000001/pathname", "Assets/Test/SK_TEST_BASE_01_01HEAD_HU01.fbx\n"},
                {"00000000000000000000000000000002/asset", recipe},
                {"00000000000000000000000000000002/pathname", "Assets/Test/Test.sk\n"}
            } );
        }

        class TemporaryResources
        {
        public:
            TemporaryResources() : mOriginal{GetResourcePath() }
            {
                mRoot = std::filesystem::temp_directory_path() /
                        ( "aeon-sidekick-tests-" + std::to_string ( std::chrono::steady_clock::now().time_since_epoch().count() ) );
                if ( !std::filesystem::create_directory ( mRoot ) )
                {
                    throw std::runtime_error ( "Unable to create test directory." );
                }
            }
            ~TemporaryResources()
            {
                SetResourcePath ( mOriginal );
                std::error_code error;
                std::filesystem::remove_all ( mRoot, error );
            }
            void Mount ( const std::filesystem::path& aDirectory ) const
            {
                auto paths = mOriginal;
                paths.insert ( paths.begin(), aDirectory.string() );
                SetResourcePath ( paths );
            }
            std::filesystem::path mRoot;
        private:
            std::vector<std::string> mOriginal;
        };

        template<typename Message>
        void WriteNative ( const std::filesystem::path& aFile, const char* aMagic, const Message& aMessage )
        {
            std::filesystem::create_directories ( aFile.parent_path() );
            std::ofstream output{aFile, std::ios::binary};
            if ( !output || !output.write ( aMagic, 8 ) || !aMessage.SerializeToOstream ( &output ) || !output.flush() )
            {
                throw std::runtime_error ( "Unable to write native test fixture." );
            }
        }

        void NativeAnimationFixture ( TemporaryResources& aResources, size_t aSkeletonJoints, size_t aClipJoints )
        {
            const std::string prefix = "fixture-" + std::to_string ( GetNextConsecutiveId() );
            SkeletonMsg skeleton;
            for ( size_t index = 0; index < aSkeletonJoints; ++index )
            {
                auto* joint = skeleton.add_joint();
                joint->set_name ( index == 0 ? "root" : "child" );
                joint->set_parentindex ( static_cast<int32_t> ( index ) - 1 );
                joint->mutable_scale()->set_x ( 1 );
                joint->mutable_scale()->set_y ( 1 );
                joint->mutable_scale()->set_z ( 1 );
                joint->mutable_invertedscale()->CopyFrom ( joint->scale() );
                joint->mutable_rotation()->set_w ( 1 );
                joint->mutable_invertedrotation()->set_w ( 1 );
            }
            AnimationMsg clip;
            clip.set_framerate ( 30 );
            clip.set_duration ( 1 );
            auto* frame = clip.add_frame();
            for ( size_t index = 0; index < aClipJoints; ++index )
            {
                auto* bone = frame->add_bone();
                bone->mutable_scale()->set_x ( 1 );
                bone->mutable_scale()->set_y ( 1 );
                bone->mutable_scale()->set_z ( 1 );
                bone->mutable_rotation()->set_w ( 1 );
            }
            const std::string skeleton_path = prefix + "/skeleton.skl";
            const std::string clip_path = prefix + "/idle.anm";
            WriteNative ( aResources.mRoot / skeleton_path, "AEONSKL", skeleton );
            WriteNative ( aResources.mRoot / clip_path, "AEONANM", clip );
            auto database = ConstructDatabase ( StringId{"SQLite"} );
            if ( !database )
            {
                throw std::runtime_error ( "SQLite test backend is unavailable." );
            }
            database->Open ( ( aResources.mRoot / "library.db" ).string(), Database::OpenMode::ReadWriteCreate );
            database->Execute (
                "CREATE TABLE character_library(id INTEGER, skeleton TEXT, pipeline TEXT, material TEXT DEFAULT '');"
                "INSERT INTO character_library(id,skeleton,pipeline) VALUES(1,'" + skeleton_path + "','shaders/clustered_phong');"
                "CREATE TABLE character_part(id INTEGER, part_type_id INTEGER, name TEXT, mesh TEXT);"
                "CREATE TABLE character_part_type(id INTEGER, code TEXT);"
                "CREATE TABLE character_animation(name TEXT,path TEXT);"
                "INSERT INTO character_animation VALUES('Idle','" + clip_path + "');"
                "CREATE TABLE character_color_slot(id INTEGER,name TEXT,u INTEGER,v INTEGER);"
                "CREATE TABLE character_palette(id INTEGER,name TEXT,species_id INTEGER DEFAULT 1);"
                "CREATE TABLE character_palette_entry(palette_id INTEGER,slot_id INTEGER,color INTEGER);"
                "CREATE TABLE character_outfit(id INTEGER,name TEXT);"
                "CREATE TABLE character_outfit_part(outfit_id INTEGER,part_id INTEGER);" );
            database.reset();
            aResources.Mount ( aResources.mRoot );
        }

        class SideKickTest : public ::testing::Test
        {
        protected:
            void SetUp() override
            {
                mResource = ConstructResource ( ResourceId{"SideKick", uint32_t{0}} );
                mSource = mResource.Get<SideKick>();
                ASSERT_NE ( mSource, nullptr );
            }
            void LoadTriangle()
            {
                const auto bytes = TestPackage();
                mSource->LoadFromMemory ( bytes.data(), bytes.size() );
            }
            SideKick::Character Character() const
            {
                return {"Test", {"SK_TEST_BASE_01_01HEAD_HU01"}, mSource->GetPalettes().front() };
            }
            UniqueAnyPtr mResource;
            SideKick* mSource{};
        };
    }

    TEST_F ( SideKickTest, CombinesComplementaryPaletteRegions )
    {
        TemporaryResources resources;
        NativeAnimationFixture ( resources, 1, 1 );
        auto database = ConstructDatabase ( StringId{"SQLite"} );
        ASSERT_NE ( database, nullptr );
        database->Open ( ( resources.mRoot / "library.db" ).string(), Database::OpenMode::ReadWriteCreate );
        database->Execute (
            "INSERT INTO character_color_slot VALUES(1,'Skin',0,5),(2,'Torso',8,5),(3,'Legs',8,10);"
            "INSERT INTO character_palette(id,name,species_id) VALUES(1,'Skin',1),(2,'Uniform',1),(3,'Uniform',1),(4,'Uniform',2);"
            "INSERT INTO character_palette_entry VALUES(1,1,12615744),(2,2,16711680),(3,3,255),(4,3,65280);" );
        database.reset();
        mSource->OpenDatabase ( resources.mRoot / "library.db" );
        EXPECT_EQ ( mSource->GetPalettes().size(), 3u );
        const auto uniform = std::find_if ( mSource->GetPalettes().begin(), mSource->GetPalettes().end(), [] ( const SideKick::Palette & aPalette )
        {
            return aPalette.mName == "Uniform";
        } );
        ASSERT_NE ( uniform, mSource->GetPalettes().end() );
        ASSERT_EQ ( uniform->mColors.size(), 2u );
        EXPECT_EQ ( uniform->mColors[0].mName, "Torso" );
        EXPECT_EQ ( uniform->mColors[0].mValue, 0xff0000u );
        EXPECT_EQ ( uniform->mColors[1].mName, "Legs" );
        EXPECT_EQ ( uniform->mColors[1].mValue, 0x0000ffu );
    }

    TEST_F ( SideKickTest, ApplyingRegionalPalettesPreservesOtherAtlasSlots )
    {
        SideKick::Palette palette{"Uniform", {{1, "Skin", 0, 5, 0xc08060},
                {2, "Torso", 8, 5, 0xff0000}, {3, "Legs", 8, 10, 0x0000ff}
            }};
        palette.Apply ( {"Skin", {{91, "Skin", 0, 5, 0x604030}, {4, "Hair", 1, 4, 0x201010}}} );
        ASSERT_EQ ( palette.mColors.size(), 4u );
        EXPECT_EQ ( palette.mName, "Skin" );
        EXPECT_EQ ( palette.mColors[0].mValue, 0x604030u );
        EXPECT_EQ ( palette.mColors[1].mValue, 0xff0000u );
        EXPECT_EQ ( palette.mColors[2].mValue, 0x0000ffu );
        EXPECT_EQ ( palette.mColors[3].mValue, 0x201010u );
        palette.Apply ( {"Materials", {{5, "Metal", 9, 5, 0x808090}}} );
        ASSERT_EQ ( palette.mColors.size(), 5u );
        EXPECT_EQ ( palette.mColors[0].mValue, 0x604030u );
        EXPECT_EQ ( palette.mColors[1].mValue, 0xff0000u );
        EXPECT_EQ ( palette.mColors[2].mValue, 0x0000ffu );
        palette.Apply ( {"Uniform", {{2, "Torso", 8, 5, 0x00ff00}, {3, "Legs", 8, 10, 0xff00ff}}} );
        EXPECT_EQ ( palette.mColors.size(), 5u );
        EXPECT_EQ ( palette.mColors[0].mValue, 0x604030u );
        EXPECT_EQ ( palette.mColors[1].mValue, 0x00ff00u );
        EXPECT_EQ ( palette.mColors[2].mValue, 0xff00ffu );
    }

    TEST_F ( SideKickTest, SeedsCompleteColoursFromTheNativeMaterialAtlas )
    {
        for ( const auto format :
              {
                  Texture::Format::RGB, Texture::Format::RGBA
              } )
        {
            TemporaryResources resources;
            NativeAnimationFixture ( resources, 1, 1 );
            const size_t channels = format == Texture::Format::RGBA ? 4 : 3;
            std::vector<uint8_t> pixels ( 32 * 32 * channels, 255 );
            const size_t skin = ( 21 * 32 ) * channels;
            const size_t metal = ( 21 * 32 + 16 ) * channels;
            pixels[skin] = 0xc0;
            pixels[skin + 1] = 0x80;
            pixels[skin + 2] = 0x60;
            pixels[metal] = 0x20;
            pixels[metal + 1] = 0x40;
            pixels[metal + 2] = 0x80;
            auto texture = std::make_unique<Texture>();
            texture->Resize ( 32, 32, pixels.data(), format, Texture::Type::UNSIGNED_BYTE );
            const std::string prefix = "palette-fixture-" + std::to_string ( GetNextConsecutiveId() );
            const ResourceId texture_id{"Texture", prefix + "/palette"};
            StoreResource ( texture_id.GetPath(), UniqueAnyPtr{std::move ( texture ) } );
            MaterialMsg message;
            auto* sampler = message.add_sampler();
            sampler->set_name ( "DiffuseMap" );
            sampler->mutable_image()->set_id ( texture_id.GetPath() );
            auto material = std::make_unique<Material>();
            material->LoadFromPBMsg ( message );
            const ResourceId material_id{"Material", prefix + "/material"};
            StoreResource ( material_id.GetPath(), UniqueAnyPtr{std::move ( material ) } );
            auto database = ConstructDatabase ( StringId{"SQLite"} );
            database->Open ( ( resources.mRoot / "library.db" ).string(), Database::OpenMode::ReadWriteCreate );
            database->Execute ( "UPDATE character_library SET material='" + prefix + "/material';"
                                "INSERT INTO character_color_slot VALUES(1,'Skin',0,5),(2,'Metal',8,5);" );
            database.reset();
            mSource->OpenDatabase ( resources.mRoot / "library.db" );
            ASSERT_EQ ( mSource->GetPalettes().size(), 1u );
            const auto& defaults = mSource->GetPalettes().front();
            EXPECT_EQ ( defaults.mName, "Default" );
            ASSERT_EQ ( defaults.mColors.size(), 2u );
            EXPECT_EQ ( defaults.mColors[0].mValue, 0xc08060u );
            EXPECT_EQ ( defaults.mColors[1].mValue, 0x204080u );
        }
    }

    TEST_F ( SideKickTest, RejectsInvalidArchive )
    {
        EXPECT_THROW ( mSource->LoadFromMemory ( "invalid", 7 ), std::runtime_error );
        EXPECT_TRUE ( mSource->GetParts().empty() );
    }

    TEST_F ( SideKickTest, RejectsArchiveTraversal )
    {
        const auto bytes = Tar ( {{"../asset", "data"}} );
        EXPECT_THROW ( mSource->LoadFromMemory ( bytes.data(), bytes.size() ), std::runtime_error );
    }

    TEST_F ( SideKickTest, RejectsUnsafeAssetPathname )
    {
        const auto bytes = Tar ( {{"guid/pathname", "../../outside.fbx"}, {"guid/asset", "data"}} );
        EXPECT_THROW ( mSource->LoadFromMemory ( bytes.data(), bytes.size() ), std::runtime_error );
    }

    TEST_F ( SideKickTest, IndexesRecipesWithoutCookingUnusedMeshes )
    {
        LoadTriangle();
        ASSERT_EQ ( mSource->GetParts().size(), 1u );
        EXPECT_EQ ( mSource->GetParts().front().mSlot, "HEAD" );
        EXPECT_EQ ( mSource->GetParts().front().mMesh.GetPath(), 0u );
        ASSERT_EQ ( mSource->GetPresets().size(), 1u );
        EXPECT_EQ ( mSource->GetPresets().front().mMissingParts, 0u );
        EXPECT_FALSE ( mSource->GetPresets().front().mFullBody );
    }

    TEST_F ( SideKickTest, ComposesNativeSkinnedResourcesInMemory )
    {
        LoadTriangle();
        const ResourceId resource = mSource->Compose ( Character() );
        const Model* model = resource.Get<Model>();
        ASSERT_NE ( model, nullptr );
        ASSERT_EQ ( model->GetAssemblies().size(), 1u );
        ASSERT_NE ( model->GetSkeleton(), nullptr );
        EXPECT_EQ ( model->GetSkeleton()->GetJoints().size(), 1u );
        const Mesh* mesh = std::get<0> ( model->GetAssemblies().front() ).Get<Mesh>();
        ASSERT_NE ( mesh, nullptr );
        EXPECT_EQ ( mesh->GetStride(), 64u );
        EXPECT_EQ ( mesh->GetVertexCount(), 3u );
        EXPECT_EQ ( mesh->GetIndexCount(), 3u );
        EXPECT_NEAR ( mesh->GetAABB().GetRadii().GetZ() * 2, 2.0f, 0.01f );
        const auto& vertices = mesh->GetVertexBuffer();
        for ( size_t vertex = 0; vertex < mesh->GetVertexCount(); ++vertex )
        {
            EXPECT_EQ ( std::accumulate ( vertices.begin() + vertex * 64 + 60,
                                          vertices.begin() + vertex * 64 + 64, uint32_t{0} ), 255u );
        }
        EXPECT_EQ ( mSource->Compose ( Character() ).Get<Model>(), model );
    }

    TEST_F ( SideKickTest, RecoloursWithoutDuplicatingMeshes )
    {
        LoadTriangle();
        const Model* original = mSource->Compose ( Character() ).Get<Model>();
        auto character = Character();
        character.mPalette.mColors = {{1, "Test", 1, 1, 0x123456}};
        const Model* recolored = mSource->Compose ( character ).Get<Model>();
        ASSERT_NE ( original, nullptr );
        ASSERT_NE ( recolored, nullptr );
        EXPECT_NE ( original, recolored );
        EXPECT_EQ ( std::get<0> ( original->GetAssemblies().front() ).GetPath(),
                    std::get<0> ( recolored->GetAssemblies().front() ).GetPath() );
        Material* material = std::get<2> ( recolored->GetAssemblies().front() ).Get<Material>();
        ASSERT_NE ( material, nullptr );
        Texture* texture = material->GetSampler ( "DiffuseMap" ).Get<Texture>();
        ASSERT_NE ( texture, nullptr );
        const size_t offset = ( 29 * 32 + 2 ) * 4;
        EXPECT_EQ ( texture->GetPixels() [offset], 0x12 );
        EXPECT_EQ ( texture->GetPixels() [offset + 1], 0x34 );
        EXPECT_EQ ( texture->GetPixels() [offset + 2], 0x56 );
    }

    TEST_F ( SideKickTest, RejectsUnavailableAndEmptyCharacters )
    {
        LoadTriangle();
        auto character = Character();
        character.mParts.clear();
        EXPECT_THROW ( mSource->Compose ( character ), std::runtime_error );
        character.mParts = {"missing"};
        EXPECT_THROW ( mSource->Compose ( character ), std::runtime_error );
        character = Character();
        character.mParts.push_back ( character.mParts.front() );
        EXPECT_THROW ( mSource->Compose ( character ), std::runtime_error );
        character = Character();
        character.mPalette.mColors.front().mU = 16;
        EXPECT_THROW ( mSource->Compose ( character ), std::runtime_error );
    }

    TEST_F ( SideKickTest, PreservesExtraPartJointsAndExistingModels )
    {
        const auto bytes = Tar (
        {
            {"head/asset", TriangleFbx() }, {"head/pathname", "Assets/SK_TEST_BASE_01_01HEAD_HU01.fbx"},
            {"hair/asset", TriangleFbx ( true ) }, {"hair/pathname", "Assets/SK_TEST_BASE_01_02HAIR_HU01.fbx"}
        } );
        mSource->LoadFromMemory ( bytes.data(), bytes.size() );
        auto character = Character();
        const Model* head = mSource->Compose ( character ).Get<Model>();
        ASSERT_NE ( head, nullptr );
        ASSERT_EQ ( head->GetSkeleton()->GetJoints().size(), 1u );
        character.mParts.push_back ( "SK_TEST_BASE_01_02HAIR_HU01" );
        const Model* combined = mSource->Compose ( character ).Get<Model>();
        ASSERT_NE ( combined, nullptr );
        ASSERT_EQ ( combined->GetSkeleton()->GetJoints().size(), 2u );
        EXPECT_EQ ( head->GetSkeleton()->GetJoints().size(), 1u );
        EXPECT_EQ ( combined->GetSkeleton()->GetJoints() [1].GetParent(), &combined->GetSkeleton()->GetJoints() [0] );
        ASSERT_EQ ( combined->GetAssemblies().size(), 2u );
        const Mesh* hair = std::get<0> ( combined->GetAssemblies() [1] ).Get<Mesh>();
        ASSERT_NE ( hair, nullptr );
        EXPECT_EQ ( hair->GetVertexBuffer() [56], 1u );
    }

    TEST_F ( SideKickTest, NativeExportReloadsThroughTheEngineResourceSystem )
    {
        LoadTriangle();
        auto character = Character();
        character.mPalette.mColors = {{1, "Test", 1, 1, 0x123456}};
        const Model* original = mSource->Compose ( character ).Get<Model>();
        TemporaryResources resources;
        const auto destination = resources.mRoot / "export";
        mSource->Export ( character, destination );
        EXPECT_THROW ( mSource->Export ( character, destination ), std::runtime_error );
        resources.Mount ( destination );
        const ResourceId exported{"Model", "character.mdl"};
        const Model* reloaded = exported.Get<Model>();
        ASSERT_NE ( reloaded, nullptr );
        ASSERT_EQ ( reloaded->GetAssemblies().size(), 1u );
        ASSERT_NE ( reloaded->GetSkeleton(), nullptr );
        EXPECT_EQ ( reloaded->GetSkeleton()->GetJoints().size(), original->GetSkeleton()->GetJoints().size() );
        const Mesh* original_mesh = std::get<0> ( original->GetAssemblies().front() ).Get<Mesh>();
        const Mesh* reloaded_mesh = std::get<0> ( reloaded->GetAssemblies().front() ).Get<Mesh>();
        ASSERT_NE ( original_mesh, nullptr );
        ASSERT_NE ( reloaded_mesh, nullptr );
        EXPECT_EQ ( reloaded_mesh->GetVertexBuffer(), original_mesh->GetVertexBuffer() );
        EXPECT_EQ ( reloaded_mesh->GetIndexBuffer(), original_mesh->GetIndexBuffer() );
        Material* material = std::get<2> ( reloaded->GetAssemblies().front() ).Get<Material>();
        ASSERT_NE ( material, nullptr );
        const Texture* palette = material->GetSampler ( "DiffuseMap" ).Get<Texture>();
        ASSERT_NE ( palette, nullptr );
        EXPECT_EQ ( palette->GetWidth(), 32u );
        const size_t offset = ( 29 * 32 + 2 ) * 4;
        EXPECT_EQ ( palette->GetPixels() [offset], 0x12 );
        EXPECT_EQ ( palette->GetPixels() [offset + 1], 0x34 );
        EXPECT_EQ ( palette->GetPixels() [offset + 2], 0x56 );
        exported.Dispose();
    }

    TEST_F ( SideKickTest, SkipsIncompatibleNativeAnimationDimensions )
    {
        TemporaryResources resources;
        NativeAnimationFixture ( resources, 2, 1 );
        mSource->OpenDatabase ( resources.mRoot / "library.db" );
        EXPECT_TRUE ( mSource->GetAnimations().empty() );
        ASSERT_EQ ( mSource->GetWarnings().size(), 1u );
        EXPECT_NE ( mSource->GetWarnings().front().find ( "Idle skipped" ), std::string::npos );
        LoadTriangle();
        EXPECT_TRUE ( mSource->GetWarnings().empty() );
    }

    TEST_F ( SideKickTest, KeepsCompatibleNativeAnimations )
    {
        TemporaryResources resources;
        NativeAnimationFixture ( resources, 1, 1 );
        mSource->OpenDatabase ( resources.mRoot / "library.db" );
        EXPECT_EQ ( mSource->GetAnimations(), std::vector<std::string> {"Idle"} );
        EXPECT_TRUE ( mSource->GetWarnings().empty() );
    }

    TEST_F ( SideKickTest, ReloadingASourceDoesNotReuseOrReplaceOldModels )
    {
        LoadTriangle();
        const ResourceId original_id = mSource->Compose ( Character() );
        const Model* original = original_id.Get<Model>();
        const uint32_t original_mesh = std::get<0> ( original->GetAssemblies().front() ).GetPath();
        mSource->Unload();
        LoadTriangle();
        const ResourceId reloaded_id = mSource->Compose ( Character() );
        const Model* reloaded = reloaded_id.Get<Model>();
        EXPECT_NE ( original_id.GetPath(), reloaded_id.GetPath() );
        EXPECT_NE ( original, reloaded );
        EXPECT_NE ( original_mesh, std::get<0> ( reloaded->GetAssemblies().front() ).GetPath() );
        EXPECT_EQ ( original_id.Get<Model>(), original );
    }

    TEST_F ( SideKickTest, ImportsLocalLicensedPackagesWhenRequested )
    {
        const char* packages = std::getenv ( "AEON_SIDEKICK_TEST_PACKAGES" );
        if ( !packages )
        {
            GTEST_SKIP() << "Set AEON_SIDEKICK_TEST_PACKAGES to semicolon-separated local Unity packages.";
        }
        if ( const char * database = std::getenv ( "AEON_SIDEKICK_TEST_DATABASE" ) )
        {
            mSource->OpenDatabase ( database );
        }
        std::istringstream inputs{packages};
        std::string filename;
        while ( std::getline ( inputs, filename, ';' ) )
        {
            mSource->ImportPackage ( filename );
        }
        EXPECT_GT ( mSource->GetParts().size(), 100u );
        const auto preset = std::find_if ( mSource->GetPresets().begin(), mSource->GetPresets().end(), [] ( const SideKick::Preset & aPreset )
        {
            return aPreset.mMissingParts == 0 && aPreset.mFullBody;
        } );
        ASSERT_NE ( preset, mSource->GetPresets().end() );
        const Model* model = mSource->Compose ( {preset->mName, preset->mParts, preset->mPalette} ).Get<Model>();
        ASSERT_NE ( model, nullptr );
        ASSERT_NE ( model->GetSkeleton(), nullptr );
        EXPECT_GE ( model->GetSkeleton()->GetJoints().size(), 80u );
        AABB bounds;
        for ( const auto& assembly : model->GetAssemblies() )
        {
            const Mesh* mesh = std::get<0> ( assembly ).Get<Mesh>();
            ASSERT_NE ( mesh, nullptr );
            EXPECT_EQ ( mesh->GetStride(), 64u );
            bounds += mesh->GetAABB();
        }
        EXPECT_GT ( bounds.GetRadii().GetZ() * 2, 0.5f );
        EXPECT_LT ( bounds.GetRadii().GetZ() * 2, 4.0f );
        std::cout << std::dec << "Imported " << mSource->GetParts().size() << " parts; composed "
                  << model->GetAssemblies().size() << " meshes, " << model->GetSkeleton()->GetJoints().size()
                  << " joints, height " << bounds.GetRadii().GetZ() * 2 << " m\n";
    }
}