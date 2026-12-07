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

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <vector>
#include <QApplication>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QGraphicsItem>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMdiSubWindow>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include "EngineWindow.h"
#include "MaterialGraphCookConfig.h"
#include "NodeView.h"
#include "WorldEditor.h"
#include "aeongames/Material.hpp"
#include "aeongames/MaterialSamplers.hpp"
#include "aeongames/MaterialGraph.hpp"
#include "aeongames/ProtoBufClasses.hpp"
#include "aeongames/ProtoBufHelpers.hpp"
#include "aeongames/Renderer.hpp"
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : PROTOBUF_WARNINGS )
#endif
#include "material.pb.h"
#include "material_graph.pb.h"
#ifdef _MSC_VER
#pragma warning( pop )
#endif

namespace AeonGames
{
    namespace
    {
        using GraphNode = MaterialGraphMsg::Node;

        QString Text ( std::string_view aText )
        {
            return QString::fromUtf8 ( aText.data(), static_cast<qsizetype> ( aText.size() ) );
        }

        template<class Message>
        void SaveMessage ( const QString& aPath, const char* aMagic, const Message& aMessage )
        {
            std::string text;
            if ( !google::protobuf::TextFormat::PrintToString ( aMessage, &text ) )
            {
                throw std::runtime_error ( "Could not serialize document" );
            }
            QSaveFile file ( aPath );
            const QByteArray data = QByteArray {aMagic} + '\n' + QByteArray::fromStdString ( text );
            if ( !file.open ( QIODevice::WriteOnly ) || file.write ( data ) != data.size() || !file.commit() )
            {
                throw std::runtime_error ( file.errorString().toStdString() );
            }
        }

        class GraphCanvas final : public QGraphicsView
        {
        public:
            using QGraphicsView::QGraphicsView;
        protected:
            void wheelEvent ( QWheelEvent* aEvent ) override
            {
                if ( aEvent->modifiers().testFlag ( Qt::ControlModifier ) )
                {
                    const double zoom = aEvent->angleDelta().y() > 0 ? 1.15 : 1.0 / 1.15;
                    if ( transform().m11() * zoom > 0.25 && transform().m11() * zoom < 4.0 )
                    {
                        scale ( zoom, zoom );
                    }
                    aEvent->accept();
                    return;
                }
                QGraphicsView::wheelEvent ( aEvent );
            }
        };

        class NodeTile final : public QGraphicsRectItem
        {
        public:
            explicit NodeTile ( const QRectF& aRect ) : QGraphicsRectItem ( aRect )
            {
                setFlags ( ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges );
            }
            std::function<void() > mMoved;
        protected:
            QVariant itemChange ( GraphicsItemChange aChange, const QVariant& aValue ) override
            {
                if ( aChange == ItemPositionHasChanged && mMoved )
                {
                    mMoved();
                }
                return QGraphicsRectItem::itemChange ( aChange, aValue );
            }
        };

        class SocketItem final : public QGraphicsEllipseItem
        {
        public:
            SocketItem ( MaterialGraphMsg::PortRef aRef, bool aOutput, MaterialSocketType aType, QGraphicsItem* aParent ) :
                QGraphicsEllipseItem ( QRectF {-6, -6, 12, 12}, aParent ),
                mRef{std::move ( aRef ) }, mOutput{aOutput}, mType{aType}
            {
                setBrush ( aType == MaterialSocketType::SURFACE ? QColor {"#62bd82"} :
                           aType == MaterialSocketType::COLOR ? QColor {"#e6bf69"} : QColor {"#9db7d5"} );
                setCursor ( Qt::CrossCursor );
                setToolTip ( Text ( mRef.port() ) );
                setZValue ( 2 );
            }
            MaterialGraphMsg::PortRef mRef;
            bool mOutput;
            MaterialSocketType mType;
        };

        class GraphScene final : public QGraphicsScene
        {
        public:
            using QGraphicsScene::QGraphicsScene;
            std::function<void ( const SocketItem&, const SocketItem& ) > mLink;
            void Reset()
            {
                mStart = nullptr;
                mWire = nullptr;
                clear();
            }
        protected:
            void mousePressEvent ( QGraphicsSceneMouseEvent* aEvent ) override
            {
                if ( aEvent->button() == Qt::LeftButton )
                {
                    mStart = SocketAt ( aEvent->scenePos() );
                    if ( mStart )
                    {
                        mWire = addPath ( {}, QPen {QColor {"#e6bf69"}, 2} );
                        aEvent->accept();
                        return;
                    }
                }
                QGraphicsScene::mousePressEvent ( aEvent );
            }
            void mouseMoveEvent ( QGraphicsSceneMouseEvent* aEvent ) override
            {
                if ( mWire )
                {
                    QPainterPath path ( mStart->scenePos() );
                    path.lineTo ( aEvent->scenePos() );
                    mWire->setPath ( path );
                    return;
                }
                QGraphicsScene::mouseMoveEvent ( aEvent );
            }
            void mouseReleaseEvent ( QGraphicsSceneMouseEvent* aEvent ) override
            {
                if ( mWire )
                {
                    auto* start = mStart;
                    const auto* end = SocketAt ( aEvent->scenePos() );
                    delete mWire;
                    mWire = nullptr;
                    mStart = nullptr;
                    if ( end && start != end )
                    {
                        mLink ( *start, *end );
                    }
                    return;
                }
                QGraphicsScene::mouseReleaseEvent ( aEvent );
            }
        private:
            SocketItem* SocketAt ( const QPointF& aPoint ) const
            {
                for ( auto * item : items ( aPoint ) )
                {
                    if ( auto * socket = dynamic_cast<SocketItem * > ( item ) )
                    {
                        return socket;
                    }
                }
                return nullptr;
            }
            SocketItem* mStart{};
            QGraphicsPathItem* mWire{};
        };
    }

    class NodeView::Impl
    {
    public:
        explicit Impl ( NodeView& aOwner ) : mOwner{aOwner}
        {
            auto* layout = new QVBoxLayout ( &aOwner );
            auto* toolbar = new QHBoxLayout;
            layout->addLayout ( toolbar );
            auto* add = new QPushButton ( NodeView::tr ( "Add Node" ) );
            auto* menu = new QMenu ( add );
            for ( const auto& type : GetMaterialNodeTypes() )
            {
                menu->addAction ( Text ( type.label ), &aOwner, [this, id = type.id] { AddNode ( id ); } );
            }
            add->setMenu ( menu );
            toolbar->addWidget ( add );
            auto* remove = new QPushButton ( NodeView::tr ( "Delete Selection" ) );
            toolbar->addWidget ( remove );
            QObject::connect ( remove, &QPushButton::clicked, &aOwner, [this] { DeleteSelection(); } );
            auto* del = new QShortcut ( QKeySequence {Qt::Key_Delete}, &aOwner );
            del->setContext ( Qt::WidgetWithChildrenShortcut );
            QObject::connect ( del, &QShortcut::activated, &aOwner, [this] { DeleteSelection(); } );
            auto* compile = new QPushButton ( NodeView::tr ( "Compile Preview" ) );
            toolbar->addWidget ( compile );
            QObject::connect ( compile, &QPushButton::clicked, &aOwner, [this] { QueueCook ( 0 ); } );
            toolbar->addStretch();

            auto* splitter = new QSplitter;
            layout->addWidget ( splitter, 1 );
            mCanvas = new GraphCanvas;
            mCanvas->setRenderHint ( QPainter::Antialiasing );
            mCanvas->setDragMode ( QGraphicsView::RubberBandDrag );
            mCanvas->setTransformationAnchor ( QGraphicsView::AnchorUnderMouse );
            mCanvas->setBackgroundBrush ( QColor {"#20252d"} );
            mScene = new GraphScene ( mCanvas );
            mScene->mLink = [this] ( const SocketItem & aFirst, const SocketItem & aSecond )
            {
                Link ( aFirst, aSecond );
            };
            mCanvas->setScene ( mScene );
            splitter->addWidget ( mCanvas );

            auto* inspector = new QWidget;
            auto* side = new QVBoxLayout ( inspector );
            side->addWidget ( new QLabel ( NodeView::tr ( "Node Settings" ) ) );
            mSettings = new QWidget;
            auto* settings_layout = new QVBoxLayout ( mSettings );
            settings_layout->setContentsMargins ( 0, 0, 0, 0 );
            mNodeLabel = new QLabel;
            settings_layout->addWidget ( mNodeLabel );
            mFactor = new QDoubleSpinBox;
            mFactor->setPrefix ( NodeView::tr ( "Factor: " ) );
            mFactor->setDecimals ( 5 );
            mFactor->setRange ( -10000, 10000 );
            settings_layout->addWidget ( mFactor );
            mSlot = new QComboBox;
            for ( const char * name :
                  {"Diffuse", "Metallic", "Roughness", "Occlusion", "Emissive"
                  } )
            {
                mSlot->addItem ( NodeView::tr ( name ) );
            }
            settings_layout->addWidget ( mSlot );
            side->addWidget ( mSettings );
            QObject::connect ( mScene, &QGraphicsScene::selectionChanged, &aOwner, [this] { UpdateSettings(); } );
            QObject::connect ( mFactor, &QDoubleSpinBox::valueChanged, &aOwner, [this] ( double aValue )
            {
                if ( auto * node = FindNode ( SelectedNode() ) )
                {
                    node->set_factor ( static_cast<float> ( aValue ) );
                    Changed();
                }
            } );
            QObject::connect ( mSlot, &QComboBox::currentIndexChanged, &aOwner, [this] ( int aIndex )
            {
                if ( auto * node = FindNode ( SelectedNode() ); node && aIndex >= 0 )
                {
                    node->set_texture_slot ( static_cast<GraphNode::TextureSlot> ( aIndex ) );
                    Changed();
                }
            } );

            side->addWidget ( new QLabel ( NodeView::tr ( "Preview Material" ) ) );
            auto* instance = new QComboBox;
            instance->addItems ( {NodeView::tr ( "Instance A" ), NodeView::tr ( "Instance B" ) } );
            side->addWidget ( instance );
            QObject::connect ( instance, &QComboBox::currentIndexChanged, &aOwner, [this] ( int aIndex )
            {
                if ( aIndex < 0 )
                {
                    return;
                }
                mInstance = static_cast<size_t> ( aIndex );
                mTextureSlot->setCurrentIndex ( 0 );
                UpdateTexturePath();
                UpdatePreview();
            } );
            AddButton ( *side, NodeView::tr ( "Base Color Tint..." ), [this]
            {
                auto& material = mInstances[mInstance];
                const QColor tint = QColorDialog::getColor ( material.tint, &mOwner, NodeView::tr ( "Base Color Tint" ) );
                if ( tint.isValid() )
                {
                    material.tint = tint;
                    UpdatePreview();
                }
            } );
            mTextureSlot = new QComboBox;
            for ( const auto& slot : kMaterialSamplerSlots )
            {
                mTextureSlot->addItem ( QString::fromUtf8 ( slot.name ) );
            }
            side->addWidget ( mTextureSlot );
            mTexturePath = new QLabel;
            mTexturePath->setWordWrap ( true );
            mTexturePath->setTextFormat ( Qt::PlainText );
            side->addWidget ( mTexturePath );
            QObject::connect ( mTextureSlot, &QComboBox::currentIndexChanged, &aOwner, [this] { UpdateTexturePath(); } );
            AddButton ( *side, NodeView::tr ( "Set Texture..." ), [this] { PickTexture(); } );
            AddButton ( *side, NodeView::tr ( "Clear Texture" ), [this]
            {
                mInstances[mInstance].textures[static_cast<size_t> ( mTextureSlot->currentIndex() )].clear();
                UpdateTexturePath();
                UpdatePreview();
            } );
            AddButton ( *side, NodeView::tr ( "Save Material Instance..." ), [this] { SaveInstance(); } );
            mPreview = new EngineWindow ( EngineWindow::Purpose::MATERIAL_PREVIEW );
            auto* viewport = QWidget::createWindowContainer ( mPreview );
            viewport->setMinimumSize ( 240, 200 );
            side->addWidget ( viewport, 1 );
            splitter->addWidget ( inspector );
            splitter->setStretchFactor ( 0, 2 );
            splitter->setStretchFactor ( 1, 1 );

            mStatus = new QLabel;
            mStatus->setWordWrap ( true );
            mStatus->setTextFormat ( Qt::PlainText );
            mStatus->setSizePolicy ( QSizePolicy::Preferred, QSizePolicy::Maximum );
            mStatus->setTextInteractionFlags ( Qt::TextSelectableByMouse );
            layout->addWidget ( mStatus );
            mPreview->SetPreviewErrorHandler ( [this] ( const QString & aError )
            {
                Report ( aError, true );
            } );
            mPreview->setTitle ( NodeView::tr ( "Material Preview" ) );
            mTimer.setSingleShot ( true );
            QObject::connect ( &mTimer, &QTimer::timeout, &aOwner, [this] { Cook(); } );
            QObject::connect ( &mCooker, &QProcess::errorOccurred, &aOwner, [this] ( QProcess::ProcessError aError )
            {
                if ( aError == QProcess::FailedToStart )
                {
                    Report ( mCooker.errorString(), true );
                    if ( mCookingRevision != mRevision )
                    {
                        mTimer.start ( 0 );
                    }
                }
            } );
            QObject::connect ( &mCooker, &QProcess::finished, &aOwner, [this] ( int aCode, QProcess::ExitStatus aStatus )
            {
                CookFinished ( aCode, aStatus );
            } );
            mCooker.setProcessChannelMode ( QProcess::MergedChannels );
            mInstances[0].tint = QColor {"#e28a55"};
            mInstances[1].tint = QColor {"#5899ef"};
            UpdateTexturePath();
            auto* pbr = mGraph.add_node();
            pbr->set_id ( 1 );
            pbr->set_type ( "principled_pbr" );
            pbr->mutable_position()->set_y ( 60 );
            auto* output = mGraph.add_node();
            output->set_id ( 2 );
            output->set_type ( "material_output" );
            output->mutable_position()->set_x ( 250 );
            output->mutable_position()->set_y ( 60 );
            auto* link = mGraph.add_link();
            link->mutable_source()->set_node ( 1 );
            link->mutable_source()->set_port ( "surface" );
            link->mutable_target()->set_node ( 2 );
            link->mutable_target()->set_port ( "surface" );
            RebuildCanvas();
            QueueCook ( 0 );
        }

        ~Impl()
        {
            mTimer.stop();
            QObject::disconnect ( &mCooker, nullptr, &mOwner, nullptr );
            QObject::disconnect ( mScene, nullptr, &mOwner, nullptr );
            if ( mCooker.state() != QProcess::NotRunning )
            {
                mCooker.kill();
                mCooker.waitForFinished();
            }
            mPreview->stop();
            mPreview->SetPreviewErrorHandler ( {} );
            mPreview->FinishMaterialPreview();
            auto* renderer = qWorldEditorApp->GetRenderer();
            if ( renderer && mMaterial )
            {
                renderer->UnloadMaterial ( *mMaterial );
            }
            if ( renderer && mPipeline )
            {
                renderer->UnloadPipeline ( *mPipeline );
            }
        }

        bool Open ( const QString& aPath )
        {
            try
            {
                QFile file ( aPath );
                if ( !file.open ( QIODevice::ReadOnly ) )
                {
                    throw std::runtime_error ( file.errorString().toStdString() );
                }
                const QByteArray bytes = file.readAll();
                auto graph = LoadProtoBufObject<MaterialGraphMsg> ( bytes.constData(), static_cast<size_t> ( bytes.size() ), "AEONMGR"_mgk );
                if ( static_cast<size_t> ( graph.node_size() ) > kMaterialGraphMaxNodes )
                {
                    throw std::runtime_error ( "Material graph exceeds the node limit" );
                }
                mGraph = std::move ( graph );
                mPath = aPath;
                mDirty = false;
                UpdateTitle();
                RebuildCanvas();
                QueueCook ( 0 );
                return true;
            }
            catch ( const std::runtime_error& error )
            {
                QMessageBox::warning ( &mOwner, NodeView::tr ( "Open Material Graph" ), Text ( error.what() ) );
                return false;
            }
        }

        bool Save ( bool aSaveAs )
        {
            QString path = aSaveAs || mPath.isEmpty() ?
                           QFileDialog::getSaveFileName ( &mOwner, NodeView::tr ( "Save Material Graph" ), mPath,
                               NodeView::tr ( "Material Graph (*.mgr)" ) ) : mPath;
            if ( path.isEmpty() )
            {
                return false;
            }
            if ( QFileInfo {path}.suffix().isEmpty() )
            {
                path += ".mgr";
            }
            try
            {
                SaveMessage ( path, "AEONMGR", mGraph );
                mPath = path;
                mDirty = false;
                UpdateTitle();
                return true;
            }
            catch ( const std::runtime_error& error )
            {
                QMessageBox::warning ( &mOwner, NodeView::tr ( "Save Material Graph" ), Text ( error.what() ) );
                return false;
            }
        }

        bool ConfirmClose()
        {
            if ( !mDirty )
            {
                return true;
            }
            const auto answer = QMessageBox::question ( &mOwner, NodeView::tr ( "Close Material Graph" ),
                                NodeView::tr ( "Save changes to this material graph?" ),
                                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel );
            return answer == QMessageBox::Discard || ( answer == QMessageBox::Save && Save ( false ) );
        }

    private:
        struct PreviewInstance
        {
            QColor tint;
            std::array<QString, kMaterialSamplerSlots.size() > textures;
        };

        void AddButton ( QVBoxLayout& aLayout, const QString& aLabel, std::function<void() > aAction )
        {
            auto* button = new QPushButton ( aLabel );
            QObject::connect ( button, &QPushButton::clicked, &mOwner, std::move ( aAction ) );
            aLayout.addWidget ( button );
        }

        GraphNode* FindNode ( uint32_t aId )
        {
            for ( auto& node : *mGraph.mutable_node() )
            {
                if ( node.id() == aId )
                {
                    return &node;
                }
            }
            return nullptr;
        }

        uint32_t SelectedNode() const
        {
            for ( const auto * item : mScene->selectedItems() )
            {
                if ( dynamic_cast<const NodeTile * > ( item ) )
                {
                    return item->data ( 0 ).toUInt();
                }
            }
            return 0;
        }

        void UpdateSettings()
        {
            const auto* node = FindNode ( SelectedNode() );
            const QSignalBlocker factor_block ( mFactor );
            const QSignalBlocker slot_block ( mSlot );
            mNodeLabel->setText ( node ? NodeView::tr ( "Node %1" ).arg ( node->id() ) : NodeView::tr ( "Select a node" ) );
            const auto types = GetMaterialNodeTypes();
            const auto type = node ? std::ranges::find ( types, node->type(), &MaterialNodeType::id ) : types.end();
            mFactor->setVisible ( type != types.end() && type->setting == MaterialNodeType::Setting::FACTOR );
            mSlot->setVisible ( type != types.end() && type->setting == MaterialNodeType::Setting::TEXTURE_SLOT );
            if ( node )
            {
                mFactor->setValue ( node->has_factor() ? node->factor() : 1.0 );
                mSlot->setCurrentIndex ( node->texture_slot() );
            }
        }

        void UpdateTitle()
        {
            if ( auto * window = qobject_cast<QMdiSubWindow * > ( mOwner.parentWidget() ) )
            {
                window->setWindowTitle ( ( mPath.isEmpty() ? NodeView::tr ( "Untitled Material Graph" ) :
                                           QFileInfo {mPath}.fileName() ) + ( mDirty ? " *" : "" ) );
            }
        }

        void Changed ( bool aCook = true )
        {
            mDirty = true;
            UpdateTitle();
            if ( aCook )
            {
                QueueCook ( 250 );
            }
        }

        void AddNode ( std::string_view aType )
        {
            if ( static_cast<size_t> ( mGraph.node_size() ) >= kMaterialGraphMaxNodes )
            {
                Report ( NodeView::tr ( "The graph is limited to 256 nodes." ), true );
                return;
            }
            uint32_t id = 1;
            while ( FindNode ( id ) )
            {
                ++id;
            }
            auto* node = mGraph.add_node();
            node->set_id ( id );
            node->set_type ( std::string {aType} );
            auto point = mCanvas->mapToScene ( mCanvas->viewport()->rect().center() );
            while ( mScene->itemAt ( point + QPointF {10, 10}, QTransform{} ) )
            {
                point += QPointF {35, 25};
            }
            node->mutable_position()->set_x ( point.x() );
            node->mutable_position()->set_y ( point.y() );
            RebuildCanvas();
            Changed();
        }

        void RebuildCanvas()
        {
            mWires.clear();
            mSockets.clear();
            mScene->Reset();
            const auto types = GetMaterialNodeTypes();
            int index = 0;
            for ( const auto& node : mGraph.node() )
            {
                const auto type = std::ranges::find ( types, node.type(), &MaterialNodeType::id );
                const size_t rows = type == types.end() ? 1 : std::max ( type->inputs.size(), type->outputs.size() );
                auto* item = new NodeTile ( QRectF {0, 0, 220, 40.0 + 24.0 * rows} );
                item->setData ( 0, node.id() );
                item->setBrush ( QColor {"#3d4858"} );
                item->setPen ( QPen {QColor {"#8794a4"}} );
                item->setZValue ( 1 );
                mScene->addItem ( item );
                item->setPos ( node.has_position() && std::isfinite ( node.position().x() ) && std::isfinite ( node.position().y() ) ?
                               QPointF {node.position().x(), node.position().y() } :
                               QPointF {250.0 * index, 60} );
                ++index;
                auto* label = new QGraphicsSimpleTextItem ( NodeView::tr ( "%1  #%2" )
                    .arg ( Text ( type == types.end() ? std::string_view {node.type() } : type->label ) ).arg ( node.id() ), item );
                label->setBrush ( Qt::white );
                label->setPos ( 10, 6 );
                const auto pins = [&] ( std::span<const MaterialSocket> aPorts, bool aOutput )
                {
                    double y = 39;
                    for ( const auto& port : aPorts )
                    {
                        MaterialGraphMsg::PortRef ref;
                        ref.set_node ( node.id() );
                        ref.set_port ( std::string {port.id} );
                        auto* pin = new SocketItem ( std::move ( ref ), aOutput, port.type, item );
                        pin->setPos ( aOutput ? 220 : 0, y );
                        mSockets.push_back ( pin );
                        auto* text = new QGraphicsSimpleTextItem ( Text ( port.id ), item );
                        text->setBrush ( Qt::white );
                        text->setPos ( aOutput ? 208 - text->boundingRect().width() : 12, y - 9 );
                        y += 24;
                    }
                };
                if ( type != types.end() )
                {
                    pins ( type->inputs, false );
                    pins ( type->outputs, true );
                }
                item->mMoved = [this, item, id = node.id()]
                {
                    if ( auto * moved = FindNode ( id ) )
                    {
                        moved->mutable_position()->set_x ( item->pos().x() );
                        moved->mutable_position()->set_y ( item->pos().y() );
                        UpdateWires();
                        Changed ( false );
                    }
                };
            }
            for ( int i = 0; i < mGraph.link_size(); ++i )
            {
                auto* wire = mScene->addPath ( {}, QPen {QColor {"#a4c2dd"}, 3} );
                wire->setData ( 1, i );
                wire->setFlag ( QGraphicsItem::ItemIsSelectable );
                mWires.push_back ( wire );
            }
            UpdateWires();
            UpdateSettings();
        }

        void UpdateWires()
        {
            const auto socket = [this] ( const MaterialGraphMsg::PortRef & aRef, bool aOutput ) -> const SocketItem *
            {
                const auto it = std::ranges::find_if ( mSockets, [&] ( const SocketItem * aSocket )
                {
                    return aSocket->mOutput == aOutput && aSocket->mRef.node() == aRef.node() &&
                        aSocket->mRef.port() == aRef.port();
                } );
                return it == mSockets.end() ? nullptr : *it;
            };
            for ( int i = 0; i < mGraph.link_size(); ++i )
            {
                const auto& link = mGraph.link ( i );
                if ( const auto * from = socket ( link.source(), true ) )
                {
                    if ( const auto * to = socket ( link.target(), false ) )
                    {
                        const QPointF a = from->scenePos(), b = to->scenePos();
                        const double bend = std::max ( 30.0, std::abs ( b.x() - a.x() ) * 0.45 );
                        QPainterPath path ( a );
                        path.cubicTo ( a + QPointF {bend, 0}, b - QPointF {bend, 0}, b );
                        mWires[static_cast<size_t> ( i )]->setPath ( path );
                    }
                }
            }
        }

        void Link ( const SocketItem& aFirst, const SocketItem& aSecond )
        {
            const auto& from = aFirst.mOutput ? aFirst : aSecond;
            const auto& to = aFirst.mOutput ? aSecond : aFirst;
            if ( !from.mOutput || to.mOutput || from.mType != to.mType )
            {
                Report ( NodeView::tr ( "Connect an output to a matching input on node %1." ).arg ( to.mRef.node() ), true );
                return;
            }
            for ( int i = 0; i < mGraph.link_size(); ++i )
            {
                const auto& target = mGraph.link ( i ).target();
                if ( target.node() == to.mRef.node() && target.port() == to.mRef.port() )
                {
                    mGraph.mutable_link()->DeleteSubrange ( i, 1 );
                    break;
                }
            }
            auto* link = mGraph.add_link();
            *link->mutable_source() = from.mRef;
            *link->mutable_target() = to.mRef;
            RebuildCanvas();
            Changed();
        }

        void DeleteSelection()
        {
            const auto selected = mScene->selectedItems();
            if ( selected.empty() )
            {
                return;
            }
            std::vector<uint32_t> nodes;
            std::vector<int> links;
            for ( const auto * item : selected )
            {
                if ( dynamic_cast<const NodeTile * > ( item ) )
                {
                    nodes.push_back ( item->data ( 0 ).toUInt() );
                }
                else if ( item->data ( 1 ).isValid() )
                {
                    links.push_back ( item->data ( 1 ).toInt() );
                }
            }
            const auto removed = [&] ( uint32_t aNode )
            {
                return std::ranges::find ( nodes, aNode ) != nodes.end();
            };
            for ( int i = mGraph.link_size() - 1; i >= 0; --i )
            {
                const auto& link = mGraph.link ( i );
                if ( removed ( link.source().node() ) || removed ( link.target().node() ) ||
                     std::ranges::find ( links, i ) != links.end() )
                {
                    mGraph.mutable_link()->DeleteSubrange ( i, 1 );
                }
            }
            for ( int i = mGraph.node_size() - 1; i >= 0; --i )
            {
                if ( removed ( mGraph.node ( i ).id() ) )
                {
                    mGraph.mutable_node()->DeleteSubrange ( i, 1 );
                }
            }
            RebuildCanvas();
            Changed();
        }

        void Report ( const QString& aMessage, bool aError )
        {
            mStatus->setStyleSheet ( aError ? "color: #d75858" : "" );
            mStatus->setText ( aMessage );
            const auto match = QRegularExpression {R"(\bnode (\d+))", QRegularExpression::CaseInsensitiveOption}.match ( aMessage );
            for ( auto * item : mScene->items() )
            {
                if ( auto * tile = dynamic_cast<NodeTile * > ( item ) )
                {
                    const bool selected = aError && match.hasMatch() && tile->data ( 0 ).toUInt() == match.captured ( 1 ).toUInt();
                    tile->setPen ( QPen {QColor {selected ? "#e66e65" : "#8794a4"}, selected ? 3.0 : 1.0} );
                }
            }
        }

        void QueueCook ( int aDelay )
        {
            ++mRevision;
            mTimer.start ( aDelay );
        }

        void Cook()
        {
            if ( mCooker.state() != QProcess::NotRunning )
            {
                return;
            }
            try
            {
                const auto hook = QByteArray::fromStdString ( CompileMaterialGraph ( mGraph ) );
                if ( mPipeline && hook == mCurrentHook )
                {
                    Report ( NodeView::tr ( "Preview up to date." ), false );
                    return;
                }
                if ( !mCookDirectory.isValid() )
                {
                    throw std::runtime_error ( mCookDirectory.errorString().toStdString() );
                }
                mPendingHook = hook;
                QFile file ( mCookDirectory.filePath ( "graph.glsl" ) );
                if ( !file.open ( QIODevice::WriteOnly ) || file.write ( hook ) != hook.size() || !file.flush() )
                {
                    throw std::runtime_error ( file.errorString().toStdString() );
                }
                file.close();
                const QString source = QString::fromUtf8 ( kGraphShaderSource );
                const auto renderer = qWorldEditorApp->GetRendererName();
                mCookingRevision = mRevision;
                mCookingMetal = false;
                Report ( NodeView::tr ( "Cooking preview..." ), false );
                mCooker.start ( QString::fromUtf8 ( kGraphCmake ),
                {
                    "-DTEMPLATE=" + source + "/clustered_lit.frag", "-DSTOCK=" + source + "/pbr_surface.glsl",
                    "-DVERTEX=" + source + "/static_mesh.vert", "-DHOOK=" + file.fileName(),
                            "-DOUTPUT=" + mCookDirectory.filePath ( "preview.frag" ),
                            "-DWORK_DIR=" + mCookDirectory.path(), "-DVALIDATOR=" + QString::fromUtf8 ( kGraphGlslang ),
                            renderer == "OpenGL" ? "-DVALIDATE_OPENGL=ON" :
                            renderer == "Metal" ? "-DVALIDATE_METAL=ON" : "-DVALIDATE_VULKAN=ON",
                            "-P", source + "/ComposeSurface.cmake"
                } );
            }
            catch ( const std::runtime_error& error )
            {
                Report ( Text ( error.what() ), true );
            }
        }

        void CookFinished ( int aCode, QProcess::ExitStatus aStatus )
        {
            const auto diagnostics = QString::fromLocal8Bit ( mCooker.readAll() ).trimmed();
            if ( mCookingRevision != mRevision )
            {
                if ( !mTimer.isActive() )
                {
                    mTimer.start ( 0 );
                }
                return;
            }
            if ( aStatus != QProcess::NormalExit || aCode != 0 )
            {
                Report ( diagnostics.isEmpty() ? NodeView::tr ( "Shader cook failed." ) : diagnostics, true );
                return;
            }
            if ( !mCookingMetal && !QString::fromUtf8 ( kGraphMetalCompiler ).isEmpty() )
            {
                mCookingMetal = true;
                const auto path = mCookDirectory.filePath ( "preview.frag" );
                mCooker.start ( QDir ( QApplication::applicationDirPath() ).filePath ( "metal-shader-tool" ),
                {
                    "--stage", "frag", "--input", path, "--output", path + ".metal", "--interface", path + ".interface",
                    "--work-dir", mCookDirectory.filePath ( "metal" ), "--glslang", QString::fromUtf8 ( kGraphGlslang ),
                                                "--spirv-cross", QString::fromUtf8 ( kGraphSpirvCross ), "--metal-compiler", QString::fromUtf8 ( kGraphMetalCompiler ),
                                                "--sdk-root", QString::fromUtf8 ( kGraphMetalSdk )
                } );
                return;
            }
            try
            {
                auto pipeline = std::make_unique<Pipeline>();
#ifdef _WIN32
                pipeline->LoadCookedSurface ( mCookDirectory.filePath ( "preview.frag" ).toStdWString() );
#else
                pipeline->LoadCookedSurface ( mCookDirectory.filePath ( "preview.frag" ).toStdString() );
#endif
                PublishPreview ( std::move ( pipeline ), MakePreviewMaterial() );
                mCurrentHook = mPendingHook;
                Report ( NodeView::tr ( "Shader compiled. Preview up to date." ), false );
            }
            catch ( const std::runtime_error& error )
            {
                Report ( Text ( error.what() ), true );
            }
        }

        MaterialMsg InstanceData() const
        {
            const auto& entry = mInstances[mInstance];
            MaterialMsg message;
            auto* tint = message.add_property();
            tint->set_name ( "BaseColorFactor" );
            tint->mutable_vector4()->set_x ( entry.tint.redF() );
            tint->mutable_vector4()->set_y ( entry.tint.greenF() );
            tint->mutable_vector4()->set_z ( entry.tint.blueF() );
            tint->mutable_vector4()->set_w ( 1 );
            auto* metal = message.add_property();
            metal->set_name ( "MetallicFactor" );
            metal->set_scalar_float ( 0.15f );
            auto* roughness = message.add_property();
            roughness->set_name ( "RoughnessFactor" );
            roughness->set_scalar_float ( 0.65f );
            for ( size_t i = 0; i < kMaterialSamplerSlots.size(); ++i )
            {
                if ( !entry.textures[i].isEmpty() )
                {
                    auto* sampler = message.add_sampler();
                    sampler->set_name ( kMaterialSamplerSlots[i].name );
                    sampler->mutable_image()->set_path ( entry.textures[i].toStdString() );
                }
            }
            return message;
        }

        std::unique_ptr<Material> MakePreviewMaterial() const
        {
            auto material = std::make_unique<Material>();
            material->LoadFromPBMsg ( InstanceData() );
            return material;
        }

        void PublishPreview ( std::unique_ptr<Pipeline> aPipeline, std::unique_ptr<Material> aMaterial )
        {
            auto* renderer = qWorldEditorApp->GetRenderer();
            mPreview->FinishMaterialPreview();
            mPreview->SetMaterialPreview ( aPipeline ? *aPipeline : *mPipeline, *aMaterial );
            if ( renderer && mMaterial )
            {
                renderer->UnloadMaterial ( *mMaterial );
            }
            mMaterial = std::move ( aMaterial );
            if ( aPipeline )
            {
                if ( renderer && mPipeline )
                {
                    renderer->UnloadPipeline ( *mPipeline );
                }
                mPipeline = std::move ( aPipeline );
            }
        }

        void UpdatePreview()
        {
            if ( !mPipeline )
            {
                return;
            }
            try
            {
                PublishPreview ( nullptr, MakePreviewMaterial() );
            }
            catch ( const std::runtime_error& error )
            {
                Report ( Text ( error.what() ), true );
            }
        }

        void PickTexture()
        {
            QDir game ( QDir::current().filePath ( "game" ) );
            for ( const auto& root : GetResourcePath() )
            {
                if ( QDir ( Text ( root ) ).exists ( "shaders/surfaces" ) )
                {
                    game = QDir ( Text ( root ) );
                    break;
                }
            }
            const QString path = QFileDialog::getOpenFileName ( &mOwner, NodeView::tr ( "Select a Game Texture" ),
                                 game.absolutePath(), NodeView::tr ( "Images (*.png *.hdr)" ) );
            if ( path.isEmpty() )
            {
                return;
            }
            const QString relative = game.relativeFilePath ( path );
            if ( relative.startsWith ( "../" ) || QDir::isAbsolutePath ( relative ) || GetResourceSize ( relative.toStdString() ) == 0 )
            {
                Report ( NodeView::tr ( "Select a texture from the indexed game directory." ), true );
                return;
            }
            mInstances[mInstance].textures[static_cast<size_t> ( mTextureSlot->currentIndex() )] = relative;
            UpdateTexturePath();
            UpdatePreview();
        }

        void UpdateTexturePath()
        {
            const auto& path = mInstances[mInstance].textures[static_cast<size_t> ( mTextureSlot->currentIndex() )];
            mTexturePath->setText ( path.isEmpty() ? NodeView::tr ( "Stock texture" ) : path );
        }

        void SaveInstance()
        {
            const auto shader = QFileInfo {mPath}.completeBaseName();
            if ( !QRegularExpression {"^[a-z][a-z0-9_]*$"}.match ( shader ).hasMatch() )
            {
                Report ( NodeView::tr ( "Save the graph with a lowercase shader name before exporting a material." ), true );
                return;
            }
            const QString path = QFileDialog::getSaveFileName ( &mOwner, NodeView::tr ( "Save Material Instance" ), {},
                                 NodeView::tr ( "Material Files (*.txt)" ) );
            if ( path.isEmpty() )
            {
                return;
            }
            try
            {
                auto message = InstanceData();
                message.set_surface_shader ( shader.toStdString() );
                SaveMessage ( path, "AEONMTL", message );
                Report ( NodeView::tr ( "Material saved. Cook the graph as '%1' before using it in a game." ).arg ( shader ), false );
            }
            catch ( const std::runtime_error& error )
            {
                Report ( Text ( error.what() ), true );
            }
        }

        NodeView& mOwner;
        MaterialGraphMsg mGraph;
        QString mPath;
        bool mDirty{};
        GraphCanvas* mCanvas{};
        GraphScene* mScene{};
        QLabel* mStatus{};
        QLabel* mNodeLabel{};
        QWidget* mSettings{};
        QDoubleSpinBox* mFactor{};
        QComboBox* mSlot{};
        QComboBox* mTextureSlot{};
        QLabel* mTexturePath{};
        EngineWindow* mPreview{};
        std::vector<SocketItem*> mSockets;
        std::vector<QGraphicsPathItem*> mWires;
        std::array<PreviewInstance, 2> mInstances;
        size_t mInstance{};
        std::unique_ptr<Material> mMaterial;
        std::unique_ptr<Pipeline> mPipeline;
        QTemporaryDir mCookDirectory;
        QProcess mCooker;
        QTimer mTimer;
        size_t mRevision{};
        size_t mCookingRevision{};
        bool mCookingMetal{};
        QByteArray mCurrentHook;
        QByteArray mPendingHook;
    };

    NodeView::NodeView ( QWidget* aParent ) : QWidget ( aParent ), mImpl{std::make_unique<Impl> ( *this ) } {}
    NodeView::~NodeView() = default;

    bool NodeView::Open ( const QString& aPath )
    {
        return mImpl->Open ( aPath );
    }

    bool NodeView::Save ( bool aSaveAs )
    {
        return mImpl->Save ( aSaveAs );
    }

    void NodeView::closeEvent ( QCloseEvent* aEvent )
    {
        if ( !mImpl->ConfirmClose() )
        {
            aEvent->ignore();
            return;
        }
        QWidget::closeEvent ( aEvent );
    }
}
