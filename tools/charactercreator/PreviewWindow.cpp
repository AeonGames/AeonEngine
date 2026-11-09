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
#include "PreviewWindow.h"
#include "aeongames/AeonEngine.hpp"
#include "aeongames/Component.hpp"
#include "aeongames/GpuLight.hpp"
#include "aeongames/Model.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/Node.hpp"
#include "aeongames/Renderer.hpp"
#include "aeongames/Texture.hpp"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQuaternion>
#include <QResizeEvent>
#include <QSurfaceFormat>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace AeonGames
{
    PreviewWindow::PreviewWindow ( const std::string& aRenderer )
    {
#if defined(__APPLE__)
        setSurfaceType ( QSurface::MetalSurface );
#else
        setSurfaceType ( QSurface::OpenGLSurface );
        QSurfaceFormat format;
        format.setRenderableType ( QSurfaceFormat::OpenGL );
        format.setVersion ( 4, 5 );
        format.setProfile ( QSurfaceFormat::CoreProfile );
        format.setSwapBehavior ( QSurfaceFormat::DoubleBuffer );
        format.setDepthBufferSize ( 24 );
        format.setStencilBufferSize ( 8 );
        setFormat ( format );
#endif
        setFlags ( flags() | Qt::MSWindowsOwnDC );
        resize ( 640, 640 );
        mRendererName = aRenderer;
        mScene.SetName ( "Character Preview" );
        mScene.SetFieldOfView ( 42 );
        mScene.SetNear ( 0.01f );
        mScene.SetFar ( 200 );
        mScene.SetAmbient ( {1, 1, 1, 0.25f} );
        mScene.SetLightingPipeline ( {"Pipeline", "shaders/lighting"} );
        auto node = std::make_unique<Node>();
        node->SetId ( "Character" );
        mCharacterNode = mScene.Add ( std::move ( node ) );
        mTimer.setInterval ( 16 );
        connect ( &mTimer, &QTimer::timeout, this, [this] { requestUpdate(); } );
        mClock.start();
        mTimer.start();
    }

    PreviewWindow::~PreviewWindow()
    {
        mTimer.stop();
        mCaptureCallback = {};
        if ( mRenderer )
        {
            mRenderer->Finish ( mWindowId );
            mRenderer->DetachWindow ( mWindowId );
            mRenderer.reset();
        }
    }

    void PreviewWindow::SetRenderer ( const std::string& aRenderer )
    {
        if ( !mWindowId )
        {
            mRendererName = aRenderer;
            return;
        }
        if ( mRenderer && mRendererName == aRenderer )
        {
            return;
        }
        if ( mRenderer )
        {
            mRenderer->Finish ( mWindowId );
            mRenderer->DetachWindow ( mWindowId );
            mRenderer.reset();
        }
        mRenderer = ConstructRenderer ( aRenderer, mWindowId, GetRendererSettings ( aRenderer ) );
        if ( !mRenderer )
        {
            throw std::runtime_error ( "Renderer plugin is unavailable: " + aRenderer );
        }
        mRendererName = aRenderer;
        mRenderer->SetClearColor ( mWindowId, 0.075f, 0.085f, 0.095f, 1 );
        ResizeRenderer();
        requestUpdate();
    }

    const std::string& PreviewWindow::GetRendererName() const
    {
        return mRendererName;
    }

    void PreviewWindow::SetModel ( const ResourceId& aModel )
    {
        if ( aModel.GetPath() == mModel.GetPath() )
        {
            return;
        }
        if ( mRenderer )
        {
            mRenderer->Finish ( mWindowId );
        }
        const bool first_model = mModel.GetPath() == 0;
        mModel = aModel;
        if ( mModelComponent )
        {
            mCharacterNode->RemoveComponent ( mModelComponent->GetClassId() );
            mModelComponent = nullptr;
        }
        if ( mModel.GetPath() == 0 )
        {
            return;
        }
        auto component = ConstructComponent ( std::string{"Model Component"} );
        if ( !component )
        {
            throw std::runtime_error ( "The Model component plugin is unavailable." );
        }
        component->SetProperty ( std::string{"Model"}, mModel.GetPath() );
        component->SetProperty ( std::string{"Active Animation"}, mAnimation );
        mModelComponent = mCharacterNode->AddComponent ( std::move ( component ) );
        mScene.Update ( 0 );
        mBounds = mCharacterNode->GetAABB();
        if ( first_model )
        {
            FrameCharacter();
        }
        requestUpdate();
    }

    void PreviewWindow::SetAnimation ( const std::string& aAnimation )
    {
        mAnimation = aAnimation;
        if ( mModelComponent )
        {
            mModelComponent->SetProperty ( std::string{"Active Animation"}, aAnimation );
        }
    }

    void PreviewWindow::SetPlaying ( bool aPlaying )
    {
        mPlaying = aPlaying;
    }
    void PreviewWindow::SetSpeed ( double aSpeed )
    {
        mSpeed = std::clamp ( aSpeed, 0.1, 4.0 );
    }

    void PreviewWindow::FrameCharacter()
    {
        const Vector3& center = mBounds.GetCenter();
        mTarget = {center.GetX(), center.GetY(), center.GetZ() };
        const float aspect = height() > 0 ? static_cast<float> ( width() ) / height() : 1;
        const float vertical_tangent = std::tan ( 21.0f * 0.01745329252f );
        const float horizontal_tangent = vertical_tangent * std::max ( aspect, 0.01f );
        const QQuaternion rotation = QQuaternion::fromAxisAndAngle ( 0, 0, 1, mYaw ) *
                                     QQuaternion::fromAxisAndAngle ( 1, 0, 0, mPitch );
        float distance{0.25f};
        for ( const auto& point : mBounds.GetPoints() )
        {
            const QVector3D relative = rotation.conjugated().rotatedVector (
                                           QVector3D{point.GetX(), point.GetY(), point.GetZ() } - mTarget );
            distance = std::max ( {distance, std::abs ( relative.x() ) / horizontal_tangent - relative.y(),
                                   std::abs ( relative.z() ) / vertical_tangent - relative.y(), 0.02f - relative.y() } );
        }
        mDistance = std::clamp ( distance * 1.12f, 0.25f, 100.0f );
        requestUpdate();
    }

    void PreviewWindow::ResetCamera()
    {
        mYaw = 180;
        mPitch = -8;
        FrameCharacter();
    }

    void PreviewWindow::UpdateCamera()
    {
        const QQuaternion rotation = QQuaternion::fromAxisAndAngle ( 0, 0, 1, mYaw ) *
                                     QQuaternion::fromAxisAndAngle ( 1, 0, 0, mPitch );
        const QVector3D position = mTarget - rotation.rotatedVector ( {0, 1, 0} ) * mDistance;
        const Transform camera{{1, 1, 1},
            {rotation.scalar(), rotation.x(), rotation.y(), rotation.z() },
            {position.x(), position.y(), position.z() }};
        mScene.SetViewMatrix ( camera.GetInverted().GetMatrix() );
    }

    void PreviewWindow::ResizeRenderer()
    {
        if ( mRenderer && width() > 0 && height() > 0 )
        {
            mRenderer->ResizeViewport ( mWindowId, 0, 0, qRound ( width() * devicePixelRatio() ),
                                        qRound ( height() * devicePixelRatio() ) );
        }
    }

    void PreviewWindow::RenderFrame()
    {
        if ( !isExposed() || width() <= 0 || height() <= 0 || !mRenderer )
        {
            return;
        }
        const double elapsed = std::min ( mClock.restart() * 0.001, 0.1 );
        mScene.Update ( mPlaying ? elapsed * mSpeed : 0 );
        UpdateCamera();
        GpuLight key;
        key.type = static_cast<uint32_t> ( LightType::Directional );
        key.direction_cosOuter = {-0.4f, 0.6f, 0.7f, -1};
        key.color_intensity = {1, 0.96f, 0.9f, 2.0f};
        mScene.AddLight ( key );
        GpuLight fill = key;
        fill.direction_cosOuter = {0.7f, -0.2f, 0.4f, -1};
        fill.color_intensity = {0.7f, 0.8f, 1, 0.7f};
        mScene.AddLight ( fill );
        mRenderer->BeginFrame ( mWindowId );
        Matrix4x4 projection;
        projection.Perspective ( 42, static_cast<float> ( width() ) / height(), 0.01f, 200 );
        mRenderer->SetViewMatrix ( mWindowId, mScene.GetViewMatrix() );
        mRenderer->SetProjectionMatrix ( mWindowId, projection );
        mRenderer->SetLights ( mWindowId, mScene.GetFrameLights() );
        mRenderer->SetGlobals ( mWindowId, mScene.GetGlobals() );
        mScene.LoopTraverseDFSPreOrder ( [this] ( const Node & aNode )
        {
            aNode.Skin ( *mRenderer, mWindowId );
        } );
        const bool capture = mCaptureCallback && --mCaptureFrames == 0;
        if ( capture )
        {
            mRenderer->RequestCapture ( mWindowId );
        }
        mRenderer->RenderScene ( mWindowId, mScene );
        if ( capture )
        {
            Texture pixels;
            mRenderer->ReadPixels ( mWindowId, pixels );
            if ( pixels.GetWidth() == 0 || pixels.GetHeight() == 0 )
            {
                throw std::runtime_error ( "The renderer returned an empty preview capture." );
            }
            QImage image{pixels.GetPixels().data(), static_cast<int> ( pixels.GetWidth() ),
                         static_cast<int> ( pixels.GetHeight() ), QImage::Format_RGBA8888};
            auto callback = std::move ( mCaptureCallback );
            QTimer::singleShot ( 0, this, [callback = std::move ( callback ), snapshot = image.copy()]
            {
                callback ( snapshot );
            } );
        }
    }

    void PreviewWindow::Capture ( std::function<void ( const QImage& ) > aCallback, uint32_t aFrames )
    {
        mCaptureFrames = std::max ( aFrames, uint32_t{1} );
        mCaptureCallback = std::move ( aCallback );
        requestUpdate();
    }

    void PreviewWindow::SetErrorHandler ( std::function<void ( const QString& ) > aHandler )
    {
        mErrorHandler = std::move ( aHandler );
    }

    bool PreviewWindow::event ( QEvent* aEvent )
    {
        if ( aEvent->type() == QEvent::UpdateRequest )
        {
            try
            {
                RenderFrame();
            }
            catch ( const std::exception& exception )
            {
                mTimer.stop();
                if ( mErrorHandler )
                {
                    mErrorHandler ( QString::fromUtf8 ( exception.what() ) );
                }
            }
            return true;
        }
        return QWindow::event ( aEvent );
    }

    void PreviewWindow::resizeEvent ( QResizeEvent* aEvent )
    {
        QWindow::resizeEvent ( aEvent );
        ResizeRenderer();
    }

    void PreviewWindow::exposeEvent ( QExposeEvent* aEvent )
    {
        QWindow::exposeEvent ( aEvent );
        if ( !isExposed() )
        {
            mTimer.stop();
            return;
        }
        try
        {
            const auto native_id = reinterpret_cast<void*> ( winId() );
            if ( mRenderer && mWindowId != native_id )
            {
                mRenderer->Finish ( mWindowId );
                mRenderer->DetachWindow ( mWindowId );
                mRenderer.reset();
            }
            mWindowId = native_id;
            if ( !mRenderer )
            {
                SetRenderer ( mRendererName );
            }
            ResizeRenderer();
            mClock.restart();
            mTimer.start();
            requestUpdate();
        }
        catch ( const std::exception& exception )
        {
            mTimer.stop();
            if ( mErrorHandler )
            {
                mErrorHandler ( QString::fromUtf8 ( exception.what() ) );
            }
        }
    }

    void PreviewWindow::mousePressEvent ( QMouseEvent* aEvent )
    {
        mLastPosition = aEvent->position();
        requestActivate();
        aEvent->accept();
    }

    void PreviewWindow::mouseMoveEvent ( QMouseEvent* aEvent )
    {
        const QPointF delta = aEvent->position() - mLastPosition;
        mLastPosition = aEvent->position();
        if ( aEvent->buttons() & Qt::LeftButton )
        {
            mYaw -= static_cast<float> ( delta.x() ) * 0.35f;
            mPitch = std::clamp ( mPitch - static_cast<float> ( delta.y() ) * 0.35f, -80.0f, 80.0f );
        }
        else if ( aEvent->buttons() & ( Qt::MiddleButton | Qt::RightButton ) )
        {
            const QQuaternion rotation = QQuaternion::fromAxisAndAngle ( 0, 0, 1, mYaw );
            mTarget += ( rotation.rotatedVector ( {1, 0, 0} ) * static_cast<float> ( -delta.x() ) +
                         QVector3D{0, 0, static_cast<float> ( delta.y() ) } ) * mDistance * 0.0015f;
        }
        requestUpdate();
        aEvent->accept();
    }

    void PreviewWindow::wheelEvent ( QWheelEvent* aEvent )
    {
        mDistance = std::clamp ( mDistance * std::exp ( -aEvent->angleDelta().y() * 0.001f ), 0.15f, 150.0f );
        requestUpdate();
        aEvent->accept();
    }

    void PreviewWindow::keyPressEvent ( QKeyEvent* aEvent )
    {
        if ( aEvent->key() == Qt::Key_F )
        {
            FrameCharacter();
        }
        else if ( aEvent->key() == Qt::Key_Home )
        {
            ResetCamera();
        }
        else
        {
            QWindow::keyPressEvent ( aEvent );
        }
    }
}