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
#ifndef AEONGAMES_NODE_VIEW_H
#define AEONGAMES_NODE_VIEW_H

#include <memory>
#include <QWidget>

namespace AeonGames
{
    class NodeView final : public QWidget
    {
        Q_OBJECT
    public:
        explicit NodeView ( QWidget* aParent = nullptr );
        ~NodeView() override;
        bool Open ( const QString& aPath );
        bool Save ( bool aSaveAs );
    protected:
        void closeEvent ( QCloseEvent* aEvent ) override;
    private:
        class Impl;
        std::unique_ptr<Impl> mImpl;
    };
}
#endif
