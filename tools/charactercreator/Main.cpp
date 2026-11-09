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
#include "aeongames/AeonEngine.hpp"
#include "CreatorWindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <iostream>
#include <stdexcept>

int main ( int argc, char** argv )
{
#if defined(__linux__)
    if ( qEnvironmentVariableIsEmpty ( "QT_QPA_PLATFORM" ) )
    {
        qputenv ( "QT_QPA_PLATFORM", "xcb" );
    }
#endif
    QApplication application {argc, argv};
    application.setOrganizationName ( "AeonGames" );
    application.setApplicationName ( "Character Creator" );
    QCommandLineParser parser;
    parser.setApplicationDescription ( "AeonEngine Character Creator" );
    parser.addHelpOption();
#if defined(__APPLE__)
    const QString default_renderer {"Metal"};
#else
    const QString default_renderer {"Vulkan"};
#endif
    parser.addOption ( {{"r", "renderer"}, "Engine renderer plugin.", "renderer", default_renderer} );
    parser.addOption ( {{"l", "library"}, "Character library database.", "database"} );
    parser.addOption ( {{"p", "package"}, "Import a SIDEKICK Unity package (repeatable).", "unitypackage"} );
    parser.addOption ( {"recipe", "Open a saved character recipe.", "json"} );
    parser.addOption ( {"preset", "Select a complete outfit by name.", "name"} );
    parser.addOption ( {"screenshot", "Capture the engine preview and exit.", "png"} );
    parser.addOption ( {"ui-screenshot", "Capture the complete creator window and exit.", "png"} );
    parser.addOption ( {"capture-requests", "Enable opt-in captures requested by native GUI tests.", "directory"} );
    parser.addOption ( {"smoke-test", "Exercise edits, undo/redo, recipe reload, native export, and rendered captures.", "directory"} );
    parser.addOption ( {"size", "Initial window size.", "WIDTHxHEIGHT", "1440x900"} );
    parser.process ( application );
#if defined(__linux__)
    if ( QApplication::platformName() != "xcb" )
    {
        std::cerr << "The engine viewport requires Qt's xcb platform on Linux (QT_QPA_PLATFORM=xcb)." << std::endl;
        return 1;
    }
#endif
    if ( !QFile::exists ( "game/config" ) )
    {
        QDir::setCurrent ( AEON_SOURCE_DIR );
    }
    bool initialized{false};
    int result{1};
    try
    {
        initialized = AeonGames::InitializeGlobalEnvironment();
        if ( !initialized )
        {
            throw std::runtime_error ( "Unable to initialize AeonEngine." );
        }
        {
            AeonGames::CreatorWindow window{parser.value ( "renderer" ).toStdString() };
            const bool automated = parser.isSet ( "screenshot" ) || parser.isSet ( "ui-screenshot" ) ||
                                   parser.isSet ( "smoke-test" ) || parser.isSet ( "capture-requests" );
            window.SetAutomated ( automated );
            if ( automated )
            {
                window.setAttribute ( Qt::WA_ShowWithoutActivating );
            }
            const QStringList dimensions = parser.value ( "size" ).split ( 'x' );
            if ( dimensions.size() != 2 || dimensions[0].toInt() < 800 || dimensions[1].toInt() < 600 )
            {
                throw std::runtime_error ( "Window size must be WIDTHxHEIGHT, at least 800x600." );
            }
            window.resize ( dimensions[0].toInt(), dimensions[1].toInt() );
            if ( parser.isSet ( "recipe" ) )
            {
                window.LoadRecipe ( parser.value ( "recipe" ) );
            }
            else
            {
                const QString database = parser.isSet ( "library" ) ? parser.value ( "library" ) : "game/sidekick/characters.db";
                if ( QFile::exists ( database ) )
                {
                    window.OpenDatabase ( database );
                }
                else if ( parser.isSet ( "library" ) )
                {
                    throw std::runtime_error ( "Character database does not exist." );
                }
                if ( parser.isSet ( "package" ) )
                {
                    window.ImportPackages ( parser.values ( "package" ) );
                }
            }
            if ( parser.isSet ( "preset" ) )
            {
                window.SelectPreset ( parser.value ( "preset" ) );
            }
            if ( parser.isSet ( "capture-requests" ) )
            {
                window.WatchCaptureRequests ( parser.value ( "capture-requests" ) );
            }
            window.show();
            if ( parser.isSet ( "screenshot" ) || parser.isSet ( "ui-screenshot" ) || parser.isSet ( "smoke-test" ) )
            {
                QTimer::singleShot ( 0, &window, [&window, &parser, &application]
                {
                    if ( parser.isSet ( "smoke-test" ) )
                {
                    window.RunSmokeTest ( parser.value ( "smoke-test" ) );
                    }
                    else
                    {
                        window.Capture ( parser.value ( "screenshot" ), parser.value ( "ui-screenshot" ), [&application] { application.quit(); } );
                    }
                } );
                QTimer::singleShot ( 30000, &application, [&application] { application.exit ( 2 ); } );
            }
            result = application.exec();
        }
    }
    catch ( const std::exception& exception )
    {
        std::cerr << exception.what() << std::endl;
    }
    if ( initialized )
    {
        AeonGames::FinalizeGlobalEnvironment();
    }
    return result;
}