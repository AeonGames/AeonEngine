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
#include "aeongames/Plugin.hpp"
#include "aeongames/ResourceFactory.hpp"
#include <memory>

extern "C"
{
    bool SideKickStartUp()
    {
        return AeonGames::RegisterResourceConstructor ( AeonGames::crc32i ( "SideKick", 8 ), [] ( uint32_t aId )
        {
            std::unique_ptr<AeonGames::SideKick> source = std::make_unique<AeonGames::SideKickLibrary>();
            if ( aId != 0 )
            {
                const std::string filename = AeonGames::GetResourceString ( aId );
                if ( std::filesystem::path ( filename ).extension() == ".db" )
                {
                    source->OpenDatabase ( filename );
                }
                else
                {
                    source->ImportPackage ( filename );
                }
            }
            return AeonGames::UniqueAnyPtr{std::move ( source ) };
        } );
    }

    void SideKickShutDown()
    {
        AeonGames::UnregisterResourceConstructor ( AeonGames::crc32i ( "SideKick", 8 ) );
    }

    PLUGIN PluginModuleInterface PMI =
    {
        "SideKick",
        "In-memory SIDEKICK Unity-package and native character-library importer",
        SideKickStartUp,
        SideKickShutDown
    };
}