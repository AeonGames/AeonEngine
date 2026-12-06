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
#ifndef AEONGAMES_METALSHADERTOOL_H
#define AEONGAMES_METALSHADERTOOL_H

#include <filesystem>
#include <string>

namespace AeonGames
{
    /** @brief Compile Metal MSL and reflection for raw stages or legacy text pipelines. */
    class MetalShaderTool
    {
    public:
        int operator() ( int aArgumentCount, char** aArguments );

    private:
        void ProcessArguments ( int aArgumentCount, char** aArguments );
        std::filesystem::path mInput;
        std::filesystem::path mOutput;
        std::filesystem::path mInterfaceOutput;
        std::filesystem::path mWorkDirectory;
        std::string mStandaloneStage;
        std::string mGlslang;
        std::string mSpirvCross;
        std::string mMetalCompiler;
        std::string mSdkRoot;
    };
}
#endif