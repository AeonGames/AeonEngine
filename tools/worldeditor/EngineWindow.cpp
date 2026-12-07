/*
Copyright (C) 2016-2019,2021,2022,2024,2025,2026 Rodrigo Jose Hernandez Cordoba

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
#include <QResizeEvent>
#include <QPlatformSurfaceEvent>
#include <QString>
#include <QStringList>
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <exception>
#include <stdexcept>
#include "WorldEditor.h"
#include "EngineWindow.h"
#include "aeongames/LogLevel.hpp"
#include "aeongames/Renderer.hpp"
#include "aeongames/Model.hpp"
#include "aeongames/Animation.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/ResourceCache.hpp"
#include "aeongames/Frustum.hpp"
#include "aeongames/CRC.hpp"
#include "aeongames/Node.hpp"
#include "aeongames/Scene.hpp"
#include "aeongames/Component.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : PROTOBUF_WARNINGS )
#endif
#include "mesh.pb.h"
#ifdef _MSC_VER
#pragma warning( pop )
#endif

namespace AeonGames
{
    namespace
    {
        std::unique_ptr<Mesh> MakePreviewMesh()
        {
            Mesh original;
            original.LoadFromFile ( "polesign/meshes/PoleSign.txt" );
            MeshMsg mesh;
            const auto write_vector = [] ( auto * aTarget, const Vector3 & aValue )
            {
                aTarget->set_x ( aValue.GetX() );
                aTarget->set_y ( aValue.GetY() );
                aTarget->set_z ( aValue.GetZ() );
            };
            write_vector ( mesh.mutable_center(), original.GetAABB().GetCenter() );
            write_vector ( mesh.mutable_radii(), original.GetAABB().GetRadii() );
            for ( const auto& [semantic, size, type, flags, offset] : original.GetAttributes() )
            {
                auto* attribute = mesh.add_attribute();
                attribute->set_semantic ( static_cast<AttributeMsg::AttributeSemantic> ( semantic ) );
                attribute->set_size ( size );
                attribute->set_type ( static_cast<AttributeMsg::AttributeType> ( type ) );
                attribute->set_flags ( static_cast<AttributeMsg::AttributeFlags> ( flags ) );
                attribute->set_offset ( offset );
            }
            const size_t stride = original.GetStride();
            const size_t index_size = original.GetIndexSize();
            const auto& indices = original.GetIndexBuffer();
            const auto& vertices = original.GetVertexBuffer();
            if ( stride == 0 || vertices.size() < stride * original.GetVertexCount() ||
                 index_size == 0 || index_size > sizeof ( uint32_t ) ||
                 indices.size() < index_size * original.GetIndexCount() )
            {
                throw std::runtime_error ( "Invalid material preview geometry" );
            }
            // Preview draws do not need GPU index compaction.
            std::string expanded ( stride * original.GetIndexCount(), '\0' );
            for ( size_t i = 0; i < original.GetIndexCount(); ++i )
            {
                uint32_t index = 0;
                std::memcpy ( &index, indices.data() + i * index_size, index_size );
                if ( index >= original.GetVertexCount() )
                {
                    throw std::runtime_error ( "Invalid material preview vertex index" );
                }
                std::memcpy ( expanded.data() + i * stride, vertices.data() + index * stride, stride );
            }
            mesh.set_vertexcount ( original.GetIndexCount() );
            mesh.set_vertexstride ( static_cast<uint32_t> ( stride ) );
            mesh.set_vertexbuffer ( expanded.data(), expanded.size() );
            auto result = std::make_unique<Mesh>();
            result->LoadFromPBMsg ( mesh );
            return result;
        }

        class MaterialPreviewComponent final : public Component
        {
        public:
            MaterialPreviewComponent ( const Mesh& aMesh, const Pipeline* const& aPipeline, const Material* const& aMaterial ) :
                mMesh{aMesh}, mPipeline{aPipeline}, mMaterial{aMaterial} {}
            const StringId& GetClassId() const override
            {
                static constexpr StringId id{"MaterialPreview"};
                return id;
            }
            size_t GetPropertyCount() const override
            {
                return 0;
            }
            const StringId* GetPropertyInfoArray() const override
            {
                return nullptr;
            }
            Property GetProperty ( const StringId& ) const override
            {
                return {};
            }
            void SetProperty ( uint32_t, const Property& ) override {}
            void Update ( Node& aNode, double ) override
            {
                aNode.SetAABB ( mMesh.GetAABB() );
            }
            void ProcessMessage ( Node&, uint32_t, const void* ) override {}
            void Collect ( const Node& aNode, std::vector<RenderItem>& aQueue ) const override
            {
                aQueue.push_back ( {&mMesh, mPipeline, mMaterial, nullptr, aNode.GetGlobalTransform() } );
            }
        private:
            const Mesh& mMesh;
            const Pipeline* const& mPipeline;
            const Material* const& mMaterial;
        };
    }

    void EngineWindow::SetMaterialPreview ( const Pipeline& aPipeline, const Material& aMaterial )
    {
        if ( !mMaterialPreview )
        {
            auto mesh = MakePreviewMesh();
            auto scene = std::make_unique<Scene>();
            scene->SetLightingEnabled ( true );
            scene->SetAmbient ( {1, 1, 1, 0.45f} );
            auto node = std::make_unique<Node>();
            node->AddComponent ( std::make_unique<MaterialPreviewComponent> ( *mesh, mPreviewPipeline, mPreviewMaterial ) );
            scene->Add ( std::move ( node ) );
            const auto& bounds = mesh->GetAABB();
            const auto& center = bounds.GetCenter();
            const float distance = bounds.GetRadii().GetLength() * 2.4f;
            mCameraRotation = QQuaternion::fromAxisAndAngle ( 1.0f, 0.0f, 0.0f, -10.0f );
            mCameraLocation = QVector3D{center.GetX(), center.GetY(), center.GetZ() } -
                              mCameraRotation.rotatedVector ( forward ) * distance;
            mFar = distance * 3.0f;
            mPreviewMesh = std::move ( mesh );
            mMaterialPreview = std::move ( scene );
        }
        mPreviewPipeline = &aPipeline;
        mPreviewMaterial = &aMaterial;
        requestUpdate();
    }

    void EngineWindow::FinishMaterialPreview()
    {
        if ( mWinId )
        {
            qWorldEditorApp->GetRenderer()->Finish ( mWinId );
        }
    }

    void EngineWindow::SetPreviewErrorHandler ( std::function<void ( const QString& ) > aHandler )
    {
        mPreviewErrorHandler = std::move ( aHandler );
    }

    EngineWindow::EngineWindow ( QWindow *parent ) : EngineWindow ( Purpose::SCENE, parent ) {}

    EngineWindow::EngineWindow ( Purpose aPurpose, QWindow *parent ) :
        QWindow{ parent },
        mPreviewOnly{ aPurpose == Purpose::MATERIAL_PREVIEW },
        mTimer{},
        mStopWatch{},
        mFrustumVerticalHalfAngle{}, mStep{ 0.1f },
        mCameraRotation ( QQuaternion::fromAxisAndAngle ( 0.0f, 0.0f, 1.0f, 45.0f ) * QQuaternion::fromAxisAndAngle ( 1.0f, 0.0f, 0.0f, -30.0f ) ),
        // Stand back 3 meters.
        mCameraLocation { -mCameraRotation.rotatedVector ( forward ) * 3.0f },
        mViewMatrix{}
    {
#if defined(__APPLE__)
        // On macOS, we dont support OpenGL since it is deprecated
        // and we need a version higher than the one available,
        // so lets go with Metal.
        setSurfaceType ( QSurface::MetalSurface );
#else
        setSurfaceType ( mPreviewOnly ? QSurface::RasterSurface : QSurface::OpenGLSurface );
#endif

        /* On Windows we want the window to own its device context.
        This code works on Qt 5.6.0, but if it does not
        or a new non Qt application needs to set it,
        a window class style seems to be mutable by using
        SetClassLongPtr( ..., GCL_STYLE, ... );
        instead.
        https://msdn.microsoft.com/en-us/library/windows/desktop/ms633589%28v=vs.85%29.aspx
        http://www.gamedev.net/topic/319124-ogl-and-windows/#entry3055268

        This flag is Windows specific, so Linux or Mac implementations
        will probably just ignore it, I have not verified this though.
        UPDATE: Linux compilation does not complain about this code.
        */
        auto current_flags = flags();
        if ( ! ( current_flags & Qt::MSWindowsOwnDC ) )
        {
            setFlags ( current_flags | Qt::MSWindowsOwnDC );
        }

        if ( !mPreviewOnly )
        {
            mWinId = reinterpret_cast<void*> ( winId() );
            qWorldEditorApp->AttachWindowToRenderer ( mWinId );
        }
        connect ( &mTimer, SIGNAL ( timeout() ), this, SLOT ( requestUpdate() ) );

        QSettings settings{};
        settings.beginGroup ( "Camera" );
        mFieldOfView = settings.value ( "FieldOfView", 60.0f ).toFloat();
        mNear = settings.value ( "Near", 0.01f ).toFloat();
        mFar = settings.value ( "Far", 16.0f ).toFloat();
        settings.endGroup();
        settings.beginGroup ( "Workspace" );
        mHorizontalSpacing = settings.value ( "HorizontalSpacing", uint32_t ( 16 ) ).toUInt();
        mVerticalSpacing = settings.value ( "VerticalSpacing", uint32_t ( 16 ) ).toUInt();
        QColor background_color = settings.value ( "BackgroundColor", QColor ( 127, 127, 127 ) ).value<QColor>();
        settings.endGroup();

        if ( mWinId )
        {
            qWorldEditorApp->GetRenderer()->SetClearColor ( mWinId, background_color.redF(), background_color.greenF(), background_color.blueF(), 1.0f );
            updateViewMatrix ( false );
        }
#if 0
        float half_radius = ( static_cast<float> ( geometry().size().width() ) / static_cast<float> ( geometry().size().height() ) ) / 2;
        float v1[2] = { 1, 0 };
        float v2[2] = { 1, half_radius };
        float length = sqrtf ( ( v2[0] * v2[0] ) + ( v2[1] * v2[1] ) );
        v2[0] /= length;
        v2[1] /= length;
        mFrustumVerticalHalfAngle = acosf ( ( v1[0] * v2[0] ) + ( v1[1] * v2[1] ) );
#endif
    }

    EngineWindow::~EngineWindow()
    {
        stop();
        mTimer.disconnect();
        if ( mPreviewMesh )
        {
            FinishMaterialPreview();
            qWorldEditorApp->GetRenderer()->UnloadMesh ( *mPreviewMesh );
        }
        // Detach from renderer BEFORE Qt destroys the NSView
        // This ensures Vulkan releases the Metal layer first
        if ( mWinId )
        {
            qWorldEditorApp->DetachWindowFromRenderer ( mWinId );
        }
        // Reset to prevent use-after-free
        mWinId = nullptr;
        std::cout << LogLevel::Info << "EngineWindow destroyed" << std::endl;
    }

    void EngineWindow::stop()
    {
        if ( mStopWatch.isValid() && mTimer.isActive() )
        {
            mTimer.stop();
            mStopWatch.invalidate();
        }
    }

    void EngineWindow::start()
    {
        if ( !mStopWatch.isValid() && !mTimer.isActive() )
        {
            mTimer.start ( 0 );
            mStopWatch.start();
        }
    }

    void EngineWindow::setScene ( const Scene* aScene )
    {
        mScene = aScene;
    }
    void EngineWindow::SetFieldOfView ( float aFieldOfView )
    {
        mFieldOfView = aFieldOfView;
        Matrix4x4 projection{};
        projection.Perspective ( mFieldOfView, mAspectRatio, mNear, mFar );
        qWorldEditorApp->GetRenderer()->SetProjectionMatrix ( mWinId, projection );
    }
    void EngineWindow::SetNear ( float aNear )
    {
        mNear = aNear;
        Matrix4x4 projection{};
        projection.Perspective ( mFieldOfView, mAspectRatio, mNear, mFar );
        qWorldEditorApp->GetRenderer()->SetProjectionMatrix ( mWinId, projection );
    }
    void EngineWindow::SetFar ( float aFar )
    {
        mFar = aFar;
        Matrix4x4 projection{};
        projection.Perspective ( mFieldOfView, mAspectRatio, mNear, mFar );
        qWorldEditorApp->GetRenderer()->SetProjectionMatrix ( mWinId, projection );
    }
    void EngineWindow::SetAmbient ( float aRed, float aGreen, float aBlue, float aIntensity )
    {
        if ( mScene )
        {
            const_cast<Scene*> ( mScene )->SetAmbient ( Vector4{ aRed, aGreen, aBlue, aIntensity } );
        }
    }
    void EngineWindow::GetAmbient ( float& aRed, float& aGreen, float& aBlue, float& aIntensity ) const
    {
        const Vector4 ambient = mScene ? mScene->GetAmbient() : Vector4{ 1.0f, 1.0f, 1.0f, 0.25f };
        aRed = ambient.GetX();
        aGreen = ambient.GetY();
        aBlue = ambient.GetZ();
        aIntensity = ambient.GetW();
    }
#if 0
    // Commented pending Refactor
    void EngineWindow::setModel ( const QString & filename )
    {
        /**@todo We probably don't want to expose the Resource Cache this way to avoid misuse.*/
        mNode->AttachComponent ( ModelInstance::TypeId, {},
                                 std::make_shared<ModelInstance> (
                                     Get<Model> ( filename.toUtf8().constData(),
                                             filename.toUtf8().constData() ) ) );
        assert ( mNode->GetComponent ( ModelInstance::TypeId ) && "ModelInstance is a nullptr" );
        mRenderer->Unload ( *mNode );
        mRenderer->Load ( *mNode );
        if ( ModelInstance * model_instance = reinterpret_cast<ModelInstance * > ( mNode->GetComponent ( ModelInstance::TypeId ) ) )
        {
            // Adjust camera position so model fits the frustum tightly.
            float diameter = model_instance->GetModel()->GetCenterRadii().GetRadii().GetMaxAxisLength() * 2;
            std::cout << "Diameter: " << diameter << std::endl;
            // Add the near value to the radius just in case the actual object contains the eye position.
            float half_radius = ( static_cast<float> ( geometry().size().width() ) / static_cast<float> ( geometry().size().height() ) ) / 2;
            float v1[2] = { 1, 0 };
            float v2[2] = { 1, half_radius };
            float length = sqrtf ( ( v2[0] * v2[0] ) + ( v2[1] * v2[1] ) );
            v2[0] /= length;
            v2[1] /= length;
            mFrustumVerticalHalfAngle = acosf ( ( v1[0] * v2[0] ) + ( v1[1] * v2[1] ) );

            if ( mFrustumVerticalHalfAngle == 0.0f )
            {
                throw std::runtime_error ( "mFrustumVerticalHalfAngle is zero." );
            }

            float eye_length = ( diameter ) / std::tan ( mFrustumVerticalHalfAngle );
            mCameraLocation = QVector4D (
                                  QVector3D (
                                      model_instance->GetModel()->GetCenterRadii().GetCenter() [0],
                                      model_instance->GetModel()->GetCenterRadii().GetCenter() [1],
                                      model_instance->GetModel()->GetCenterRadii().GetCenter() [2] ) +
                                  ( mCameraRotation.rotatedVector ( -forward ) * eye_length ), 1 );
            updateViewMatrix();
            mStep = eye_length / 100.0f;
        }
    }
#endif

    void EngineWindow::resizeEvent ( QResizeEvent * aResizeEvent )
    {
        if ( mIsClosing || aResizeEvent->size().isEmpty() )
        {
            return;
        }
        QWindow::resizeEvent ( aResizeEvent );
        auto renderer = qWorldEditorApp->GetRenderer();
        if ( renderer != nullptr && mWinId )
        {
            QSize window_size{ aResizeEvent->size() };
            renderer->ResizeViewport ( mWinId,
                                       0,
                                       0,
                                       window_size.width() * devicePixelRatio(),
                                       window_size.height() * devicePixelRatio() );
            Matrix4x4 projection {};
            mAspectRatio = ( static_cast<float> ( window_size.width() ) /
                             static_cast<float> ( window_size.height() ) );
            projection.Perspective ( mFieldOfView, mAspectRatio, mNear, mFar );
            renderer->SetProjectionMatrix ( mWinId, projection );
#if 0
            static const QMatrix4x4 flipMatrix (
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, -1.0f, 0.0f,
                0.0f, -1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f );
            mProjectionMatrix.setToIdentity();
            float half_radius = ( static_cast<float> ( aResizeEvent->size().width() ) / static_cast<float> ( aResizeEvent->size().height() ) ) / 2;
            mProjectionMatrix.frustum ( -half_radius, half_radius, -0.5, 0.5, 1, 1600 );
            mProjectionMatrix = mProjectionMatrix * flipMatrix;
            qWorldEditorApp->GetRenderer()->SetProjectionMatrix ( mWinId, mProjectionMatrix.constData() );
            // Calculate frustum half vertical angle (for fitting nodes into frustum)
            float v1[2] = { 1, 0 };
            float v2[2] = { 1, mWindow->GetHalfAspectRatio() };
            float length = sqrtf ( ( v2[0] * v2[0] ) + ( v2[1] * v2[1] ) );
            v2[0] /= length;
            v2[1] /= length;
            mFrustumVerticalHalfAngle = acosf ( ( v1[0] * v2[0] ) + ( v1[1] * v2[1] ) );
#endif
            if ( mPreviewOnly )
            {
                requestUpdate();
            }
            else
            {
                start();
            }
        }
        else
        {
            stop();
        }
    }

    void EngineWindow::exposeEvent ( QExposeEvent * aExposeEvent )
    {
        Q_UNUSED ( aExposeEvent );
        if ( isExposed() )
        {
            if ( mPreviewOnly )
            {
                const auto native_id = reinterpret_cast<void*> ( winId() );
                if ( mWinId != native_id )
                {
                    if ( mWinId )
                    {
                        FinishMaterialPreview();
                        qWorldEditorApp->DetachWindowFromRenderer ( mWinId );
                    }
                    mWinId = native_id;
                    qWorldEditorApp->AttachWindowToRenderer ( mWinId );
                    auto* renderer = qWorldEditorApp->GetRenderer();
                    renderer->SetClearColor ( mWinId, 0.17f, 0.18f, 0.2f, 1.0f );
                    renderer->ResizeViewport ( mWinId, 0, 0, qRound ( width() * devicePixelRatio() ),
                                               qRound ( height() * devicePixelRatio() ) );
                    mAspectRatio = static_cast<float> ( width() ) / std::max ( height(), 1 );
                }
                requestUpdate();
            }
            else
            {
                start();
            }
        }
        else
        {
            stop();
        }
    }

    bool EngineWindow::event ( QEvent * aEvent )
    {
        switch ( aEvent->type() )
        {
        case QEvent::PlatformSurface:
            if ( mPreviewOnly && mWinId &&
                 static_cast<QPlatformSurfaceEvent * > ( aEvent )->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed )
            {
                FinishMaterialPreview();
                qWorldEditorApp->DetachWindowFromRenderer ( mWinId );
                mWinId = nullptr;
            }
            return QWindow::event ( aEvent );
        case QEvent::UpdateRequest:
            if ( !mWinId || !isExposed() || !geometry().width() || !geometry().height() || !qWorldEditorApp->GetRenderer() )
            {
                return QWindow::event ( aEvent );
            }
            {
                if ( mPreviewOnly )
                {
                    if ( !mMaterialPreview )
                    {
                        return true;
                    }
                    try
                    {
                        RenderMaterialPreview();
                    }
                    catch ( const std::runtime_error& error )
                    {
                        if ( mPreviewErrorHandler )
                        {
                            mPreviewErrorHandler ( QString::fromUtf8 ( error.what() ) );
                        }
                    }
                    return true;
                }
                double delta = 0.0;
                if ( mStopWatch.isValid() )
                {
                    delta = mStopWatch.restart() * 1e-3f;
                    if ( delta > 1e-1f )
                    {
                        delta = 1.0 / 30.0;
                    }
                }
                if ( mScene )
                {
                    const_cast<Scene*> ( mScene )->Update ( delta );
                    qWorldEditorApp->GetRenderer()->SetLights ( mWinId, mScene->GetFrameLights() );
                    qWorldEditorApp->GetRenderer()->SetGlobals ( mWinId, mScene->GetGlobals() );
                }
                qWorldEditorApp->GetRenderer()->BeginRender ( mWinId );
                qWorldEditorApp->GetRenderer()->Render (
                    mWinId,
                    Matrix4x4{},
                    qWorldEditorApp->GetGridMesh(),
                    qWorldEditorApp->GetGridPipeline(),
                    &qWorldEditorApp->GetXGridMaterial(), AeonGames::Topology::LINE_LIST, 0, 2,
                    mHorizontalSpacing + 1 );
                qWorldEditorApp->GetRenderer()->Render (
                    mWinId,
                    Matrix4x4{},
                    qWorldEditorApp->GetGridMesh(),
                    qWorldEditorApp->GetGridPipeline(),
                    &qWorldEditorApp->GetYGridMaterial(), AeonGames::Topology::LINE_LIST, 2, 2,
                    mVerticalSpacing + 1 );
                /** @todo This should be the code path for edit mode,
                 * game mode should just render the scene using Window::Render(const Scene&)
                */
                if ( mScene && mScene->GetChildrenCount() )
                {
                    static constexpr uint32_t camera_component_id = crc32r ( "Camera", 6 );
                    const Frustum& frustum { qWorldEditorApp->GetRenderer()->GetFrustum ( mWinId ) };
                    // Camera nodes always get a wireframe frustum drawn, regardless
                    // of visibility culling.
                    mScene->LoopTraverseDFSPreOrder ( [this] ( const Node & aNode )
                    {
                        if ( aNode.GetComponent ( camera_component_id ) != nullptr )
                        {
                            /* Render a wireframe frustum for every camera node in the scene. */
                            Matrix4x4 projection_matrix{};
                            projection_matrix.Perspective ( mScene->GetFieldOfView(), mAspectRatio, mScene->GetNear(), mScene->GetFar() );
                            projection_matrix.Invert();
                            qWorldEditorApp->GetRenderer()->Render (
                                mWinId,
                                aNode.GetGlobalTransform() * projection_matrix,
                                qWorldEditorApp->GetAABBWireMesh(),
                                qWorldEditorApp->GetSolidColorPipeline(),
                                &qWorldEditorApp->GetSolidColorMaterial(),
                                AeonGames::Topology::LINE_LIST
                            );
                        }
                    } );

                    // Submit the scene's geometry through the render queue so the
                    // editor shares the engine's collect/submit path; the cull
                    // loop below only adds editor-specific debug wireframes.
                    mScene->BuildRenderQueue ( frustum );
                    mScene->SubmitRenderQueue ( *qWorldEditorApp->GetRenderer(), mWinId, RenderPass::Shading );
                    mScene->CullVisible ( frustum, [this] ( const Node & aNode )
                    {
                        AABB transformed_aabb = aNode.GetGlobalTransform() * aNode.GetAABB();
                        // Render Node AABBss
                        qWorldEditorApp->GetRenderer()->Render (
                            mWinId,
                            transformed_aabb.GetTransform(),
                            qWorldEditorApp->GetAABBWireMesh(),
                            qWorldEditorApp->GetSolidColorPipeline(),
                            &qWorldEditorApp->GetSolidColorMaterial(),
                            AeonGames::Topology::LINE_LIST
                        );
                        // Render Node Root
                        qWorldEditorApp->GetRenderer()->Render (
                            mWinId,
                            aNode.GetGlobalTransform() * Transform{Vector3{0.001f, 0.001f, 0.001f}, Quaternion{}, Vector3{}},
                            qWorldEditorApp->GetAABBWireMesh(),
                            qWorldEditorApp->GetSolidColorPipeline(),
                            &qWorldEditorApp->GetSolidColorMaterial(),
                            AeonGames::Topology::LINE_LIST
                        );
                        // Render AABB Center
                        qWorldEditorApp->GetRenderer()->Render (
                            mWinId,
                            Transform{Vector3{0.001f, 0.001f, 0.001f},
                                      Quaternion{},
                                      Vector3{transformed_aabb.GetCenter() }},
                            qWorldEditorApp->GetAABBWireMesh(),
                            qWorldEditorApp->GetSolidColorPipeline(),
                            &qWorldEditorApp->GetSolidColorMaterial(),
                            AeonGames::Topology::LINE_LIST
                        );
                    } );
                }
                qWorldEditorApp->GetRenderer()->EndRender ( mWinId );
                return true;
            }
        case QEvent::Close:
        {
            std::cout << LogLevel::Info << "EngineWindow received Close event" << std::endl;
            mIsClosing = true;
            return true;
        }
        default:
            return QWindow::event ( aEvent );
        }
    }

    void EngineWindow::RenderMaterialPreview()
    {
        auto* renderer = qWorldEditorApp->GetRenderer();
        renderer->BeginFrame ( mWinId );
        updateViewMatrix ( false );
        Matrix4x4 projection;
        projection.Perspective ( mFieldOfView, mAspectRatio, mNear, mFar );
        renderer->SetProjectionMatrix ( mWinId, projection );
        mMaterialPreview->Update ( 0.0 );
        GpuLight key;
        key.type = static_cast<uint32_t> ( LightType::Directional );
        key.direction_cosOuter = {-0.4f, 0.6f, -0.7f, -1};
        key.color_intensity = {1, 0.96f, 0.9f, 2.0f};
        mMaterialPreview->AddLight ( key );
        renderer->SetLights ( mWinId, mMaterialPreview->GetFrameLights() );
        renderer->SetGlobals ( mWinId, mMaterialPreview->GetGlobals() );
        renderer->RenderScene ( mWinId, *mMaterialPreview );
    }

    void EngineWindow::updateViewMatrix ( bool aRequestUpdate )
    {
        Transform view_transform;
        view_transform.SetTranslation ( Vector3 ( mCameraLocation.x(), mCameraLocation.y(), mCameraLocation.z() ) );
        view_transform.SetRotation ( Quaternion ( mCameraRotation.scalar(), mCameraRotation.x(), mCameraRotation.y(), mCameraRotation.z() ) );
        if ( mWinId )
        {
            qWorldEditorApp->GetRenderer()->SetViewMatrix ( mWinId, view_transform.GetInverted().GetMatrix() );
        }
        if ( aRequestUpdate && mPreviewOnly && mMaterialPreview )
        {
            requestUpdate();
        }
    }

    void EngineWindow::keyPressEvent ( QKeyEvent * event )
    {
        switch ( event->key() )
        {
        case Qt::Key_W:
            mCameraLocation += ( mCameraRotation.rotatedVector ( forward ) * mStep );
            break;
        case Qt::Key_S:
            mCameraLocation -= ( mCameraRotation.rotatedVector ( forward ) * mStep );
            break;
        case Qt::Key_D:
            mCameraLocation += ( mCameraRotation.rotatedVector ( right ) * mStep );
            break;
        case Qt::Key_A:
            mCameraLocation -= ( mCameraRotation.rotatedVector ( right ) * mStep );
            break;
        }
        updateViewMatrix();
        event->accept();
    }

    void EngineWindow::keyReleaseEvent ( QKeyEvent * event )
    {
        event->accept();
    }

    void EngineWindow::mouseMoveEvent ( QMouseEvent * event )
    {
        if ( event->buttons() & Qt::LeftButton )
        {
            QPointF movement = event->globalPosition() - mLastCursorPosition;
            mLastCursorPosition = event->globalPosition();
            mCameraRotation = QQuaternion::fromAxisAndAngle ( 0, 0, 1, - ( movement.x() / 2.0f ) ) * mCameraRotation;
            mCameraRotation = mCameraRotation * QQuaternion::fromAxisAndAngle ( 1, 0, 0, - ( movement.y() / 2.0f ) );
            updateViewMatrix();
        }
        event->accept();
    }

    void EngineWindow::mousePressEvent ( QMouseEvent * event )
    {
        if ( event->button() & Qt::LeftButton )
        {
            mLastCursorPosition = event->globalPosition();
        }
        event->accept();
    }

    void EngineWindow::mouseReleaseEvent ( QMouseEvent * event )
    {
        event->accept();
    }

    void EngineWindow::wheelEvent ( QWheelEvent *event )
    {
        mCameraLocation += ( ( mCameraRotation.rotatedVector ( forward ) * mStep ) *
                             ( event->angleDelta().y() / std::abs ( event->angleDelta().y() ) ) );
        updateViewMatrix();
        event->accept();
    }
}
