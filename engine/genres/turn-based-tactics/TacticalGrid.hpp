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
#ifndef AEONGAMES_TACTICALGRID_HPP
#define AEONGAMES_TACTICALGRID_HPP
#include "aeongames/ComponentProperties.hpp"
#include "aeongames/Vector3.hpp"

namespace AeonGames
{
    /** @brief Tactical grid component for managing grid-based tactical gameplay.
     *
     *  The grid is a board of square cells laid on the node's local z = 0
     *  plane (engine convention: +X right, +Y forward, +Z up). The origin
     *  corner of cell (0, 0) sits at the node's origin; the board extends
     *  @ref GetWidth cells along +X and @ref GetDepth cells along +Y. The
     *  corner-at-origin layout keeps the cell math purely positive -- the
     *  center of cell (x, y) is at node-local
     *  ((x + 0.5) * CellSize, (y + 0.5) * CellSize, 0), see GetCellCenter --
     *  and the board's local bounds are exactly
     *  [0, Width * CellSize] x [0, Depth * CellSize]. A scene that wants the
     *  board centered on its node translates the node by
     *  (-Width * CellSize / 2, -Depth * CellSize / 2, 0) instead.
     */
    class TacticalGrid final : public ComponentProperties<TacticalGrid>
    {
    public:
        /** @brief Default constructor (a 10 x 10 grid of 1 meter square cells). */
        TacticalGrid();
        /** @name Overrides */
        ///@{
        ~TacticalGrid() final;
        const StringId& GetClassId() const final;
        void Update ( Node& aNode, double aDelta ) final;
        void ProcessMessage ( Node& aNode, uint32_t aMessageType, const void* aMessageData ) final;
        ///@}
        /** @brief Returns the class identifier for the TacticalGrid component. */
        static const StringId& ClassId();
        /** @brief Returns the grid width in cells along +X (always at least 1). */
        uint32_t GetWidth() const;
        /** @brief Sets the grid width in cells along +X; values below 1 clamp to 1. */
        void SetWidth ( uint32_t aWidth );
        /** @brief Returns the grid depth in cells along +Y (always at least 1). */
        uint32_t GetDepth() const;
        /** @brief Sets the grid depth in cells along +Y; values below 1 clamp to 1. */
        void SetDepth ( uint32_t aDepth );
        /** @brief Returns the edge length of one square cell, in meters
         *  (always at least 0.01). */
        float GetCellSize() const;
        /** @brief Sets the edge length of one square cell, in meters; values
         *  below 0.01 clamp to 0.01 so the grid never degenerates. */
        void SetCellSize ( float aCellSize );
        /** @brief Returns the center of cell (aX, aY) in the node's local
         *  space, on the grid's z = 0 plane, per the corner-at-origin
         *  convention documented on the class. Applies no range check:
         *  indices past the grid edges extrapolate the same mapping, so the
         *  caller is responsible for staying within
         *  [0, GetWidth) x [0, GetDepth).
         *  @param aX Cell index along +X (0 is the cell touching the node origin).
         *  @param aY Cell index along +Y (0 is the cell touching the node origin). */
        Vector3 GetCellCenter ( uint32_t aX, uint32_t aY ) const;
    private:
        friend class ComponentProperties<TacticalGrid>;
        inline static constexpr std::array<ComponentPropertyDescriptor<TacticalGrid>, 3> kPropertyDescriptors
        {
            {
                ComponentPropertyDescriptor<TacticalGrid>::Create<&TacticalGrid::GetWidth, &TacticalGrid::SetWidth> ( "Width" ),
                ComponentPropertyDescriptor<TacticalGrid>::Create<&TacticalGrid::GetDepth, &TacticalGrid::SetDepth> ( "Depth" ),
                ComponentPropertyDescriptor<TacticalGrid>::Create<&TacticalGrid::GetCellSize, &TacticalGrid::SetCellSize> ( "Cell Size" )
            }};
        /** Grid width in cells along the node's local +X. */
        uint32_t mWidth{10u};
        /** Grid depth in cells along the node's local +Y. */
        uint32_t mDepth{10u};
        /** Edge length of one square cell, in meters. */
        float mCellSize{1.0f};
    };
}

#endif // AEONGAMES_TACTICALGRID_HPP
