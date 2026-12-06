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
#include <array>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <spawn.h>
#include <stdexcept>
#include <string_view>
#include <sys/wait.h>
#include <unordered_map>
#include <vector>
#include "aeongames/ProtoBufClasses.hpp"
#include "shader_interface.pb.h"
#include <google/protobuf/struct.pb.h>
#include <google/protobuf/util/json_util.h>
#include "MetalShaderTool.h"

extern char** environ;

namespace AeonGames
{
    namespace
    {
        struct StageDescription
        {
            const char* glslang_name;
            const char* entry_name;
            ShaderInterfaceMsg_Stage stage;
        };

        constexpr std::array<StageDescription, 3> kStages
        {
            {
                {"vert", "aeon_vertex", ShaderInterfaceMsg_Stage_STAGE_VERTEX},
                {"frag", "aeon_fragment", ShaderInterfaceMsg_Stage_STAGE_FRAGMENT},
                {"comp", "aeon_compute0", ShaderInterfaceMsg_Stage_STAGE_COMPUTE}
            }};

        std::string ReadFile ( const std::filesystem::path& aPath )
        {
            std::ifstream stream ( aPath, std::ios::binary );
            if ( !stream )
            {
                throw std::runtime_error ( "failed to open " + aPath.string() );
            }
            return std::string ( std::istreambuf_iterator<char> ( stream ), std::istreambuf_iterator<char>() );
        }

        void WriteFile ( const std::filesystem::path& aPath, std::string_view aContents )
        {
            std::ofstream stream ( aPath, std::ios::binary );
            if ( !stream )
            {
                throw std::runtime_error ( "failed to create " + aPath.string() );
            }
            stream.write ( aContents.data(), static_cast<std::streamsize> ( aContents.size() ) );
            if ( !stream )
            {
                throw std::runtime_error ( "failed to write " + aPath.string() );
            }
        }

        void Run ( const std::vector<std::string>& aArguments )
        {
            std::vector<char*> arguments;
            arguments.reserve ( aArguments.size() + 1 );
            for ( const std::string& argument : aArguments )
            {
                arguments.push_back ( const_cast<char*> ( argument.c_str() ) );
            }
            arguments.push_back ( nullptr );
            pid_t process = 0;
            const int spawn_result = posix_spawn ( &process, arguments[0], nullptr, nullptr, arguments.data(), environ );
            if ( spawn_result != 0 )
            {
                throw std::runtime_error ( "failed to launch " + aArguments[0] + ": " + std::strerror ( spawn_result ) );
            }
            int status = 0;
            if ( waitpid ( process, &status, 0 ) < 0 )
            {
                throw std::runtime_error ( "failed waiting for " + aArguments[0] + ": " + std::strerror ( errno ) );
            }
            if ( !WIFEXITED ( status ) || WEXITSTATUS ( status ) != 0 )
            {
                throw std::runtime_error ( aArguments[0] + " failed" );
            }
        }

        const google::protobuf::Value* Field ( const google::protobuf::Struct& aObject, const char* aName )
        {
            const auto it = aObject.fields().find ( aName );
            return it != aObject.fields().end() ? &it->second : nullptr;
        }

        uint32_t Number ( const google::protobuf::Struct& aObject, const char* aName, uint32_t aDefault = 0 )
        {
            const google::protobuf::Value* value = Field ( aObject, aName );
            return value != nullptr && value->kind_case() == google::protobuf::Value::kNumberValue
                   ? static_cast<uint32_t> ( value->number_value() ) : aDefault;
        }

        std::string String ( const google::protobuf::Struct& aObject, const char* aName )
        {
            const google::protobuf::Value* value = Field ( aObject, aName );
            return value != nullptr && value->kind_case() == google::protobuf::Value::kStringValue
                   ? value->string_value() : std::string{};
        }

        uint32_t ArrayCount ( const google::protobuf::Struct& aObject )
        {
            const google::protobuf::Value* array = Field ( aObject, "array" );
            if ( array == nullptr || array->kind_case() != google::protobuf::Value::kListValue ||
                 array->list_value().values().empty() )
            {
                return 1;
            }
            const google::protobuf::Value& count = array->list_value().values ( 0 );
            return count.kind_case() == google::protobuf::Value::kNumberValue
                   ? static_cast<uint32_t> ( count.number_value() ) : 1;
        }

        void AddResources ( const google::protobuf::Struct& aReflection, const char* aKey,
                            ShaderInterfaceMsg_Resource_Type aType,
                            ShaderInterfaceMsg* aInterface )
        {
            const google::protobuf::Value* resources = Field ( aReflection, aKey );
            if ( resources == nullptr || resources->kind_case() != google::protobuf::Value::kListValue )
            {
                return;
            }
            for ( const google::protobuf::Value& value : resources->list_value().values() )
            {
                if ( value.kind_case() != google::protobuf::Value::kStructValue )
                {
                    continue;
                }
                const google::protobuf::Struct& source = value.struct_value();
                auto* resource = aInterface->add_resource();
                resource->set_name ( String ( source, "name" ) );
                resource->set_set ( Number ( source, "set" ) );
                resource->set_binding ( Number ( source, "binding" ) );
                resource->set_count ( ArrayCount ( source ) );
                resource->set_type ( aType );
            }
        }

        void PopulateReflection ( const std::filesystem::path& aPath,
                                  ShaderInterfaceMsg* aInterface )
        {
            google::protobuf::Struct reflection;
            const auto status = google::protobuf::util::JsonStringToMessage ( ReadFile ( aPath ), &reflection );
            if ( !status.ok() )
            {
                throw std::runtime_error ( "failed to parse SPIRV-Cross reflection: " + status.ToString() );
            }
            const google::protobuf::Value* entry_points = Field ( reflection, "entryPoints" );
            if ( entry_points != nullptr && entry_points->kind_case() == google::protobuf::Value::kListValue &&
                 !entry_points->list_value().values().empty() )
            {
                const google::protobuf::Struct& entry = entry_points->list_value().values ( 0 ).struct_value();
                const google::protobuf::Value* workgroup = Field ( entry, "workgroup_size" );
                if ( workgroup != nullptr && workgroup->kind_case() == google::protobuf::Value::kListValue &&
                     workgroup->list_value().values_size() == 3 )
                {
                    aInterface->set_local_size_x ( static_cast<uint32_t> ( workgroup->list_value().values ( 0 ).number_value() ) );
                    aInterface->set_local_size_y ( static_cast<uint32_t> ( workgroup->list_value().values ( 1 ).number_value() ) );
                    aInterface->set_local_size_z ( static_cast<uint32_t> ( workgroup->list_value().values ( 2 ).number_value() ) );
                }
            }
            const google::protobuf::Value* outputs = Field ( reflection, "outputs" );
            if ( outputs != nullptr && outputs->kind_case() == google::protobuf::Value::kListValue )
            {
                uint32_t output_count = 0;
                for ( const google::protobuf::Value& value : outputs->list_value().values() )
                {
                    if ( value.kind_case() == google::protobuf::Value::kStructValue )
                    {
                        output_count = std::max ( output_count, Number ( value.struct_value(), "location" ) + 1 );
                    }
                }
                aInterface->set_fragment_output_count ( output_count );
            }
            AddResources ( reflection, "ubos", ShaderInterfaceMsg_Resource_Type_UNIFORM_BUFFER, aInterface );
            AddResources ( reflection, "ssbos", ShaderInterfaceMsg_Resource_Type_STORAGE_BUFFER, aInterface );
            AddResources ( reflection, "textures", ShaderInterfaceMsg_Resource_Type_COMBINED_IMAGE_SAMPLER, aInterface );
            AddResources ( reflection, "separate_images", ShaderInterfaceMsg_Resource_Type_SAMPLED_IMAGE, aInterface );
            AddResources ( reflection, "separate_samplers", ShaderInterfaceMsg_Resource_Type_SAMPLER, aInterface );
            AddResources ( reflection, "images", ShaderInterfaceMsg_Resource_Type_STORAGE_IMAGE, aInterface );
            const google::protobuf::Value* inputs = Field ( reflection, "inputs" );
            if ( inputs != nullptr && inputs->kind_case() == google::protobuf::Value::kListValue )
            {
                for ( const google::protobuf::Value& value : inputs->list_value().values() )
                {
                    if ( value.kind_case() != google::protobuf::Value::kStructValue )
                    {
                        continue;
                    }
                    const google::protobuf::Struct& source = value.struct_value();
                    const std::string type = String ( source, "type" );
                    auto* input = aInterface->add_input();
                    input->set_name ( String ( source, "name" ) );
                    input->set_location ( Number ( source, "location" ) );
                    input->set_components ( !type.empty() && std::isdigit ( static_cast<unsigned char> ( type.back() ) )
                                            ? static_cast<uint32_t> ( type.back() - '0' ) : 1u );
                    input->set_scalar_type (
                        type.starts_with ( "u" ) ? ShaderInterfaceMsg_Input_ScalarType_SCALAR_UINT :
                        type.starts_with ( "i" ) ? ShaderInterfaceMsg_Input_ScalarType_SCALAR_INT :
                        ShaderInterfaceMsg_Input_ScalarType_SCALAR_FLOAT );
                }
            }
        }

        void AssignMetalArgumentBindings ( ShaderInterfaceMsg* aInterface )
        {
            std::unordered_map<uint32_t, uint32_t> next_binding;
            for ( auto& resource : *aInterface->mutable_resource() )
            {
                uint32_t& binding = next_binding[resource.set()];
                resource.set_binding ( binding );
                const uint32_t count = std::max ( 1u, resource.count() );
                binding += resource.type() == ShaderInterfaceMsg_Resource_Type_COMBINED_IMAGE_SAMPLER
                           ? count * 2 : count;
            }
        }

    }

    void MetalShaderTool::ProcessArguments ( int aArgumentCount, char** aArguments )
    {
        for ( int i = 1; i < aArgumentCount; ++i )
        {
            const std::string_view option{aArguments[i]};
            if ( i + 1 >= aArgumentCount )
            {
                throw std::runtime_error ( "missing value for " + std::string {option} );
            }
            const std::string value{aArguments[++i]};
            if ( option == "--input" ) mInput = value;
            else if ( option == "--output" ) mOutput = value;
            else if ( option == "--interface" ) mInterfaceOutput = value;
            else if ( option == "--stage" ) mStandaloneStage = value;
            else if ( option == "--work-dir" ) mWorkDirectory = value;
            else if ( option == "--glslang" ) mGlslang = value;
            else if ( option == "--spirv-cross" ) mSpirvCross = value;
            else if ( option == "--metal-compiler" ) mMetalCompiler = value;
            else if ( option == "--sdk-root" ) mSdkRoot = value;
            else throw std::runtime_error ( "unknown option " + std::string {option} );
        }
        if ( mInput.empty() || mOutput.empty() || mWorkDirectory.empty() ||
             mGlslang.empty() || mSpirvCross.empty() || mMetalCompiler.empty() || mSdkRoot.empty() ||
             mInterfaceOutput.empty() )
        {
            throw std::runtime_error ( "required options: --stage --input --output --interface --work-dir --glslang --spirv-cross --metal-compiler --sdk-root" );
        }
        if ( mStandaloneStage != "vert" && mStandaloneStage != "frag" && mStandaloneStage != "comp" )
        {
            throw std::runtime_error ( "standalone stages require --stage vert|frag|comp and --interface <output>" );
        }
    }

    int MetalShaderTool::operator() ( int aArgumentCount, char** aArguments )
    {
        ProcessArguments ( aArgumentCount, aArguments );
        std::filesystem::create_directories ( mWorkDirectory );

        const StageDescription& stage = kStages[mStandaloneStage == "vert" ? 0 : mStandaloneStage == "frag" ? 1 : 2];
        const std::string source = ReadFile ( mInput );
        ShaderInterfaceMsg interface;
        const auto compile = [&]
        {
            const std::string suffix = stage.glslang_name;
            const std::filesystem::path source_path = mWorkDirectory / ( suffix + ".glsl" );
            const std::filesystem::path spirv_path = mWorkDirectory / ( suffix + ".spv" );
            const std::filesystem::path msl_path = mWorkDirectory / ( suffix + ".metal" );
            const std::filesystem::path air_path = mWorkDirectory / ( suffix + ".air" );
            const std::filesystem::path reflection_path = mWorkDirectory / ( suffix + ".json" );
            WriteFile ( source_path, source );
            Run ( {
                mGlslang, "-V", "--target-env", "vulkan1.2", "-DMETAL=1", "-S", stage.glslang_name,
                source_path.string(), "-o", spirv_path.string() } );
            Run ( {mSpirvCross, spirv_path.string(), "--reflect", "--output", reflection_path.string() } );
            std::vector<std::string> cross_arguments
            {
                mSpirvCross, spirv_path.string(), "--msl", "--msl-version", "30000",
                                       "--msl-argument-buffers", "--msl-argument-buffer-tier", "2",
                                       "--rename-entry-point", "main", stage.entry_name, stage.glslang_name,
                                       "--output", msl_path.string()
            };
            if ( source.find ( "global_textures[]" ) != std::string::npos )
            {
                // Runtime-sized texture/sampler arrays must live in a device
                // argument buffer on Metal; set 2 is the engine's bindless set.
                cross_arguments.insert ( cross_arguments.end() - 2,
                { "--msl-device-argument-buffer", "2" } );
            }
            if ( source.find ( "gl_ViewIndex" ) != std::string::npos )
            {
                cross_arguments.insert ( cross_arguments.end() - 2, "--msl-multiview" );
            }
            Run ( cross_arguments );
            Run ( {mMetalCompiler, "-isysroot", mSdkRoot, "-std=metal3.0", "-c",
                   msl_path.string(), "-o", air_path.string() } );
            interface.set_stage ( stage.stage );
            interface.set_entry_point ( stage.entry_name );
            PopulateReflection ( reflection_path, &interface );
            AssignMetalArgumentBindings ( &interface );
            return ReadFile ( msl_path );
        };

        const std::string msl = compile();
        std::string metadata;
        if ( !interface.SerializeToString ( &metadata ) )
        {
            throw std::runtime_error ( "failed to serialize Metal stage interface: " + mInterfaceOutput.string() );
        }
        WriteFile ( mOutput, msl );
        WriteFile ( mInterfaceOutput, metadata );
        return 0;
    }
}