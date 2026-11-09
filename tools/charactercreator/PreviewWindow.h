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
#ifndef AEONGAMES_CHARACTERPREVIEWWINDOW_H
#define AEONGAMES_CHARACTERPREVIEWWINDOW_H

#include "aeongames/AABB.hpp"
#include "aeongames/ResourceId.hpp"
#include "aeongames/Scene.hpp"
#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QTimer>
#include <QVector3D>
#include <QWindow>
#include <functional>
#include <memory>

namespace AeonGames
{
    class Renderer;
    class Component;
    class Node;

    class PreviewWindow final : public QWindow
    {
    public:
        explicit PreviewWindow ( const std::string& aRenderer );
        ~PreviewWindow() override;
        void SetRenderer ( const std::string& aRenderer );
        const std::string& GetRendererName() const;
        void SetModel ( const ResourceId& aModel );
        void SetAnimation ( const std::string& aAnimation );
        void SetPlaying ( bool aPlaying );
        void SetSpeed ( double aSpeed );
        void FrameCharacter();
        void ResetCamera();
        void Capture ( std::function<void ( const QImage& ) > aCallback, uint32_t aFrames = 3 );
        void SetErrorHandler ( std::function<void ( const QString& ) > aHandler );

    private:
        bool event ( QEvent* aEvent ) override;
        void resizeEvent ( QResizeEvent* aEvent ) override;
        void exposeEvent ( QExposeEvent* aEvent ) override;
        void mousePressEvent ( QMouseEvent* aEvent ) override;
        void mouseMoveEvent ( QMouseEvent* aEvent ) override;
        void wheelEvent ( QWheelEvent* aEvent ) override;
        void keyPressEvent ( QKeyEvent* aEvent ) override;
        void RenderFrame();
        void ResizeRenderer();
        void UpdateCamera();

        void* mWindowId{};
        std::unique_ptr<Renderer> mRenderer;
        std::string mRendererName;
        Scene mScene;
        Node* mCharacterNode{};
        Component* mModelComponent{};
        ResourceId mModel;
        AABB mBounds;
        QTimer mTimer;
        QElapsedTimer mClock;
        QPointF mLastPosition;
        QVector3D mTarget{0, 0, 1};
        float mYaw{180};
        float mPitch{-8};
        float mDistance{3.5f};
        bool mPlaying{true};
        double mSpeed{1};
        std::string mAnimation;
        uint32_t mCaptureFrames{};
        std::function<void ( const QImage& ) > mCaptureCallback;
        std::function<void ( const QString& ) > mErrorHandler;
    };
}
#endif