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
#ifndef AEONGAMES_SIDEKICKLIBRARY_H
#define AEONGAMES_SIDEKICKLIBRARY_H

#include "aeongames/SideKick.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "mesh.pb.h"
#include "skeleton.pb.h"
#include <map>
#include <unordered_map>

struct archive;

namespace AeonGames
{
    class SideKickLibrary final : public SideKick
    {
    public:
        void LoadFromMemory ( const void* aBuffer, size_t aBufferSize ) override;
        void Unload() override;
        void ImportPackage ( const std::filesystem::path& aPackage ) override;
        void OpenDatabase ( const std::filesystem::path& aDatabase ) override;
        const std::vector<Part>& GetParts() const override;
        const std::vector<Preset>& GetPresets() const override;
        const std::vector<Palette>& GetPalettes() const override;
        std::vector<std::string> GetAnimations() const override;
        const std::vector<std::string>& GetWarnings() const override;
        const std::vector<std::filesystem::path>& GetPackages() const override;
        const std::filesystem::path& GetDatabase() const override;
        ResourceId Compose ( const Character& aCharacter ) override;
        void Export ( const Character& aCharacter, const std::filesystem::path& aDirectory ) override;

    private:
        struct Asset
        {
            std::string mPath;
            std::vector<uint8_t> mBytes;
        };
        void ReadArchive ( ::archive* aArchive, const std::string& aSource );
        void RefreshPresets();
        ResourceId ImportMesh ( Part& aPart );
        std::string Key ( const std::string& aName ) const;
        std::vector<Part> mParts;
        std::vector<Preset> mPresets;
        std::vector<Preset> mSourcePresets;
        std::vector<Palette> mPalettes;
        std::vector<Palette> mDatabasePalettes;
        std::map<int64_t, Color> mColors;
        std::unordered_map<std::string, Asset> mAssets;
        std::map<std::string, ResourceId> mAnimations;
        std::vector<std::string> mWarnings;
        std::unordered_map<std::string, MeshMsg> mMeshes;
        std::unordered_map<std::string, uint32_t> mBones;
        SkeletonMsg mSkeletonMessage;
        ResourceId mSkeleton;
        std::string mNativeSkeleton;
        std::string mPipeline{"shaders/clustered_phong"};
        std::vector<std::filesystem::path> mPackages;
        std::filesystem::path mDatabase;
        uint64_t mGeneration{};
        bool mNativeLibrary{false};
    };
}
#endif