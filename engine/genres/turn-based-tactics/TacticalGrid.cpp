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
#include "TacticalGrid.hpp"
#include "aeongames/LogLevel.hpp"
#include <algorithm>

namespace AeonGames
{
    static const StringId TacticalGridClassId{"Tactical Grid"};
    TacticalGrid::TacticalGrid()
    {
        std::cout << LogLevel::Info << "TacticalGrid created" << std::endl;
    }
    TacticalGrid::~TacticalGrid()
    {
        std::cout << LogLevel::Info << "TacticalGrid destroyed" << std::endl;
    }
    const StringId& TacticalGrid::GetClassId() const
    {
        return TacticalGridClassId;
    }

    void TacticalGrid::Update ( Node& aNode, double aDelta )
    {

    }

    void TacticalGrid::ProcessMessage ( Node& aNode, uint32_t aMessageType, const void* aMessageData )
    {
        std::cout << LogLevel::Info << "TacticalGrid received message of type " << aMessageType << std::endl;
    }

    const StringId& TacticalGrid::ClassId()
    {
        return TacticalGridClassId;
    }

    uint32_t TacticalGrid::GetWidth() const
    {
        return mWidth;
    }

    void TacticalGrid::SetWidth ( uint32_t aWidth )
    {
        mWidth = std::max ( aWidth, 1u );
    }

    uint32_t TacticalGrid::GetDepth() const
    {
        return mDepth;
    }

    void TacticalGrid::SetDepth ( uint32_t aDepth )
    {
        mDepth = std::max ( aDepth, 1u );
    }

    float TacticalGrid::GetCellSize() const
    {
        return mCellSize;
    }

    void TacticalGrid::SetCellSize ( float aCellSize )
    {
        mCellSize = std::max ( aCellSize, 0.01f );
    }

    Vector3 TacticalGrid::GetCellCenter ( uint32_t aX, uint32_t aY ) const
    {
        return Vector3{ ( static_cast<float> ( aX ) + 0.5f ) * mCellSize,
                        ( static_cast<float> ( aY ) + 0.5f ) * mCellSize,
                        0.0f };
    }

} // namespace AeonGames
