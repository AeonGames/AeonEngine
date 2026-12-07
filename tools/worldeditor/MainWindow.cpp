/*
Copyright (C) 2016-2022,2024,2025,2026 Rodrigo Jose Hernandez Cordoba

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
#include <QFileDialog>
#include <QFile>
#include <QCloseEvent>
#include <QMdiSubWindow>
#include <QSurfaceFormat>
#include <QColorSpace>
#include <QColor>
#include <iostream>
#include "aeongames/Renderer.hpp"
#include "aeongames/LogLevel.hpp"
#include "WorldEditor.h"
#include "MainWindow.h"
#include "SceneWindow.h"
#include "CameraSettings.h"
#include "NodeView.h"

namespace AeonGames
{
    MainWindow::MainWindow ( QWidget* parent, Qt::WindowFlags flags ) : QMainWindow{parent, flags}
    {
        mUi.setupUi ( this );

        QSurfaceFormat surface_format = QSurfaceFormat::defaultFormat();

        surface_format.setColorSpace ( QColorSpace::SRgb );
        surface_format.setRenderableType ( QSurfaceFormat::OpenGL );
        surface_format.setSwapBehavior ( QSurfaceFormat::DoubleBuffer );
        surface_format.setRedBufferSize ( 8 );
        surface_format.setGreenBufferSize ( 8 );
        surface_format.setBlueBufferSize ( 8 );
        surface_format.setAlphaBufferSize ( 8 );
        surface_format.setStencilBufferSize ( 8 );
        surface_format.setDepthBufferSize ( 24 );
        //surface_format.setSamples ( ? ); ///@< Find out what is a sensible value for multisampling
        QSurfaceFormat::setDefaultFormat ( surface_format );
    }

    MainWindow::~MainWindow() = default;

    void MainWindow::on_actionExit_triggered()
    {
        close();
    }

    void MainWindow::closeEvent ( QCloseEvent* aEvent )
    {
        mUi.mdiArea->closeAllSubWindows();
        if ( mUi.mdiArea->currentSubWindow() != nullptr )
        {
            aEvent->ignore();
            return;
        }
        QMainWindow::closeEvent ( aEvent );
    }

    void MainWindow::on_actionNewScene_triggered()
    {
        SceneWindow* sceneWindow;
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->addSubWindow ( sceneWindow = new SceneWindow ( mUi.mdiArea ) );
        mdiSubWindow->setAttribute ( Qt::WA_DeleteOnClose );
        mdiSubWindow->setWindowTitle ( tr ( "Untitled Scene" ) );
        mdiSubWindow->showMaximized();
        mdiSubWindow->setMinimumSize ( QSize ( 128, 128 ) );
        mUi.actionSave->setEnabled ( true );
        mUi.actionSaveAs->setEnabled ( true );
    }

    void MainWindow::on_actionOpen_triggered()
    {
        QString filename = QFileDialog::getOpenFileName ( this,
                           tr ( "Open Scene" ),
                           tr ( "" ),
                           tr ( "Scenes and Material Graphs (*.scn *.txt *.mgr)" ) );

        if ( ! ( filename.isEmpty() || filename.isNull() ) )
        {
            QFileInfo fileinfo ( filename );
            QFile file ( filename );
            if ( file.open ( QIODevice::ReadOnly ) && file.read ( 7 ) == "AEONMGR" )
            {
                auto* graph = new NodeView;
                auto* window = mUi.mdiArea->addSubWindow ( graph );
                window->setAttribute ( Qt::WA_DeleteOnClose );
                if ( graph->Open ( filename ) )
                {
                    window->showMaximized();
                    mUi.actionSave->setEnabled ( true );
                    mUi.actionSaveAs->setEnabled ( true );
                }
                else
                {
                    window->close();
                }
                return;
            }
            SceneWindow* sceneWindow;
            QMdiSubWindow*
            mdiSubWindow = mUi.mdiArea->addSubWindow ( sceneWindow = new SceneWindow ( mUi.mdiArea ) );
            mdiSubWindow->setAttribute ( Qt::WA_DeleteOnClose );
            mdiSubWindow->setWindowTitle ( fileinfo.absoluteFilePath() );
            mdiSubWindow->showMaximized();
            mdiSubWindow->setMinimumSize ( QSize ( 128, 128 ) );
            sceneWindow->Open ( fileinfo.absoluteFilePath().toStdString() );
            /** @todo handle open failure. */
            mUi.actionSave->setEnabled ( true );
            mUi.actionSaveAs->setEnabled ( true );
        }
    }

    void MainWindow::on_actionSave_triggered()
    {
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->currentSubWindow ();
        if ( !mdiSubWindow )
        {
            return;
        }
        if ( auto * graph = qobject_cast<NodeView * > ( mdiSubWindow->widget() ) )
        {
            graph->Save ( false );
            return;
        }
        SceneWindow* sceneWindow = qobject_cast<SceneWindow*> ( mdiSubWindow->widget() );
        if ( sceneWindow == nullptr )
        {
            return;
        }
        if ( sceneWindow->Save() )
        {
            if ( sceneWindow->HasFilePath() )
            {
                mdiSubWindow->setWindowTitle ( QString::fromStdString ( sceneWindow->GetFilePath() ) );
            }
            statusBar()->showMessage ( tr ( "File saved" ), 3000 );
            return;
        }
        on_actionSaveAs_triggered();
    }

    void MainWindow::on_actionSaveAs_triggered()
    {
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->currentSubWindow ();
        if ( !mdiSubWindow )
        {
            return;
        }
        if ( auto * graph = qobject_cast<NodeView * > ( mdiSubWindow->widget() ) )
        {
            graph->Save ( true );
            return;
        }
        SceneWindow* sceneWindow = qobject_cast<SceneWindow*> ( mdiSubWindow->widget() );
        if ( sceneWindow == nullptr )
        {
            return;
        }
        QString filename = QFileDialog::getSaveFileName ( this,
                           tr ( "Save Scene" ),
                           sceneWindow->HasFilePath() ? QString::fromStdString ( sceneWindow->GetFilePath() ) : tr ( "" ),
                           tr ( "Scene Files (*.scn *.txt)" ) );
        if ( ! ( filename.isEmpty() || filename.isNull() ) )
        {
            sceneWindow->Save ( filename.toStdString() );
            mdiSubWindow->setWindowTitle ( filename );
        }
    }

    void MainWindow::on_actionCamera_triggered()
    {
        if ( mCameraSettings == nullptr )
        {
            mCameraSettings = new CameraSettings{this};
            connect ( mCameraSettings, SIGNAL ( fieldOfViewChanged ( double ) ), this, SLOT ( fieldOfViewChanged ( double ) ) );
            connect ( mCameraSettings, SIGNAL ( nearChanged ( double ) ), this, SLOT ( nearChanged ( double ) ) );
            connect ( mCameraSettings, SIGNAL ( farChanged ( double ) ), this, SLOT ( farChanged ( double ) ) );
            connect ( mCameraSettings, SIGNAL ( ambientChanged() ), this, SLOT ( ambientChanged() ) );
        }
        // Seed the ambient controls from the active scene so the dialog reflects
        // and edits that scene's stored ambient.
        if ( QMdiSubWindow * mdiSubWindow = mUi.mdiArea->currentSubWindow() )
        {
            QColor color{};
            float intensity{};
            auto* scene = qobject_cast<SceneWindow*> ( mdiSubWindow->widget() );
            if ( scene == nullptr )
            {
                return;
            }
            scene->GetAmbient ( color, intensity );
            mCameraSettings->SetAmbient ( color, intensity );
        }
        mCameraSettings->exec();
    }

    void MainWindow::on_actionNewShader_triggered()
    {
        QMdiSubWindow* mdiSubWindow{ mUi.mdiArea->addSubWindow ( new NodeView ) };
        mdiSubWindow->setAttribute ( Qt::WA_DeleteOnClose );
        mdiSubWindow->setWindowTitle ( tr ( "Untitled Material Graph" ) );
        mdiSubWindow->showMaximized();
        mdiSubWindow->setMinimumSize ( QSize ( 128, 128 ) );
        mUi.actionSave->setEnabled ( true );
        mUi.actionSaveAs->setEnabled ( true );
    }

    void MainWindow::fieldOfViewChanged ( double aFieldOfView )
    {
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->currentSubWindow ();
        if ( !mdiSubWindow )
        {
            return;
        }
        if ( auto * scene = qobject_cast<SceneWindow * > ( mdiSubWindow->widget() ) )
        {
            scene->SetFieldOfView ( static_cast<float> ( aFieldOfView ) );
        }
    }

    void MainWindow::nearChanged ( double aNear )
    {
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->currentSubWindow ();
        if ( !mdiSubWindow )
        {
            return;
        }
        if ( auto * scene = qobject_cast<SceneWindow * > ( mdiSubWindow->widget() ) )
        {
            scene->SetNear ( static_cast<float> ( aNear ) );
        }
    }

    void MainWindow::farChanged ( double aFar )
    {
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->currentSubWindow ();
        if ( !mdiSubWindow )
        {
            return;
        }
        if ( auto * scene = qobject_cast<SceneWindow * > ( mdiSubWindow->widget() ) )
        {
            scene->SetFar ( static_cast<float> ( aFar ) );
        }
    }

    void MainWindow::ambientChanged()
    {
        QMdiSubWindow*
        mdiSubWindow = mUi.mdiArea->currentSubWindow ();
        if ( !mdiSubWindow )
        {
            return;
        }
        if ( auto * scene = qobject_cast<SceneWindow * > ( mdiSubWindow->widget() ) )
        {
            scene->SetAmbient ( mCameraSettings->GetAmbientColor(), mCameraSettings->GetAmbientIntensity() );
        }
    }
}
