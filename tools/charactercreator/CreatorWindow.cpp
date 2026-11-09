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
#include "CreatorWindow.h"
#include "PreviewWindow.h"
#include <QFileSystemWatcher>
#include <QRegularExpression>
#include "aeongames/Renderer.hpp"
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <iostream>
#include <map>
#include <stdexcept>

namespace AeonGames
{
    namespace
    {
        constexpr std::array<std::pair<const char*, const char*>, 38> kSlotNames
        {
            {
                {"HEAD", "Head"}, {"HAIR", "Hair"}, {"EBRL", "Left Eyebrow"}, {"EBRR", "Right Eyebrow"},
                {"EYEL", "Left Eye"}, {"EYER", "Right Eye"}, {"EARL", "Left Ear"}, {"EARR", "Right Ear"},
                {"FCHR", "Facial Hair"}, {"TORS", "Torso"}, {"AUPL", "Left Upper Arm"}, {"AUPR", "Right Upper Arm"},
                {"ALWL", "Left Forearm"}, {"ALWR", "Right Forearm"}, {"HNDL", "Left Hand"}, {"HNDR", "Right Hand"},
                {"HIPS", "Hips"}, {"LEGL", "Left Leg"}, {"LEGR", "Right Leg"}, {"FOTL", "Left Foot"},
                {"FOTR", "Right Foot"}, {"AHED", "Head Accessory"}, {"AFAC", "Face Accessory"},
                {"ABAC", "Back Accessory"}, {"AHPF", "Front Hip Accessory"}, {"AHPB", "Back Hip Accessory"},
                {"AHPL", "Left Hip Accessory"}, {"AHPR", "Right Hip Accessory"}, {"ASHL", "Left Shoulder"},
                {"ASHR", "Right Shoulder"}, {"AEBL", "Left Elbow"}, {"AEBR", "Right Elbow"},
                {"AKNL", "Left Knee"}, {"AKNR", "Right Knee"}, {"NOSE", "Nose"}, {"TETH", "Teeth"},
                {"TONG", "Tongue"}, {"WRAP", "Body Wrap"}
            }};

        class CharacterCommand final : public QUndoCommand
        {
        public:
            CharacterCommand ( const SideKick::Character& aBefore, const SideKick::Character& aAfter,
                               const QString& aLabel, std::function<void ( const SideKick::Character& ) > aApply ) :
                QUndoCommand{aLabel}, mBefore{aBefore}, mAfter{aAfter}, mApply{std::move ( aApply ) } {}
            void undo() override
            {
                mApply ( mBefore );
            }
            void redo() override
            {
                mApply ( mAfter );
            }
        private:
            SideKick::Character mBefore;
            SideKick::Character mAfter;
            std::function<void ( const SideKick::Character& ) > mApply;
        };

        QString DefaultDirectory()
        {
            return QStandardPaths::writableLocation ( QStandardPaths::DocumentsLocation );
        }

        bool Under ( const std::filesystem::path& aPath, const std::filesystem::path& aRoot )
        {
            const auto path = std::filesystem::weakly_canonical ( aPath );
            const auto root = std::filesystem::weakly_canonical ( aRoot );
            return std::mismatch ( root.begin(), root.end(), path.begin(), path.end() ).first == root.end();
        }

        void CheckOutput ( const QString& aFilename )
        {
            const std::filesystem::path path{aFilename.toStdString() };
            if ( Under ( path, AEON_SOURCE_DIR ) && !Under ( path, std::filesystem::path{AEON_SOURCE_DIR} / "synty" ) &&
                 !Under ( path, AEON_BINARY_DIR ) )
            {
                throw std::runtime_error ( "Licensed character output must be outside the public repository or under an ignored asset/build directory." );
            }
        }

        QIcon ColorIcon ( uint32_t aColor )
        {
            QPixmap swatch{18, 18};
            swatch.fill ( QColor{static_cast<int> ( ( aColor >> 16 ) & 255 ),
                                 static_cast<int> ( ( aColor >> 8 ) & 255 ), static_cast<int> ( aColor & 255 ) } );
            return QIcon{swatch};
        }
    }

    CreatorWindow::CreatorWindow ( const std::string& aRenderer )
    {
        mSourceOwner = NewSource();
        mSource = mSourceOwner.Get<SideKick>();
        mPreview = new PreviewWindow{aRenderer};
        mPreview->SetErrorHandler ( [this] ( const QString & aError )
        {
            ReportError ( aError );
        } );
        BuildInterface();
        setWindowTitle ( "Character Creator[*]" );
        resize ( 1440, 900 );
        setMinimumSize ( 800, 600 );
        RefreshChoices();
        RefreshCharacter();
    }

    CreatorWindow::~CreatorWindow()
    {
        delete mViewportContainer;
        mViewportContainer = nullptr;
        mPreview = nullptr;
    }

    UniqueAnyPtr CreatorWindow::NewSource() const
    {
        UniqueAnyPtr source = ConstructResource ( ResourceId{"SideKick", uint32_t{0}} );
        if ( source.Get<SideKick>() == nullptr )
        {
            throw std::runtime_error ( "The SideKick plugin is unavailable. Build it with assimp, libarchive, yaml-cpp, SQLite3 and libpng." );
        }
        return source;
    }

    void CreatorWindow::BuildInterface()
    {
        mUndo = new QUndoStack{this};
        mUndo->setUndoLimit ( 100 );
        auto* file_menu = menuBar()->addMenu ( tr ( "&File" ) );
        auto* open = file_menu->addAction ( style()->standardIcon ( QStyle::SP_DialogOpenButton ), tr ( "Open Character..." ) );
        open->setShortcut ( QKeySequence::Open );
        connect ( open, &QAction::triggered, this, [this]
        {
            if ( !ConfirmDiscard() )
        {
            return;
        }
        const QString filename = QFileDialog::getOpenFileName ( this, tr ( "Open Character" ), DefaultDirectory(), tr ( "Character Recipes (*.json)" ) );
        if ( !filename.isEmpty() )
        {
            Guard ( [this, filename] { LoadRecipe ( filename ); } );
            }
        } );
        auto* import = file_menu->addAction ( style()->standardIcon ( QStyle::SP_DirOpenIcon ), tr ( "Import Unity Packages..." ) );
        connect ( import, &QAction::triggered, this, [this]
        {
            if ( !ConfirmDiscard() )
        {
            return;
        }
        const QStringList filenames = QFileDialog::getOpenFileNames ( this, tr ( "Import SIDEKICK Packages" ),
            DefaultDirectory(), tr ( "Unity Packages (*.unitypackage)" ) );
        if ( !filenames.empty() )
        {
            Guard ( [this, filenames] { ImportPackages ( filenames ); } );
            }
        } );
        auto* database = file_menu->addAction ( tr ( "Open Character Database..." ) );
        connect ( database, &QAction::triggered, this, [this]
        {
            if ( !ConfirmDiscard() )
        {
            return;
        }
        const QString filename = QFileDialog::getOpenFileName ( this, tr ( "Open Library or SIDEKICK Metadata" ), DefaultDirectory(), tr ( "SQLite Databases (*.db)" ) );
        if ( !filename.isEmpty() )
        {
            Guard ( [this, filename] { OpenDatabase ( filename ); } );
            }
        } );
        file_menu->addSeparator();
        mSaveAction = file_menu->addAction ( style()->standardIcon ( QStyle::SP_DialogSaveButton ), tr ( "Save" ) );
        mSaveAction->setShortcut ( QKeySequence::Save );
        connect ( mSaveAction, &QAction::triggered, this, &CreatorWindow::Save );
        auto* save_as = file_menu->addAction ( tr ( "Save As..." ) );
        save_as->setShortcut ( QKeySequence::SaveAs );
        connect ( save_as, &QAction::triggered, this, &CreatorWindow::SaveAs );
        mExportAction = file_menu->addAction ( style()->standardIcon ( QStyle::SP_DialogApplyButton ), tr ( "Export Native Assets..." ) );
        connect ( mExportAction, &QAction::triggered, this, [this]
        {
            const QString directory = QFileDialog::getExistingDirectory ( this, tr ( "Export Native Assets" ), DefaultDirectory() );
            if ( !directory.isEmpty() )
            {
                Guard ( [this, directory] { ExportCharacter ( directory ); } );
            }
        } );
        file_menu->addSeparator();
        auto* quit = file_menu->addAction ( tr ( "Quit" ) );
        quit->setShortcut ( QKeySequence::Quit );
        connect ( quit, &QAction::triggered, this, &QWidget::close );

        auto* edit_menu = menuBar()->addMenu ( tr ( "&Edit" ) );
        auto* undo = mUndo->createUndoAction ( this, tr ( "Undo" ) );
        undo->setObjectName ( "undoAction" );
        undo->setIcon ( style()->standardIcon ( QStyle::SP_ArrowBack ) );
        undo->setShortcut ( QKeySequence::Undo );
        auto* redo = mUndo->createRedoAction ( this, tr ( "Redo" ) );
        redo->setObjectName ( "redoAction" );
        redo->setIcon ( style()->standardIcon ( QStyle::SP_ArrowForward ) );
        redo->setShortcut ( QKeySequence::Redo );
        edit_menu->addActions ( {undo, redo} );

        auto* toolbar = addToolBar ( tr ( "Character" ) );
        toolbar->setMovable ( false );
        toolbar->setToolButtonStyle ( Qt::ToolButtonIconOnly );
        toolbar->addActions ( {open, import, mSaveAction, mExportAction} );
        toolbar->addSeparator();
        toolbar->addActions ( {undo, redo} );
        toolbar->addSeparator();
        auto* frame = toolbar->addAction ( style()->standardIcon ( QStyle::SP_TitleBarMaxButton ), tr ( "Frame Character" ) );
        frame->setObjectName ( "frameAction" );
        connect ( frame, &QAction::triggered, this, [this] { mPreview->FrameCharacter(); } );
        auto* reset = toolbar->addAction ( style()->standardIcon ( QStyle::SP_BrowserReload ), tr ( "Reset Camera" ) );
        connect ( reset, &QAction::triggered, this, [this] { mPreview->ResetCamera(); } );

        auto* renderer_menu = menuBar()->addMenu ( tr ( "&Renderer" ) );
        auto* renderer_group = new QActionGroup{this};
        for ( const auto& name : GetRendererConstructorNames() )
        {
            auto* action = renderer_menu->addAction ( QString::fromStdString ( name ) );
            action->setCheckable ( true );
            action->setChecked ( name == mPreview->GetRendererName() );
            renderer_group->addAction ( action );
            connect ( action, &QAction::triggered, this, [this, name] { Guard ( [this, name] { mPreview->SetRenderer ( name ); } ); } );
        }

        auto* splitter = new QSplitter{Qt::Horizontal, this};
        splitter->setChildrenCollapsible ( false );
        auto* assembly_panel = new QWidget{splitter};
        assembly_panel->setMinimumWidth ( 230 );
        auto* assembly_layout = new QVBoxLayout{assembly_panel};
        auto* form = new QFormLayout;
        mName = new QLineEdit;
        mName->setObjectName ( "characterName" );
        form->addRow ( tr ( "Name" ), mName );
        mPresets = new QComboBox;
        mPresets->setObjectName ( "outfitSelector" );
        mPresets->setSizeAdjustPolicy ( QComboBox::AdjustToMinimumContentsLengthWithIcon );
        mPresets->setMinimumContentsLength ( 12 );
        form->addRow ( tr ( "Outfit" ), mPresets );
        assembly_layout->addLayout ( form );
        mSlots = new QTreeWidget;
        mSlots->setObjectName ( "partSlotList" );
        mSlots->setHeaderLabels ( {tr ( "Slot" ), tr ( "Part" ) } );
        mSlots->setRootIsDecorated ( false );
        mSlots->setTextElideMode ( Qt::ElideMiddle );
        mSlots->header()->setSectionResizeMode ( 0, QHeaderView::ResizeToContents );
        mSlots->header()->setStretchLastSection ( true );
        for ( const auto& slot : kSlotNames )
        {
            auto* item = new QTreeWidgetItem{mSlots, {tr ( slot.second ), tr ( "None" ) }};
            item->setData ( 0, Qt::UserRole, QString::fromLatin1 ( slot.first ) );
        }
        mSlots->setCurrentItem ( mSlots->topLevelItem ( 0 ) );
        assembly_layout->addWidget ( mSlots, 3 );
        mPartFilter = new QLineEdit;
        mPartFilter->setObjectName ( "partFilter" );
        mPartFilter->setPlaceholderText ( tr ( "Search Parts" ) );
        mPartFilter->setClearButtonEnabled ( true );
        assembly_layout->addWidget ( mPartFilter );
        mParts = new QListWidget;
        mParts->setObjectName ( "partList" );
        mParts->setTextElideMode ( Qt::ElideMiddle );
        mParts->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
        assembly_layout->addWidget ( mParts, 2 );

        mViewportContainer = QWidget::createWindowContainer ( mPreview, splitter );
        mViewportContainer->setObjectName ( "engineViewport" );
        mViewportContainer->setMinimumWidth ( 260 );
        mViewportContainer->setFocusPolicy ( Qt::StrongFocus );

        auto* color_panel = new QWidget{splitter};
        color_panel->setMinimumWidth ( 220 );
        auto* color_layout = new QVBoxLayout{color_panel};
        auto* palette_form = new QFormLayout;
        mPalettes = new QComboBox;
        mPalettes->setObjectName ( "paletteSelector" );
        mPalettes->setSizeAdjustPolicy ( QComboBox::AdjustToMinimumContentsLengthWithIcon );
        mPalettes->setMinimumContentsLength ( 12 );
        palette_form->addRow ( tr ( "Palette" ), mPalettes );
        color_layout->addLayout ( palette_form );
        mColorFilter = new QLineEdit;
        mColorFilter->setPlaceholderText ( tr ( "Search Colors" ) );
        mColorFilter->setClearButtonEnabled ( true );
        color_layout->addWidget ( mColorFilter );
        mColors = new QTreeWidget;
        mColors->setObjectName ( "colorList" );
        mColors->setHeaderLabels ( {tr ( "Color" ), tr ( "RGB" ) } );
        mColors->setRootIsDecorated ( false );
        mColors->setTextElideMode ( Qt::ElideRight );
        mColors->header()->setSectionResizeMode ( 0, QHeaderView::Stretch );
        mColors->header()->setSectionResizeMode ( 1, QHeaderView::ResizeToContents );
        color_layout->addWidget ( mColors, 1 );
        auto* color_button = new QToolButton;
        color_button->setIcon ( ColorIcon ( 0xb0b0b0 ) );
        color_button->setFixedSize ( 28, 28 );
        color_button->setToolTip ( tr ( "Edit Selected Color" ) );
        connect ( color_button, &QToolButton::clicked, this, &CreatorWindow::PickColor );
        connect ( mColors, &QTreeWidget::currentItemChanged, this, [this, color_button] ( QTreeWidgetItem * aItem )
        {
            if ( aItem )
            {
                color_button->setIcon ( ColorIcon ( mCharacter.mPalette.mColors.at ( aItem->data ( 0, Qt::UserRole ).toUInt() ).mValue ) );
            }
        } );
        color_layout->addWidget ( color_button, 0, Qt::AlignRight );
        auto* animation_form = new QFormLayout;
        mAnimations = new QComboBox;
        mAnimations->setObjectName ( "animationSelector" );
        animation_form->addRow ( tr ( "Animation" ), mAnimations );
        auto* playback = new QWidget;
        auto* playback_layout = new QHBoxLayout{playback};
        playback_layout->setContentsMargins ( 0, 0, 0, 0 );
        auto* play = new QToolButton;
        play->setObjectName ( "playButton" );
        play->setCheckable ( true );
        play->setChecked ( true );
        play->setIcon ( style()->standardIcon ( QStyle::SP_MediaPause ) );
        play->setToolTip ( tr ( "Pause Animation" ) );
        auto* speed = new QDoubleSpinBox;
        speed->setObjectName ( "animationSpeed" );
        speed->setRange ( 0.1, 4 );
        speed->setSingleStep ( 0.25 );
        speed->setValue ( 1 );
        speed->setSuffix ( "x" );
        playback_layout->addWidget ( play );
        playback_layout->addWidget ( speed, 1 );
        animation_form->addRow ( tr ( "Playback" ), playback );
        color_layout->addLayout ( animation_form );
        connect ( play, &QToolButton::toggled, this, [this, play] ( bool aPlaying )
        {
            mPreview->SetPlaying ( aPlaying );
            play->setIcon ( style()->standardIcon ( aPlaying ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay ) );
            play->setToolTip ( aPlaying ? tr ( "Pause Animation" ) : tr ( "Play Animation" ) );
        } );
        connect ( speed, &QDoubleSpinBox::valueChanged, this, [this] ( double aSpeed )
        {
            mPreview->SetSpeed ( aSpeed );
        } );
        connect ( mAnimations, &QComboBox::currentIndexChanged, this, [this] ( int )
        {
            if ( !mRefreshing )
            {
                mPreview->SetAnimation ( mAnimations->currentData().toString().toStdString() );
            }
        } );
        splitter->setStretchFactor ( 0, 0 );
        splitter->setStretchFactor ( 1, 1 );
        splitter->setStretchFactor ( 2, 0 );
        splitter->setSizes ( {320, 820, 280} );
        mWarnings = new QLabel;
        mWarnings->setPixmap ( style()->standardIcon ( QStyle::SP_MessageBoxWarning ).pixmap ( 18, 18 ) );
        statusBar()->addPermanentWidget ( mWarnings );
        setCentralWidget ( splitter );

        connect ( mName, &QLineEdit::editingFinished, this, [this]
        {
            if ( mRefreshing || mName->text().toStdString() == mCharacter.mName )
            {
                return;
            }
            auto character = mCharacter;
            character.mName = mName->text().trimmed().toStdString();
            CommitCharacter ( character, tr ( "Rename Character" ) );
        } );
        connect ( mPresets, &QComboBox::currentIndexChanged, this, [this] ( int aIndex )
        {
            if ( mRefreshing || aIndex <= 0 )
            {
                return;
            }
            const int preset_index = mPresets->itemData ( aIndex ).toInt();
            const auto& preset = mSource->GetPresets().at ( preset_index );
            CommitCharacter ( {preset.mName, preset.mParts, preset.mPalette}, tr ( "Change Outfit" ) );
            mPreview->FrameCharacter();
        } );
        connect ( mPalettes, &QComboBox::currentIndexChanged, this, [this] ( int aIndex )
        {
            if ( mRefreshing || aIndex < 0 )
            {
                return;
            }
            const int palette_index = mPalettes->itemData ( aIndex ).toInt();
            if ( palette_index < 0 )
            {
                return;
            }
            auto character = mCharacter;
            character.mPalette.Apply ( mSource->GetPalettes().at ( palette_index ) );
            CommitCharacter ( character, tr ( "Change Palette" ) );
        } );
        connect ( mSlots, &QTreeWidget::currentItemChanged, this, [this] { RefreshParts(); } );
        connect ( mPartFilter, &QLineEdit::textChanged, this, [this] { RefreshParts(); } );
        connect ( mPresets, &QComboBox::currentTextChanged, mPresets, &QWidget::setToolTip );
        connect ( mPalettes, &QComboBox::currentTextChanged, mPalettes, &QWidget::setToolTip );
        connect ( mColorFilter, &QLineEdit::textChanged, this, [this] { RefreshColors(); } );
        connect ( mParts, &QListWidget::itemClicked, this, [this] { PickPart(); } );
        connect ( mParts, &QListWidget::itemActivated, this, [this] { PickPart(); } );
        connect ( mColors, &QTreeWidget::itemDoubleClicked, this, [this] { PickColor(); } );
        connect ( mUndo, &QUndoStack::cleanChanged, this, [this] ( bool aClean )
        {
            setWindowModified ( !aClean );
        } );
    }

    void CreatorWindow::ReplaceSource ( UniqueAnyPtr aSource, const SideKick::Character* aCharacter )
    {
        mPreview->SetModel ( {} );
        mSourceOwner = std::move ( aSource );
        mSource = mSourceOwner.Get<SideKick>();
        mUndo->clear();
        mFilename.clear();
        mCharacter = {};
        const auto& palettes = mSource->GetPalettes();
        if ( !palettes.empty() )
        {
            mCharacter.mPalette = palettes.front();
        }
        const auto preset = std::find_if ( mSource->GetPresets().begin(), mSource->GetPresets().end(), [] ( const SideKick::Preset & aPreset )
        {
            return aPreset.mMissingParts == 0 && aPreset.mFullBody;
        } );
        if ( preset != mSource->GetPresets().end() )
        {
            mCharacter = {preset->mName, preset->mParts, preset->mPalette};
        }
        if ( aCharacter )
        {
            mCharacter = *aCharacter;
        }
        RefreshChoices();
        ApplyCharacter ( mCharacter );
        mUndo->setClean();
    }

    void CreatorWindow::OpenDatabase ( const QString& aFilename )
    {
        auto owner = NewSource();
        SideKick* source = owner.Get<SideKick>();
        source->OpenDatabase ( aFilename.toStdString() );
        if ( source->GetParts().empty() )
        {
            for ( const auto& package : mSource->GetPackages() )
            {
                source->ImportPackage ( package );
            }
        }
        ReplaceSource ( std::move ( owner ) );
    }

    void CreatorWindow::ImportPackages ( const QStringList& aFilenames )
    {
        auto owner = NewSource();
        SideKick* source = owner.Get<SideKick>();
        if ( !mSource->GetDatabase().empty() )
        {
            source->OpenDatabase ( mSource->GetDatabase() );
        }
        for ( const auto& package : mSource->GetPackages() )
        {
            source->ImportPackage ( package );
        }
        for ( const auto& filename : aFilenames )
        {
            source->ImportPackage ( filename.toStdString() );
        }
        ReplaceSource ( std::move ( owner ) );
    }

    void CreatorWindow::RefreshChoices()
    {
        QScopedValueRollback<bool> refreshing{mRefreshing, true};
        mPresets->clear();
        mPresets->addItem ( tr ( "Custom" ), -1 );
        const auto& presets = mSource->GetPresets();
        for ( size_t index = 0; index < presets.size(); ++index )
        {
            if ( presets[index].mMissingParts == 0 && presets[index].mFullBody )
            {
                mPresets->addItem ( QString::fromStdString ( presets[index].mName ), static_cast<int> ( index ) );
            }
        }
        mPalettes->clear();
        const auto& palettes = mSource->GetPalettes();
        for ( size_t index = 0; index < palettes.size(); ++index )
        {
            mPalettes->addItem ( QString::fromStdString ( palettes[index].mName ), static_cast<int> ( index ) );
        }
        mAnimations->clear();
        mAnimations->addItem ( tr ( "Bind Pose" ), QString{} );
        for ( const auto& name : mSource->GetAnimations() )
        {
            mAnimations->addItem ( QString::fromStdString ( name ), QString::fromStdString ( name ) );
        }
        if ( mAnimations->count() > 1 )
        {
            mAnimations->setCurrentIndex ( 1 );
        }
        const bool animated = mAnimations->count() > 1;
        mAnimations->setEnabled ( animated );
        findChild<QToolButton*> ( "playButton" )->setEnabled ( animated );
        findChild<QDoubleSpinBox*> ( "animationSpeed" )->setEnabled ( animated );
        mPreview->SetAnimation ( mAnimations->currentData().toString().toStdString() );
        QStringList warnings;
        for ( const auto& warning : mSource->GetWarnings() )
        {
            warnings.push_back ( QString::fromStdString ( warning ) );
        }
        mWarnings->setToolTip ( warnings.join ( '\n' ) );
        mWarnings->setVisible ( !warnings.empty() );
    }

    void CreatorWindow::RefreshCharacter()
    {
        QScopedValueRollback<bool> refreshing{mRefreshing, true};
        mName->setText ( QString::fromStdString ( mCharacter.mName ) );
        std::map<std::string, std::string> selected;
        for ( const auto& name : mCharacter.mParts )
        {
            const auto part = std::find_if ( mSource->GetParts().begin(), mSource->GetParts().end(), [&name] ( const SideKick::Part & aPart )
            {
                return aPart.mName == name;
            } );
            if ( part != mSource->GetParts().end() )
            {
                selected[part->mSlot] = name;
            }
        }
        for ( int index = 0; index < mSlots->topLevelItemCount(); ++index )
        {
            auto* item = mSlots->topLevelItem ( index );
            const auto part = selected.find ( item->data ( 0, Qt::UserRole ).toString().toStdString() );
            const QString name = part == selected.end() ? tr ( "None" ) : QString::fromStdString ( part->second );
            item->setText ( 1, name );
            item->setToolTip ( 1, name );
        }
        int palette_index = mPalettes->findText ( QString::fromStdString ( mCharacter.mPalette.mName ) );
        if ( palette_index < 0 && !mCharacter.mPalette.mName.empty() )
        {
            mPalettes->addItem ( QString::fromStdString ( mCharacter.mPalette.mName ), -1 );
            palette_index = mPalettes->count() - 1;
        }
        mPalettes->setCurrentIndex ( palette_index );
        mPresets->setCurrentIndex ( 0 );
        for ( int index = 1; index < mPresets->count(); ++index )
        {
            auto expected = mSource->GetPresets() [mPresets->itemData ( index ).toInt()].mParts;
            auto actual = mCharacter.mParts;
            std::sort ( expected.begin(), expected.end() );
            std::sort ( actual.begin(), actual.end() );
            if ( actual == expected )
            {
                mPresets->setCurrentIndex ( index );
                break;
            }
        }
        mSaveAction->setEnabled ( !mCharacter.mParts.empty() );
        mExportAction->setEnabled ( !mCharacter.mParts.empty() );
        RefreshParts();
        RefreshColors();
        statusBar()->showMessage ( tr ( "%1 parts available | %2 selected | %3 palettes | %4" )
                                   .arg ( mSource->GetParts().size() ).arg ( mCharacter.mParts.size() )
                                   .arg ( mSource->GetPalettes().size() ).arg ( QString::fromStdString ( mPreview->GetRendererName() ) ) );
    }

    void CreatorWindow::RefreshParts()
    {
        QScopedValueRollback<bool> refreshing{mRefreshing, true};
        mParts->clear();
        if ( !mSlots->currentItem() )
        {
            return;
        }
        const std::string slot = mSlots->currentItem()->data ( 0, Qt::UserRole ).toString().toStdString();
        auto* none = new QListWidgetItem{tr ( "None" ), mParts};
        none->setData ( Qt::UserRole, QString{} );
        mParts->setCurrentItem ( none );
        for ( const auto& part : mSource->GetParts() )
        {
            const QString name = QString::fromStdString ( part.mName );
            if ( part.mSlot != slot || !name.contains ( mPartFilter->text(), Qt::CaseInsensitive ) )
            {
                continue;
            }
            auto* item = new QListWidgetItem{name, mParts};
            item->setData ( Qt::UserRole, name );
            item->setToolTip ( name + "\n" + QString::fromStdString ( part.mSource ) );
            if ( std::find ( mCharacter.mParts.begin(), mCharacter.mParts.end(), part.mName ) != mCharacter.mParts.end() )
            {
                mParts->setCurrentItem ( item );
            }
        }
    }

    void CreatorWindow::RefreshColors()
    {
        mColors->clear();
        for ( size_t index = 0; index < mCharacter.mPalette.mColors.size(); ++index )
        {
            const auto& color = mCharacter.mPalette.mColors[index];
            const QString name = QString::fromStdString ( color.mName );
            if ( !name.contains ( mColorFilter->text(), Qt::CaseInsensitive ) )
            {
                continue;
            }
            auto* item = new QTreeWidgetItem{mColors, {name, QString ( "#%1" ).arg ( color.mValue, 6, 16, QLatin1Char{'0'} ).toUpper() }};
            item->setIcon ( 0, ColorIcon ( color.mValue ) );
            item->setToolTip ( 0, name );
            item->setData ( 0, Qt::UserRole, static_cast<int> ( index ) );
        }
        if ( mColors->topLevelItemCount() > 0 )
        {
            mColors->setCurrentItem ( mColors->topLevelItem ( 0 ) );
        }
    }

    void CreatorWindow::ApplyCharacter ( const SideKick::Character& aCharacter )
    {
        const ResourceId model = aCharacter.mParts.empty() ? ResourceId{} :
                                 mSource->Compose ( aCharacter );
        mPreview->SetModel ( model );
        mCharacter = aCharacter;
        RefreshCharacter();
    }

    void CreatorWindow::CommitCharacter ( const SideKick::Character& aCharacter, const QString& aLabel )
    {
        if ( aCharacter == mCharacter )
        {
            return;
        }
        Guard ( [this, aCharacter, aLabel]
        {
            if ( !aCharacter.mParts.empty() )
        {
            mSource->Compose ( aCharacter );
            }
            mUndo->push ( new CharacterCommand{
                mCharacter, aCharacter, aLabel,
                [this] ( const SideKick::Character & aValue )
                {
                    ApplyCharacter ( aValue );
                }} );
        } );
    }

    void CreatorWindow::PickPart()
    {
        if ( mRefreshing || !mSlots->currentItem() || !mParts->currentItem() )
        {
            return;
        }
        const std::string slot = mSlots->currentItem()->data ( 0, Qt::UserRole ).toString().toStdString();
        const std::string name = mParts->currentItem()->data ( Qt::UserRole ).toString().toStdString();
        auto character = mCharacter;
        character.mParts.erase ( std::remove_if ( character.mParts.begin(), character.mParts.end(), [this, &slot] ( const std::string & aName )
        {
            const auto part = std::find_if ( mSource->GetParts().begin(), mSource->GetParts().end(), [&aName] ( const SideKick::Part & aPart )
            {
                return aPart.mName == aName;
            } );
            return part != mSource->GetParts().end() && part->mSlot == slot;
        } ), character.mParts.end() );
        if ( !name.empty() )
        {
            character.mParts.push_back ( name );
        }
        CommitCharacter ( character, tr ( "Change Part" ) );
    }

    void CreatorWindow::PickColor()
    {
        if ( !mColors->currentItem() )
        {
            return;
        }
        const size_t index = mColors->currentItem()->data ( 0, Qt::UserRole ).toUInt();
        const auto& value = mCharacter.mPalette.mColors.at ( index );
        const QColor initial{static_cast<int> ( ( value.mValue >> 16 ) & 255 ), static_cast<int> ( ( value.mValue >> 8 ) & 255 ), static_cast<int> ( value.mValue & 255 ) };
        const QColor color = QColorDialog::getColor ( initial, this, QString::fromStdString ( value.mName ) );
        if ( !color.isValid() || color == initial )
        {
            return;
        }
        auto character = mCharacter;
        character.mPalette.mName = "Custom";
        character.mPalette.mColors[index].mValue = static_cast<uint32_t> ( color.rgb() ) & 0xffffff;
        CommitCharacter ( character, tr ( "Edit Color" ) );
    }

    void CreatorWindow::SelectPreset ( const QString& aName )
    {
        const int index = mPresets->findText ( aName );
        if ( index <= 0 )
        {
            throw std::runtime_error ( "Complete outfit is unavailable: " + aName.toStdString() );
        }
        mPresets->setCurrentIndex ( index );
    }

    void CreatorWindow::SaveRecipe ( const QString& aFilename )
    {
        if ( mCharacter.mParts.empty() )
        {
            throw std::runtime_error ( "There is no character to save." );
        }
        mName->clearFocus();
        CheckOutput ( aFilename );
        const QDir directory = QFileInfo ( aFilename ).absoluteDir();
        QJsonObject object{{"format", "aeon-character"}, {"version", 1}, {"name", QString::fromStdString ( mCharacter.mName ) }};
        object["database"] = mSource->GetDatabase().empty() ? QString{} :
                             directory.relativeFilePath ( QString::fromStdString ( mSource->GetDatabase().string() ) );
        QJsonArray packages;
        for ( const auto& package : mSource->GetPackages() )
        {
            packages.append ( directory.relativeFilePath ( QString::fromStdString ( package.string() ) ) );
        }
        object["packages"] = packages;
        QJsonArray parts;
        for ( const auto& name : mCharacter.mParts )
        {
            parts.append ( QString::fromStdString ( name ) );
        }
        object["parts"] = parts;
        QJsonArray colors;
        for ( const auto& color : mCharacter.mPalette.mColors )
        {
            colors.append ( QJsonObject{{"id", QString::number ( color.mId ) }, {"name", QString::fromStdString ( color.mName ) },
                {"u", static_cast<int> ( color.mU ) }, {"v", static_cast<int> ( color.mV ) },
                {"rgb", QString::number ( color.mValue, 16 ).rightJustified ( 6, '0' ) }} );
        }
        object["palette"] = QJsonObject{{"name", QString::fromStdString ( mCharacter.mPalette.mName ) }, {"colors", colors}};
        object["animation"] = mAnimations->currentData().toString();
        QSaveFile file{aFilename};
        const QByteArray bytes = QJsonDocument{object}.toJson();
        if ( !file.open ( QIODevice::WriteOnly ) || file.write ( bytes ) != bytes.size() || !file.commit() )
        {
            throw std::runtime_error ( "Unable to save character recipe: " + file.errorString().toStdString() );
        }
        mFilename = aFilename;
        mUndo->setClean();
        setWindowFilePath ( aFilename );
    }

    void CreatorWindow::LoadRecipe ( const QString& aFilename )
    {
        QFile file{aFilename};
        if ( !file.open ( QIODevice::ReadOnly ) || file.size() > 4 * 1024 * 1024 )
        {
            throw std::runtime_error ( "Unable to read character recipe." );
        }
        QJsonParseError error;
        const QJsonObject object = QJsonDocument::fromJson ( file.readAll(), &error ).object();
        if ( error.error != QJsonParseError::NoError || object["format"] != "aeon-character" || object["version"].toInt() != 1 )
        {
            throw std::runtime_error ( "Unsupported or malformed character recipe." );
        }
        const QDir directory = QFileInfo ( aFilename ).absoluteDir();
        auto owner = NewSource();
        SideKick* source = owner.Get<SideKick>();
        if ( !object["database"].toString().isEmpty() )
        {
            source->OpenDatabase ( directory.absoluteFilePath ( object["database"].toString() ).toStdString() );
        }
        if ( object["packages"].toArray().size() > 32 || object["parts"].toArray().size() > 256 ||
             object["palette"].toObject() ["colors"].toArray().size() > 256 )
        {
            throw std::runtime_error ( "Character recipe exceeds the supported limits." );
        }
        for ( const auto& package : object["packages"].toArray() )
        {
            source->ImportPackage ( directory.absoluteFilePath ( package.toString() ).toStdString() );
        }
        SideKick::Character character;
        character.mName = object["name"].toString().toStdString();
        for ( const auto& part : object["parts"].toArray() )
        {
            character.mParts.push_back ( part.toString().toStdString() );
        }
        const QJsonObject palette = object["palette"].toObject();
        character.mPalette.mName = palette["name"].toString().toStdString();
        for ( const auto& entry : palette["colors"].toArray() )
        {
            const QJsonObject color = entry.toObject();
            bool valid{};
            const QString rgb = color["rgb"].toString();
            const uint32_t value = rgb.toUInt ( &valid, 16 );
            if ( !valid || rgb.size() != 6 || color["u"].toInt ( -1 ) < 0 || color["u"].toInt() >= 16 ||
                 color["v"].toInt ( -1 ) < 0 || color["v"].toInt() >= 16 )
            {
                throw std::runtime_error ( "Invalid colour in character recipe." );
            }
            character.mPalette.mColors.push_back ( {color["id"].toString().toLongLong(), color["name"].toString().toStdString(),
                                                    static_cast<uint32_t> ( color["u"].toInt() ), static_cast<uint32_t> ( color["v"].toInt() ), value} );
        }
        source->Compose ( character );
        ReplaceSource ( std::move ( owner ), &character );
        const int animation = mAnimations->findData ( object["animation"].toString() );
        if ( animation >= 0 )
        {
            mAnimations->setCurrentIndex ( animation );
        }
        mFilename = aFilename;
        setWindowFilePath ( aFilename );
        mUndo->setClean();
    }

    void CreatorWindow::ExportCharacter ( const QString& aDirectory )
    {
        CheckOutput ( aDirectory );
        mSource->Export ( mCharacter, aDirectory.toStdString() );
        statusBar()->showMessage ( tr ( "Exported %1" ).arg ( aDirectory ), 8000 );
    }

    void CreatorWindow::Capture ( const QString& aPreviewFile, const QString& aWindowFile, std::function<void() > aFinished )
    {
        mPreview->Capture ( [this, aPreviewFile, aWindowFile, aFinished] ( const QImage & aImage )
        {
            Guard ( [this, &aImage, aPreviewFile, aWindowFile, aFinished]
            {
                if ( !aPreviewFile.isEmpty() )
            {
                QDir{}.mkpath ( QFileInfo ( aPreviewFile ).absolutePath() );
                    if ( !aImage.save ( aPreviewFile ) )
                    {
                        throw std::runtime_error ( "Unable to save preview capture." );
                    }
                }
                if ( !aWindowFile.isEmpty() )
            {
                QImage window = grab().toImage();
                    QPainter painter{&window};
                    const QPoint origin = mViewportContainer->mapTo ( this, QPoint{} );
                    painter.drawImage ( QRect{origin, mViewportContainer->size() }, aImage );
                    painter.end();
                    QDir{}.mkpath ( QFileInfo ( aWindowFile ).absolutePath() );
                    if ( !window.save ( aWindowFile ) )
                    {
                        throw std::runtime_error ( "Unable to save creator capture." );
                    }
                }
                if ( aFinished )
            {
                aFinished();
                }
            } );
        }, 8 );
    }

    void CreatorWindow::WatchCaptureRequests ( const QString& aDirectory )
    {
        CheckOutput ( aDirectory );
        const QDir directory{QFileInfo ( aDirectory ).absoluteFilePath() };
        if ( !directory.exists() )
        {
            throw std::runtime_error ( "Capture request directory must already exist." );
        }
        auto* watcher = new QFileSystemWatcher{this};
        if ( !watcher->addPath ( directory.absolutePath() ) )
        {
            throw std::runtime_error ( "Unable to watch capture request directory." );
        }
        auto last_label = std::make_shared<QString>();
        connect ( watcher, &QFileSystemWatcher::directoryChanged, this, [this, directory, last_label]
        {
            Guard ( [this, directory, last_label]
            {
                QFile request{directory.filePath ( "capture-request.json" ) };
                if ( !request.open ( QIODevice::ReadOnly ) || request.size() > 4096 )
                {
                    return;
                }
                const QJsonObject command = QJsonDocument::fromJson ( request.readAll() ).object();
                const QString label = command["label"].toString();
                if ( label == *last_label || !QRegularExpression{"^[A-Za-z0-9_-]{1,64}$"}.match ( label ).hasMatch() )
                {
                    return;
                }
                *last_label = label;
                QJsonArray preset_slots;
                if ( command.contains ( "palette" ) )
                {
                    const int index = mPalettes->findText ( command["palette"].toString() );
                    if ( index < 0 )
                    {
                        throw std::runtime_error ( "Test requested an unavailable palette." );
                    }
                    const int preset_index = mPalettes->itemData ( index ).toInt();
                    if ( preset_index >= 0 && static_cast<size_t> ( preset_index ) < mSource->GetPalettes().size() )
                    {
                        for ( const auto& color : mSource->GetPalettes() [preset_index].mColors )
                        {
                            preset_slots.append ( QJsonArray{static_cast<int> ( color.mU ), static_cast<int> ( color.mV ) } );
                        }
                    }
                    mPalettes->setCurrentIndex ( index );
                }
                Capture ( directory.filePath ( label + "-preview.png" ), directory.filePath ( label + ".png" ), [this, directory, label, preset_slots]
                {
                    QJsonArray colors;
                    for ( const auto& color : mCharacter.mPalette.mColors )
                    {
                        colors.append ( QJsonObject{{"name", QString::fromStdString ( color.mName ) },
                            {"u", static_cast<int> ( color.mU ) }, {"v", static_cast<int> ( color.mV ) },
                            {"rgb", static_cast<int> ( color.mValue ) }} );
                    }
                    const QJsonObject state{{"palette", QString::fromStdString ( mCharacter.mPalette.mName ) },
                        {"colors", colors}, {"preset_slots", preset_slots}};
                    QSaveFile ready{directory.filePath ( label + "-ready.json" ) };
                    const QByteArray bytes = QJsonDocument{state}.toJson();
                    if ( !ready.open ( QIODevice::WriteOnly ) || ready.write ( bytes ) != bytes.size() || !ready.commit() )
                    {
                        throw std::runtime_error ( "Unable to write native capture result." );
                    }
                } );
            } );
        } );
        QSaveFile ready{directory.filePath ( "bridge-ready.json" ) };
        if ( !ready.open ( QIODevice::WriteOnly ) || ready.write ( "{}" ) != 2 || !ready.commit() )
        {
            throw std::runtime_error ( "Unable to initialize native capture bridge." );
        }
    }

    void CreatorWindow::RunSmokeTest ( const QString& aDirectory )
    {
        Guard ( [this, aDirectory]
        {
            CheckOutput ( aDirectory );
            const std::filesystem::path directory{aDirectory.toStdString() };
            if ( std::filesystem::exists ( directory ) && !std::filesystem::is_empty ( directory ) )
            {
                throw std::runtime_error ( "Smoke-test output requires an empty directory." );
            }
            if ( mCharacter.mParts.empty() || mPalettes->count() < 2 )
            {
                throw std::runtime_error ( "Smoke testing requires a character, two palettes, and two variants for one part slot." );
            }
            struct State
            {
                QDir mDirectory;
                SideKick::Character mEdited;
            };
            auto state = std::make_shared<State>();
            state->mDirectory = QDir{QFileInfo ( aDirectory ).absoluteFilePath() };
            const auto require = [] ( bool aCondition, const char* aMessage )
            {
                if ( !aCondition )
                {
                    throw std::runtime_error ( aMessage );
                }
            };
            const auto rendered = [require] ( const QString & aFilename )
            {
                const QImage image{aFilename};
                require ( !image.isNull(), "Smoke capture is missing." );
                QSet<QRgb> colors;
                for ( int row = 0; row < image.height(); row += 2 )
                {
                    for ( int column = 0; column < image.width(); column += 2 )
                    {
                        colors.insert ( image.pixel ( column, row ) & 0xffffff );
                    }
                }
                require ( colors.size() > 64, "Engine preview is blank or has no rendered character." );
            };
            Capture ( state->mDirectory.filePath ( "initial-preview.png" ), state->mDirectory.filePath ( "initial-ui.png" ),
                      [this, state, require, rendered]
            {
                rendered ( state->mDirectory.filePath ( "initial-preview.png" ) );
                const auto original = mCharacter;
                mPalettes->setCurrentIndex ( ( mPalettes->currentIndex() + 1 ) % mPalettes->count() );
                const auto recolored = mCharacter;
                require ( recolored.mPalette != original.mPalette, "Palette control did not change the character." );
                findChild<QAction*> ( "undoAction" )->trigger();
                require ( mCharacter == original, "Palette undo did not restore the character." );
                findChild<QAction*> ( "redoAction" )->trigger();
                require ( mCharacter == recolored, "Palette redo did not restore the edit." );
                QListWidgetItem* replacement{};
                for ( int slot = 0; slot < mSlots->topLevelItemCount() && !replacement; ++slot )
            {
                mSlots->setCurrentItem ( mSlots->topLevelItem ( slot ) );
                    RefreshParts();
                    for ( int index = 1; index < mParts->count(); ++index )
                    {
                        if ( mParts->item ( index ) != mParts->currentItem() )
                        {
                            replacement = mParts->item ( index );
                            break;
                        }
                    }
                }
                require ( replacement != nullptr, "No alternate part is available for smoke testing." );
                mParts->setCurrentItem ( replacement );
                mParts->itemActivated ( replacement );
                state->mEdited = mCharacter;
                require ( mCharacter.mParts != recolored.mParts, "Part control did not change the character." );
                findChild<QAction*> ( "undoAction" )->trigger();
                require ( mCharacter == recolored, "Part undo did not restore the character." );
                findChild<QAction*> ( "redoAction" )->trigger();
                require ( mCharacter == state->mEdited, "Part redo did not restore the edit." );
                findChild<QAction*> ( "frameAction" )->trigger();
                Capture ( state->mDirectory.filePath ( "edited-preview.png" ), state->mDirectory.filePath ( "edited-ui.png" ),
                          [this, state, require, rendered]
                {
                    rendered ( state->mDirectory.filePath ( "edited-preview.png" ) );
                    require ( QImage{state->mDirectory.filePath ( "initial-preview.png" ) } !=
                    QImage{state->mDirectory.filePath ( "edited-preview.png" ) }, "Edits did not change rendered pixels." );
                    const QString recipe = state->mDirectory.filePath ( "character.json" );
                    SaveRecipe ( recipe );
                    mPalettes->setCurrentIndex ( ( mPalettes->currentIndex() + 1 ) % mPalettes->count() );
                    LoadRecipe ( recipe );
                    require ( mCharacter == state->mEdited, "Recipe reload did not preserve the edited character." );
                    ExportCharacter ( state->mDirectory.filePath ( "native" ) );
                    require ( QFile::exists ( state->mDirectory.filePath ( "native/character.mdl" ) ), "Native export did not produce a model." );
                    Capture ( state->mDirectory.filePath ( "reloaded-preview.png" ), state->mDirectory.filePath ( "reloaded-ui.png" ),
                              [state, rendered]
                    {
                        rendered ( state->mDirectory.filePath ( "reloaded-preview.png" ) );
                        std::cout << "Creator smoke passed: palette, part, undo/redo, recipe reload, native export, rendered pixels." << std::endl;
                        QApplication::exit ( 0 );
                    } );
                } );
            } );
        } );
    }

    void CreatorWindow::SetAutomated ( bool aAutomated )
    {
        mAutomated = aAutomated;
    }
    const SideKick::Character& CreatorWindow::GetCharacter() const
    {
        return mCharacter;
    }
    const SideKick& CreatorWindow::GetSource() const
    {
        return *mSource;
    }

    void CreatorWindow::ReportError ( const QString& aError )
    {
        std::cerr << aError.toStdString() << std::endl;
        statusBar()->showMessage ( aError );
        if ( mAutomated )
        {
            QApplication::exit ( 1 );
        }
        else
        {
            QMessageBox::critical ( this, tr ( "Character Creator" ), aError );
        }
    }

    void CreatorWindow::Guard ( const std::function<void() >& aOperation )
    {
        QApplication::setOverrideCursor ( Qt::WaitCursor );
        try
        {
            aOperation();
        }
        catch ( const std::exception& exception )
        {
            QApplication::restoreOverrideCursor();
            ReportError ( QString::fromUtf8 ( exception.what() ) );
            return;
        }
        QApplication::restoreOverrideCursor();
    }

    bool CreatorWindow::ConfirmDiscard()
    {
        if ( mUndo->isClean() || mAutomated )
        {
            return true;
        }
        const auto answer = QMessageBox::question ( this, tr ( "Unsaved Character" ), tr ( "Save changes to this character?" ),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save );
        if ( answer == QMessageBox::Cancel )
        {
            return false;
        }
        if ( answer == QMessageBox::Save )
        {
            Save();
            return mUndo->isClean();
        }
        return true;
    }

    void CreatorWindow::Save()
    {
        if ( mFilename.isEmpty() )
        {
            SaveAs();
        }
        else
        {
            Guard ( [this] { SaveRecipe ( mFilename ); } );
        }
    }

    void CreatorWindow::SaveAs()
    {
        const QString filename = QFileDialog::getSaveFileName ( this, tr ( "Save Character" ), DefaultDirectory() + "/character.json", tr ( "Character Recipes (*.json)" ) );
        if ( !filename.isEmpty() )
        {
            Guard ( [this, filename] { SaveRecipe ( filename ); } );
        }
    }

    void CreatorWindow::closeEvent ( QCloseEvent* aEvent )
    {
        if ( ConfirmDiscard() )
        {
            aEvent->accept();
        }
        else
        {
            aEvent->ignore();
        }
    }
}