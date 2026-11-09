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
#ifndef AEONGAMES_SIDEKICK_H
#define AEONGAMES_SIDEKICK_H

#include <cstdint>
#include "Resource.hpp"
#include "ResourceId.hpp"
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace AeonGames
{
    /** @brief Resource-plugin interface for modular SIDEKICK character sources. */
    class SideKick : public Resource
    {
    public:
        /** @brief An available body, clothing, or accessory mesh. */
        struct Part
        {
            std::string mName;
            std::string mSlot;
            std::string mSource;
            ResourceId mMesh;
        };
        /** @brief One RGB colour and its location in the palette atlas. */
        struct Color
        {
            int64_t mId{};
            std::string mName;
            uint32_t mU{};
            uint32_t mV{};
            uint32_t mValue{0xb0b0b0};
            bool operator== ( const Color& ) const = default;
        };
        /** @brief Editable colours shared by every part in a character. */
        struct Palette
        {
            std::string mName;
            std::vector<Color> mColors;
            bool operator== ( const Palette& ) const = default;

            /** @brief Apply a regional preset without discarding other atlas colours. */
            void Apply ( const Palette& aPreset )
            {
                for ( const auto& color : aPreset.mColors )
                {
                    const auto existing = std::find_if ( mColors.begin(), mColors.end(), [&color] ( const Color & aColor )
                    {
                        return aColor.mU == color.mU && aColor.mV == color.mV;
                    } );
                    if ( existing == mColors.end() )
                    {
                        mColors.push_back ( color );
                    }
                    else
                    {
                        *existing = color;
                    }
                }
                mName = aPreset.mName;
            }
        };
        /** @brief A named selection of parts, possibly requiring additional packs. */
        struct Preset
        {
            std::string mName;
            std::vector<std::string> mParts;
            Palette mPalette;
            size_t mMissingParts{};
            bool mFullBody{};
        };
        /** @brief A serializable character description, independent of cached resources. */
        struct Character
        {
            std::string mName{"Character"};
            std::vector<std::string> mParts;
            Palette mPalette;
            bool operator== ( const Character& ) const = default;
        };

        ~SideKick() override = default;
        /** @brief Index a Unity package without extracting files or cooking unused meshes. */
        virtual void ImportPackage ( const std::filesystem::path& aPackage ) = 0;
        /** @brief Read native character tables or Synty's palette metadata. */
        virtual void OpenDatabase ( const std::filesystem::path& aDatabase ) = 0;
        /** @brief Return the indexed, available parts. */
        virtual const std::vector<Part>& GetParts() const = 0;
        /** @brief Return presets with availability and full-body information. */
        virtual const std::vector<Preset>& GetPresets() const = 0;
        /** @brief Return editable colour palettes. */
        virtual const std::vector<Palette>& GetPalettes() const = 0;
        /** @brief Return compatible, native animation names. */
        virtual std::vector<std::string> GetAnimations() const = 0;
        /** @brief Return nonfatal source problems, such as incompatible animation dimensions. */
        virtual const std::vector<std::string>& GetWarnings() const = 0;
        /** @brief Return the source packages for saving a character recipe. */
        virtual const std::vector<std::filesystem::path>& GetPackages() const = 0;
        /** @brief Return the optional metadata/native-library database. */
        virtual const std::filesystem::path& GetDatabase() const = 0;
        /** @brief Build native mesh, skeleton, texture, material, and model resources in memory. */
        virtual ResourceId Compose ( const Character& aCharacter ) = 0;
        /** @brief Explicitly export a native model and its dependencies to an empty directory. */
        virtual void Export ( const Character& aCharacter, const std::filesystem::path& aDirectory ) = 0;
    };
}
#endif