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
#ifndef AEONGAMES_MATERIALGRAPH_HPP
#define AEONGAMES_MATERIALGRAPH_HPP

#include <span>
#include <cstddef>
#include <string>
#include <string_view>
#include "aeongames/Platform.hpp"

namespace AeonGames
{
    class MaterialGraphMsg;
    inline constexpr size_t kMaterialGraphMaxNodes = 256;

    enum class MaterialSocketType { SCALAR, COLOR, SURFACE };

    struct MaterialSocket
    {
        std::string_view id;
        MaterialSocketType type;
        bool required{};
    };

    struct MaterialNodeType
    {
        std::string_view id;
        std::string_view label;
        std::span<const MaterialSocket> inputs;
        std::span<const MaterialSocket> outputs;
        enum class Setting { NONE, TEXTURE_SLOT, FACTOR };
        Setting setting{Setting::NONE};
    };

    /** @brief Get the node and socket definitions shared by cooks and authoring tools. */
    DLL std::span<const MaterialNodeType> GetMaterialNodeTypes();

    /** @brief Validate a material graph and emit a deterministic GLSL surface hook.
     *  @param aGraph Graph to compile.
     *  @return Source defining evaluate_surface for the stock lit template.
     *  @throws std::runtime_error On an invalid graph, with node/port context when applicable.
     */
    DLL std::string CompileMaterialGraph ( const MaterialGraphMsg& aGraph );
}
#endif
