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
#ifndef AEONGAMES_CREATORWINDOW_H
#define AEONGAMES_CREATORWINDOW_H

#include "aeongames/SideKick.hpp"
#include <QMainWindow>
#include <functional>

class QAction;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QLabel;
class QListWidget;
class QTreeWidget;
class QUndoStack;

namespace AeonGames
{
    class PreviewWindow;

    class CreatorWindow final : public QMainWindow
    {
    public:
        explicit CreatorWindow ( const std::string& aRenderer );
        ~CreatorWindow() override;
        void OpenDatabase ( const QString& aFilename );
        void ImportPackages ( const QStringList& aFilenames );
        void LoadRecipe ( const QString& aFilename );
        void SaveRecipe ( const QString& aFilename );
        void ExportCharacter ( const QString& aDirectory );
        void SelectPreset ( const QString& aName );
        void Capture ( const QString& aPreviewFile, const QString& aWindowFile, std::function<void() > aFinished );
        void WatchCaptureRequests ( const QString& aDirectory );
        void RunSmokeTest ( const QString& aDirectory );
        void SetAutomated ( bool aAutomated );
        const SideKick::Character& GetCharacter() const;
        const SideKick& GetSource() const;

    protected:
        void closeEvent ( QCloseEvent* aEvent ) override;

    private:
        UniqueAnyPtr NewSource() const;
        void ReplaceSource ( UniqueAnyPtr aSource, const SideKick::Character* aCharacter = nullptr );
        void BuildInterface();
        void RefreshChoices();
        void RefreshCharacter();
        void RefreshParts();
        void RefreshColors();
        void ApplyCharacter ( const SideKick::Character& aCharacter );
        void CommitCharacter ( const SideKick::Character& aCharacter, const QString& aLabel );
        void PickPart();
        void PickColor();
        void ReportError ( const QString& aError );
        bool ConfirmDiscard();
        void Save();
        void SaveAs();
        void Guard ( const std::function<void() >& aOperation );

        UniqueAnyPtr mSourceOwner;
        SideKick* mSource{};
        SideKick::Character mCharacter;
        PreviewWindow* mPreview{};
        QWidget* mViewportContainer{};
        QComboBox* mPresets{};
        QComboBox* mPalettes{};
        QComboBox* mAnimations{};
        QLineEdit* mName{};
        QLineEdit* mPartFilter{};
        QLineEdit* mColorFilter{};
        QTreeWidget* mSlots{};
        QListWidget* mParts{};
        QTreeWidget* mColors{};
        QUndoStack* mUndo{};
        QLabel* mWarnings{};
        QAction* mSaveAction{};
        QAction* mExportAction{};
        QString mFilename;
        bool mRefreshing{};
        bool mAutomated{};
    };
}
#endif