/*
Copyright (C) 2016-2021,2025,2026 Rodrigo Jose Hernandez Cordoba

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

/*  Reference and Credits:
    Vulkan SDK Demo code.
    https://www.youtube.com/playlist?list=PLUXvZMiAqNbK8jd7s52BIDtCbZnKNGp0P
    https://vulkan.lunarg.com/app/docs/v1.0.8.0/layers
    https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VK_EXT_debug_utils.html
*/

#include <cassert>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <array>
#include <algorithm>
#include <limits>
#include "VulkanRenderer.hpp"
#include "VulkanWindow.hpp"
#include "VulkanBuffer.hpp"
#include "VulkanUtilities.hpp"
#include "aeongames/LogLevel.hpp"
#include "aeongames/GuiOverlay.hpp"
#include "aeongames/Scene.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/Material.hpp"
#include "aeongames/Texture.hpp"
#include "aeongames/ResourceId.hpp"
#include "aeongames/Utilities.hpp"
#include "aeongames/MemoryPool.hpp"
#include "SPIR-V/CompilerLinker.hpp"

namespace AeonGames
{
    static VkFilter ToBindlessFilter ( Material::SamplerFilter aFilter )
    {
        return aFilter == Material::SamplerFilter::NEAREST ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    }

    static VkSamplerMipmapMode ToBindlessMipmapMode ( Material::SamplerMipmapMode aMode )
    {
        return aMode == Material::SamplerMipmapMode::NEAREST ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
    }

    static VkSamplerAddressMode ToBindlessAddressMode ( Material::SamplerAddressMode aMode )
    {
        switch ( aMode )
        {
        case Material::SamplerAddressMode::MIRRORED_REPEAT:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case Material::SamplerAddressMode::CLAMP_TO_EDGE:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case Material::SamplerAddressMode::CLAMP_TO_BORDER:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case Material::SamplerAddressMode::REPEAT:
        default:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        }
    }

    static VkCompareOp ToBindlessCompareOp ( Material::SamplerCompareOp aOperation )
    {
        static constexpr std::array<VkCompareOp, 8> operations
        {
            VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL,
            VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL,
            VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS
        };
        const auto index = static_cast<size_t> ( aOperation );
        return index < operations.size() ? operations[index] : VK_COMPARE_OP_NEVER;
    }

    static VkBorderColor ToBindlessBorderColor ( Material::SamplerBorderColor aColor )
    {
        switch ( aColor )
        {
        case Material::SamplerBorderColor::OPAQUE_BLACK:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        case Material::SamplerBorderColor::OPAQUE_WHITE:
            return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        case Material::SamplerBorderColor::TRANSPARENT_BLACK:
        default:
            return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        }
    }

    VulkanRenderer::VulkanRenderer ( void* aWindow, const RendererSettings& aSettings ) :
        mSettings{aSettings},
        mMaterialStorageBuffer { *this }
    {
        try
        {
            SetupLayersAndExtensions();
            if ( mValidate )
            {
                SetupDebug();
            }
            InitializeInstance();
            if ( mValidate )
            {
                /* LoadFunctions currently only loads
                    Debug Functions. */
                LoadFunctions();
                InitializeDebug();
            }
            InitializeDevice();
            InitializeBindless();
            InitializeCommandPools();
            AttachWindow ( aWindow );
            InitializeOverlay();
            // Load the fallback textures used for material sampler slots a
            // material omits (see kMaterialSamplerSlots). Requires the device,
            // command pools and queue to already be initialized for the upload.
            {
                for ( size_t i = 0; i < kMaterialSamplerSlots.size(); ++i )
                {
                    ResourceId fallback{ "Texture"_crc32, kMaterialSamplerSlots[i].fallback_path };
                    mMaterialSamplerFallbacks[i] = fallback.Get<Texture>();
                    LoadTexture ( *mMaterialSamplerFallbacks[i] );
                }
                mDefaultTexture = mMaterialSamplerFallbacks[0];
            }
        }
        catch ( ... )
        {
            this->~VulkanRenderer();
            throw;
        }
    }

    VulkanRenderer::~VulkanRenderer()
    {
        // The destructor may run on a partially-constructed renderer when the
        // constructor's exception handler unwinds (e.g. no compatible Vulkan
        // driver). Guard against null handles so cleanup never calls Vulkan
        // entry points with invalid arguments, which would abort the process.
        if ( mVkQueue != VK_NULL_HANDLE )
        {
            vkQueueWaitIdle ( mVkQueue );
        }
        FinalizeOverlay();
        mWindowStore.clear();
        // Materials before textures: a material's destructor releases bindless
        // sampler-image descriptors that reference the textures' image views, so
        // the textures must outlive them (kept in sync with the device-loss
        // teardown below).
        mMaterialStore.clear();
        mTextureStore.clear();
        mPipelineStore.clear();
        mMeshPipelineStore.clear();
        mMeshStore.clear();
        FinalizeGeometry();
        for ( auto& i : mVkDescriptorSetLayouts )
        {
            vkDestroyDescriptorSetLayout ( mVkDevice, std::get<1> ( i ), nullptr );
        }
        mVkDescriptorSetLayouts.clear();
        FinalizeBindless();
        FinalizeCommandPools();
        FinalizeDevice();
        FinalizeDebug();
        FinalizeInstance();
    }

    const VkDevice & VulkanRenderer::GetDevice() const
    {
        return mVkDevice;
    }

    const VkQueue & VulkanRenderer::GetQueue() const
    {
        return mVkQueue;
    }

    const VkInstance & VulkanRenderer::GetInstance() const
    {
        return mVkInstance;
    }

    std::string_view VulkanRenderer::GetName() const
    {
        return "Vulkan";
    }

    const VkPhysicalDevice & VulkanRenderer::GetPhysicalDevice() const
    {
        return mVkPhysicalDevice;
    }

    const VkPhysicalDeviceProperties & VulkanRenderer::GetPhysicalDeviceProperties() const
    {
        return mVkPhysicalDeviceProperties;
    }

    const VkPhysicalDeviceMemoryProperties & VulkanRenderer::GetPhysicalDeviceMemoryProperties() const
    {
        return mVkPhysicalDeviceMemoryProperties;
    }

    const VkPhysicalDeviceDescriptorIndexingProperties & VulkanRenderer::GetDescriptorIndexingProperties() const
    {
        return mVkDescriptorIndexingProperties;
    }

    VkRenderPass VulkanRenderer::GetRenderPass() const
    {
        auto it = mWindowStore.begin();
        if ( it != mWindowStore.end() )
        {
            return it->second.GetRenderPass();
        }
        std::cout << LogLevel::Error << __FUNCTION__ << " No RenderPass found!" << std::endl;
        return VK_NULL_HANDLE;
    }

    uint32_t VulkanRenderer::GetQueueFamilyIndex() const
    {
        return mQueueFamilyIndex;
    }

    uint32_t VulkanRenderer::FindMemoryTypeIndex ( uint32_t typeFilter, VkMemoryPropertyFlags properties ) const
    {
        for ( uint32_t i = 0; i < mVkPhysicalDeviceMemoryProperties.memoryTypeCount; ++i )
        {
            if ( ( typeFilter & ( 1 << i ) ) && ( mVkPhysicalDeviceMemoryProperties.memoryTypes[i].propertyFlags & properties ) == properties )
            {
                return i;
            }
        }
        return std::numeric_limits<uint32_t>::max();
    }

#if defined (VK_USE_PLATFORM_XLIB_KHR)
    Display* VulkanRenderer::GetDisplay() const
    {
        return mDisplay;
    }
#endif

    bool VulkanRenderer::HasPrimitiveTopologyListRestart() const
    {
        return mHasPrimitiveTopologyListRestart;
    }

    bool VulkanRenderer::HasDrawIndirectCount() const
    {
        return mHasDrawIndirectCount;
    }

    VkSampler VulkanRenderer::GetShadowSampler() const
    {
        return mVkShadowSampler;
    }

    const VkSampler* VulkanRenderer::GetShadowSamplerPtr() const
    {
        return &mVkShadowSampler;
    }

    const RendererSettings& VulkanRenderer::GetSettings() const
    {
        return mSettings;
    }

    uint32_t VulkanRenderer::GetMemoryTypeIndex ( VkMemoryPropertyFlags aVkMemoryPropertyFlags ) const
    {
        for ( uint32_t i = 0; i < mVkPhysicalDeviceMemoryProperties.memoryTypeCount; ++i )
        {
            if ( ( mVkPhysicalDeviceMemoryProperties.memoryTypes[i].propertyFlags &
                   ( aVkMemoryPropertyFlags ) ) == ( aVkMemoryPropertyFlags ) )
            {
                return i;
            }
        }
        return std::numeric_limits<uint32_t>::max();
    }

    void VulkanRenderer::LoadFunctions()
    {
        assert ( mVkInstance && "mVkInstance is a nullptr." );
        if ( !mFunctionsLoaded && mVkInstance )
        {
            if ( ( vkCreateDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT> ( vkGetInstanceProcAddr ( mVkInstance, "vkCreateDebugUtilsMessengerEXT" ) ) ) == nullptr )
            {
                std::cout << LogLevel::Error << "vkGetInstanceProcAddr failed to load vkCreateDebugUtilsMessengerEXT" << std::endl;
                throw std::runtime_error ( "vkGetInstanceProcAddr failed to load vkCreateDebugUtilsMessengerEXT" );
            }
            if ( ( vkDestroyDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT> ( vkGetInstanceProcAddr ( mVkInstance, "vkDestroyDebugUtilsMessengerEXT" ) ) ) == nullptr )
            {
                std::cout << LogLevel::Error << "vkGetInstanceProcAddr failed to load vkDestroyDebugUtilsMessengerEXT" << std::endl;
                throw std::runtime_error ( "vkGetInstanceProcAddr failed to load vkDestroyDebugUtilsMessengerEXT" );
            }
            mFunctionsLoaded = true;
        }
    }


    void VulkanRenderer::SetupDebug()
    {
        mInstanceExtensionNames.emplace_back ( VK_EXT_DEBUG_UTILS_EXTENSION_NAME );
        mInstanceExtensionNames.emplace_back ( VK_EXT_DEBUG_REPORT_EXTENSION_NAME );
        // Opt-in GPU-Assisted Validation (AEON_GPU_AV): instruments shaders to
        // report the exact out-of-bounds descriptor/buffer access, needed to
        // pin down the intermittent device loss. Requires the validation layer.
        if ( std::getenv ( "AEON_GPU_AV" ) != nullptr )
        {
            mInstanceExtensionNames.emplace_back ( VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME );
        }
        mInstanceLayerNames.emplace_back ( "VK_LAYER_KHRONOS_validation" );
    }

    void VulkanRenderer::InitializeDebug()
    {
        VkDebugUtilsMessengerCreateInfoEXT debug_utils_messenger_create_info_ext
        {
            VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            nullptr,
            0,
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
            DebugCallback,
            nullptr
        };

        if ( VkResult result = vkCreateDebugUtilsMessengerEXT ( mVkInstance, &debug_utils_messenger_create_info_ext, nullptr, &mVkDebugUtilsMessengerEXT ) )
        {
            std::ostringstream stream;
            stream << "Could not create Debug Utils Messenger. error code: ( " << GetVulkanResultString ( result ) << " )";
            std::string error_string = stream.str();
            std::cout << LogLevel::Error << error_string << std::endl;
            throw std::runtime_error ( error_string.c_str() );
        }
    }

    void VulkanRenderer::SetupLayersAndExtensions()
    {
        mInstanceExtensionNames.push_back ( VK_KHR_SURFACE_EXTENSION_NAME );
#ifdef VK_USE_PLATFORM_WIN32_KHR
        mInstanceExtensionNames.push_back ( VK_KHR_WIN32_SURFACE_EXTENSION_NAME );
        mDeviceExtensionNames.push_back ( VK_EXT_PRIMITIVE_TOPOLOGY_LIST_RESTART_EXTENSION_NAME );
#elif defined (VK_USE_PLATFORM_METAL_EXT)
        mInstanceExtensionNames.push_back ( VK_EXT_METAL_SURFACE_EXTENSION_NAME );
        mInstanceExtensionNames.push_back ( VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME );
        mInstanceExtensionNames.push_back ( VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME );
        mDeviceExtensionNames.push_back ( "VK_KHR_portability_subset" );
#elif defined (VK_USE_PLATFORM_XLIB_KHR)
        mInstanceExtensionNames.push_back ( VK_KHR_XLIB_SURFACE_EXTENSION_NAME );
#endif
        mDeviceExtensionNames.push_back ( VK_KHR_SWAPCHAIN_EXTENSION_NAME );
    }

    void VulkanRenderer::InitializeInstance()
    {
        VkInstanceCreateInfo instance_create_info {};
        VkApplicationInfo application_info {};

        application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        application_info.apiVersion = VK_API_VERSION_1_3;
        application_info.applicationVersion = VK_MAKE_VERSION ( 0, 1, 0 );
        application_info.pApplicationName = "AeonEngine Vulkan Renderer";

        // Validate that all requested layers are available
        {
            uint32_t available_layer_count;
            vkEnumerateInstanceLayerProperties ( &available_layer_count, nullptr );
            std::vector<VkLayerProperties> available_layers ( available_layer_count );
            vkEnumerateInstanceLayerProperties ( &available_layer_count, available_layers.data() );
            std::cout << LogLevel::Info << "VulkanRenderer Available Layers" << std::endl;
            for ( auto& i : available_layers )
            {
                std::cout << LogLevel::Info << "  - " << i.layerName << ": " << i.description << std::endl;
                {
                    uint32_t instance_extension_layer_count;
                    vkEnumerateInstanceExtensionProperties ( i.layerName, &instance_extension_layer_count, nullptr );
                    std::vector<VkExtensionProperties> instance_extension_layer_list ( instance_extension_layer_count );
                    vkEnumerateInstanceExtensionProperties ( i.layerName, &instance_extension_layer_count, instance_extension_layer_list.data() );
                    for ( auto& j : instance_extension_layer_list )
                    {
                        std::cout << LogLevel::Info << "    - " << j.extensionName << std::endl;
                    }
                }
            }

            for ( auto it = mInstanceLayerNames.begin(); it != mInstanceLayerNames.end(); )
            {
                bool layer_found = false;
                for ( const auto& available_layer : available_layers )
                {
                    if ( strcmp ( *it, available_layer.layerName ) == 0 )
                    {
                        layer_found = true;
                        break;
                    }
                }
                if ( !layer_found )
                {
                    std::cout << LogLevel::Warning << "Requested layer '" << *it
                              << "' is not available." << std::endl;
                    it = mInstanceLayerNames.erase ( it ); // erase returns an iterator to the next element
                }
                else
                {
                    ++it; // only increment if no erase occurred
                }
            }
        }

        // Validate that all requested extensions are available
        {
            // Get global instance extensions
            uint32_t available_extension_count;
            vkEnumerateInstanceExtensionProperties ( nullptr, &available_extension_count, nullptr );
            std::vector<VkExtensionProperties> available_extensions ( available_extension_count );
            vkEnumerateInstanceExtensionProperties ( nullptr, &available_extension_count, available_extensions.data() );

            // Also get extensions provided by layers
            std::vector<VkExtensionProperties> layer_extensions;
            for ( const char * layer_name : mInstanceLayerNames )
            {
                uint32_t layer_extension_count;
                vkEnumerateInstanceExtensionProperties ( layer_name, &layer_extension_count, nullptr );
                std::vector<VkExtensionProperties> layer_ext_props ( layer_extension_count );
                vkEnumerateInstanceExtensionProperties ( layer_name, &layer_extension_count, layer_ext_props.data() );
                layer_extensions.insert ( layer_extensions.end(), layer_ext_props.begin(), layer_ext_props.end() );
            }

            std::cout << LogLevel::Info << "VulkanRenderer Available Instance Extensions" << std::endl;
            for ( const auto& extension : available_extensions )
            {
                std::cout << LogLevel::Info << "  - " << extension.extensionName << " (version " << extension.specVersion << ")" << std::endl;
            }

            for ( auto it = mInstanceExtensionNames.begin(); it != mInstanceExtensionNames.end(); )
            {
                bool extension_found = false;

                // Check global extensions
                for ( const auto& available_extension : available_extensions )
                {
                    if ( strcmp ( *it, available_extension.extensionName ) == 0 )
                    {
                        extension_found = true;
                        break;
                    }
                }

                // If not found in global extensions, check layer extensions
                if ( !extension_found )
                {
                    for ( const auto& layer_extension : layer_extensions )
                    {
                        if ( strcmp ( *it, layer_extension.extensionName ) == 0 )
                        {
                            extension_found = true;
                            break;
                        }
                    }
                }

                if ( !extension_found )
                {
                    std::cout << LogLevel::Warning << "Requested extension '" << *it
                              << "' is not available." << std::endl;
                    it = mInstanceExtensionNames.erase ( it ); // erase returns an iterator to the next element
                }
                else
                {
                    ++it; // only increment if no erase occurred
                }
            }
        }

        instance_create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instance_create_info.pApplicationInfo = &application_info;
        instance_create_info.enabledLayerCount = static_cast<uint32_t> ( mInstanceLayerNames.size() );
        instance_create_info.ppEnabledLayerNames = mInstanceLayerNames.data();
        instance_create_info.enabledExtensionCount = static_cast<uint32_t> ( mInstanceExtensionNames.size() );
        instance_create_info.ppEnabledExtensionNames = mInstanceExtensionNames.data();
#ifdef VK_USE_PLATFORM_METAL_EXT
        instance_create_info.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
        // Chain GPU-Assisted Validation on when requested (see SetupDebug); it
        // makes the validation layer report the precise offending shader access.
        VkValidationFeaturesEXT validation_features{};
        const VkValidationFeatureEnableEXT gpu_av_enables[] { VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT };
        if ( mValidate && std::getenv ( "AEON_GPU_AV" ) != nullptr )
        {
            validation_features.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
            validation_features.enabledValidationFeatureCount = 1;
            validation_features.pEnabledValidationFeatures = gpu_av_enables;
            validation_features.pNext = instance_create_info.pNext;
            instance_create_info.pNext = &validation_features;
        }
        if ( VkResult result = vkCreateInstance ( &instance_create_info, nullptr, &mVkInstance ) )
        {
            // On failure the loader may still have written a non-null (but
            // unusable) handle into mVkInstance. Per the Vulkan spec, a failed
            // vkCreateInstance must not be paired with vkDestroyInstance, so
            // reset the handle to VK_NULL_HANDLE here; otherwise the destructor
            // would call vkDestroyInstance on a garbage pointer and crash.
            mVkInstance = VK_NULL_HANDLE;
            std::ostringstream stream;
            stream << "Could not create VulkanRenderer instance. error code: ( " << GetVulkanResultString ( result ) << " )";
            std::string error_string = stream.str();
            std::cout << LogLevel::Error << error_string << std::endl;
            throw std::runtime_error ( error_string.c_str() );
        }
    }

    void VulkanRenderer::InitializeDevice()
    {
        if ( !mVkInstance )
        {
            std::cout << LogLevel::Error << "mVkInstance is a nullptr." << std::endl;
            throw std::runtime_error ( "mVkInstance is a nullptr." );
        }
        {
            uint32_t physical_device_count;
            vkEnumeratePhysicalDevices ( mVkInstance, &physical_device_count, nullptr );

            if ( physical_device_count == 0 )
            {
                std::cout << LogLevel::Error << "No VulkanRenderer physical device found" << std::endl;
                throw std::runtime_error ( "No VulkanRenderer physical device found" );
            }

            std::vector<VkPhysicalDevice> physical_device_list ( physical_device_count );
            vkEnumeratePhysicalDevices ( mVkInstance, &physical_device_count, physical_device_list.data() );

            // Prefer a discrete GPU (e.g. the NVIDIA half of a hybrid-graphics
            // laptop) over an integrated one; fall back to the first enumerated
            // device when none reports itself as discrete.
            mVkPhysicalDevice = physical_device_list[0];
            for ( const VkPhysicalDevice& candidate : physical_device_list )
            {
                VkPhysicalDeviceProperties candidate_properties;
                vkGetPhysicalDeviceProperties ( candidate, &candidate_properties );
                if ( candidate_properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU )
                {
                    mVkPhysicalDevice = candidate;
                    break;
                }
            }
            vkGetPhysicalDeviceProperties ( mVkPhysicalDevice, &mVkPhysicalDeviceProperties );
            std::cout << LogLevel::Info << "Vulkan physical device: " << mVkPhysicalDeviceProperties.deviceName << std::endl;
            std::cout << LogLevel::Debug << "minUniformBufferOffsetAlignment: " << mVkPhysicalDeviceProperties.limits.minUniformBufferOffsetAlignment << std::endl;
            std::cout << LogLevel::Debug << "maxUniformBufferRange: " << mVkPhysicalDeviceProperties.limits.maxUniformBufferRange << std::endl;
            vkGetPhysicalDeviceMemoryProperties ( mVkPhysicalDevice, &mVkPhysicalDeviceMemoryProperties );
        }
        {
            uint32_t family_properties_count;
            vkGetPhysicalDeviceQueueFamilyProperties ( mVkPhysicalDevice, &family_properties_count, nullptr );
            if ( family_properties_count == 0 )
            {
                std::cout << LogLevel::Error << "VulkanRenderer physical device has no queue family properties." << std::endl;
                throw std::runtime_error ( "VulkanRenderer physical device has no queue family properties." );
            }
            std::vector<VkQueueFamilyProperties> family_properties_list ( family_properties_count );
            vkGetPhysicalDeviceQueueFamilyProperties ( mVkPhysicalDevice, &family_properties_count, family_properties_list.data() );
            bool graphics_queue_family_found = false;
            for ( auto family_property = family_properties_list.begin();
                  family_property != family_properties_list.end();
                  ++family_property )
            {
                if ( family_property->queueFlags & VK_QUEUE_GRAPHICS_BIT )
                {
                    graphics_queue_family_found = true;
                    mQueueFamilyIndex =
                        static_cast<uint32_t> ( family_property - family_properties_list.begin() );
                    break;
                }
            }
            if ( !graphics_queue_family_found )
            {
                std::cout << LogLevel::Error << "No graphics queue family found." << std::endl;
                throw std::runtime_error ( "No graphics queue family found." );
            }
        }

        {
            uint32_t extension_property_count;
            vkEnumerateDeviceExtensionProperties ( mVkPhysicalDevice, nullptr, &extension_property_count, nullptr );
            std::vector<VkExtensionProperties> extension_properties ( extension_property_count );
            vkEnumerateDeviceExtensionProperties ( mVkPhysicalDevice, nullptr, &extension_property_count, extension_properties.data() );
            std::cout << LogLevel::Info << "Vulkan Renderer Available Device Extensions" << std::endl;
            // Recomputed on every (re-)run so device-lost recovery re-detects support.
            mHasDeviceFault = false;
            for ( auto& i : extension_properties )
            {
                std::cout << LogLevel::Info << "  - " << i.extensionName << " (version " << i.specVersion << ")" << std::endl;

                if ( !strcmp ( i.extensionName, VK_EXT_DEBUG_MARKER_EXTENSION_NAME ) )
                {
                    // Guard against a duplicate entry: InitializeDevice is re-run
                    // by device-lost recovery, and mDeviceExtensionNames persists
                    // across the rebuild, so only add the marker extension once.
                    if ( std::find_if ( mDeviceExtensionNames.begin(), mDeviceExtensionNames.end(),
                                        [] ( const char * aName )
                {
                    return strcmp ( aName, VK_EXT_DEBUG_MARKER_EXTENSION_NAME ) == 0;
                    } ) == mDeviceExtensionNames.end() )
                    {
                        mDeviceExtensionNames.emplace_back ( VK_EXT_DEBUG_MARKER_EXTENSION_NAME );
                    }
                }
                if ( !strcmp ( i.extensionName, VK_EXT_DEVICE_FAULT_EXTENSION_NAME ) )
                {
                    // Enables vkGetDeviceFaultInfoEXT so a VK_ERROR_DEVICE_LOST can
                    // be attributed to a specific faulting GPU address/type. Same
                    // idempotent add as above (recovery re-runs this).
                    if ( std::find_if ( mDeviceExtensionNames.begin(), mDeviceExtensionNames.end(),
                                        [] ( const char * aName )
                {
                    return strcmp ( aName, VK_EXT_DEVICE_FAULT_EXTENSION_NAME ) == 0;
                    } ) == mDeviceExtensionNames.end() )
                    {
                        mDeviceExtensionNames.emplace_back ( VK_EXT_DEVICE_FAULT_EXTENSION_NAME );
                    }
                    mHasDeviceFault = true;
                }
            }
        }

        /// @todo Remove hardcoded Queue Info
        float queue_priorities[] {1.0f};
        VkDeviceQueueCreateInfo device_queue_create_info{};
        device_queue_create_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        device_queue_create_info.pNext = nullptr;
        device_queue_create_info.queueCount = 1;
        device_queue_create_info.queueFamilyIndex = mQueueFamilyIndex;
        device_queue_create_info.pQueuePriorities = queue_priorities;

#ifdef VK_USE_PLATFORM_METAL_EXT
        // Query whether the device actually supports primitive topology list restart.
        VkPhysicalDevicePrimitiveTopologyListRestartFeaturesEXT supported_restart_features {};
        supported_restart_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVE_TOPOLOGY_LIST_RESTART_FEATURES_EXT;
        supported_restart_features.pNext = nullptr;
        VkPhysicalDeviceFeatures2 physical_device_features2 {};
        physical_device_features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        physical_device_features2.pNext = &supported_restart_features;
        vkGetPhysicalDeviceFeatures2 ( mVkPhysicalDevice, &physical_device_features2 );

        VkPhysicalDevicePrimitiveTopologyListRestartFeaturesEXT physical_device_primitive_topology_list_restart_features {};
        physical_device_primitive_topology_list_restart_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVE_TOPOLOGY_LIST_RESTART_FEATURES_EXT;
        physical_device_primitive_topology_list_restart_features.pNext = nullptr;
        physical_device_primitive_topology_list_restart_features.primitiveTopologyListRestart = supported_restart_features.primitiveTopologyListRestart;
        physical_device_primitive_topology_list_restart_features.primitiveTopologyPatchListRestart = supported_restart_features.primitiveTopologyPatchListRestart;
        bool use_primitive_topology_list_restart = ( supported_restart_features.primitiveTopologyListRestart == VK_TRUE ) ||
            ( supported_restart_features.primitiveTopologyPatchListRestart == VK_TRUE );
        mHasPrimitiveTopologyListRestart = ( supported_restart_features.primitiveTopologyListRestart == VK_TRUE );
#endif
        // Query and require the descriptor-indexing (bindless), buffer device
        // address and draw-parameter features the bindless / GPU-driven renderer
        // path depends on. All are core in the requested Vulkan 1.2+, so no
        // extension is needed; we still verify the physical device actually
        // supports them and fail fast with a precise message. drawIndirectCount
        // is queried alongside them but is optional (see below).
        VkPhysicalDeviceVulkan11Features supported_vulkan11_features{};
        supported_vulkan11_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        VkPhysicalDeviceVulkan12Features supported_vulkan12_features{};
        supported_vulkan12_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        supported_vulkan11_features.pNext = &supported_vulkan12_features;
        VkPhysicalDeviceFeatures2 supported_features2{};
        supported_features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        supported_features2.pNext = &supported_vulkan11_features;
        vkGetPhysicalDeviceFeatures2 ( mVkPhysicalDevice, &supported_features2 );

        struct RequiredFeature
        {
            VkBool32 supported;
            const char* name;
        };
        const RequiredFeature required_features[]
        {
            { supported_features2.features.robustBufferAccess, "robustBufferAccess" },
            { supported_features2.features.multiDrawIndirect, "multiDrawIndirect" },
            { supported_features2.features.drawIndirectFirstInstance, "drawIndirectFirstInstance" },
            { supported_vulkan11_features.shaderDrawParameters, "shaderDrawParameters" },
            { supported_vulkan12_features.descriptorIndexing, "descriptorIndexing" },
            { supported_vulkan12_features.shaderSampledImageArrayNonUniformIndexing, "shaderSampledImageArrayNonUniformIndexing" },
            { supported_vulkan12_features.runtimeDescriptorArray, "runtimeDescriptorArray" },
            { supported_vulkan12_features.descriptorBindingPartiallyBound, "descriptorBindingPartiallyBound" },
            { supported_vulkan12_features.descriptorBindingVariableDescriptorCount, "descriptorBindingVariableDescriptorCount" },
            { supported_vulkan12_features.descriptorBindingSampledImageUpdateAfterBind, "descriptorBindingSampledImageUpdateAfterBind" },
            { supported_vulkan12_features.bufferDeviceAddress, "bufferDeviceAddress" },
        };
        // drawIndirectCount is optional: MoltenVK does not implement it. Without
        // it the culled batches fall back to vkCmdDrawIndexedIndirect over the
        // full padded command list, whose culled slots are zeroed (inert) by
        // VulkanWindow::CullShadingBatch instead of compacted away.
        mHasDrawIndirectCount = ( supported_vulkan12_features.drawIndirectCount == VK_TRUE );
        {
            std::ostringstream missing;
            for ( const RequiredFeature& feature : required_features )
            {
                if ( feature.supported != VK_TRUE )
                {
                    missing << ( missing.tellp() > 0 ? ", " : "" ) << feature.name;
                }
            }
            if ( missing.tellp() > 0 )
            {
                std::ostringstream stream;
                stream << "VulkanRenderer physical device is missing required features: " << missing.str();
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }
        }

        // Descriptor-indexing limits (max bindless array sizes) stored for the
        // global bindless resource arrays created in a later phase.
        mVkDescriptorIndexingProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES;
        VkPhysicalDeviceProperties2 physical_device_properties2{};
        physical_device_properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        physical_device_properties2.pNext = &mVkDescriptorIndexingProperties;
        vkGetPhysicalDeviceProperties2 ( mVkPhysicalDevice, &physical_device_properties2 );
        std::cout << LogLevel::Info << "VulkanRenderer bindless/GPU-driven features supported: descriptorIndexing, "
                                       "bufferDeviceAddress, multiDrawIndirect, shaderDrawParameters." << std::endl;
        if ( !mHasDrawIndirectCount )
        {
            std::cout << LogLevel::Warning << "VulkanRenderer physical device does not support drawIndirectCount, "
                                              "falling back to non-compacted indirect draws for GPU-culled batches." << std::endl;
        }
        std::cout << LogLevel::Debug << "maxDescriptorSetUpdateAfterBindSampledImages: "
                  << mVkDescriptorIndexingProperties.maxDescriptorSetUpdateAfterBindSampledImages << std::endl;
        std::cout << LogLevel::Debug << "maxPerStageDescriptorUpdateAfterBindSampledImages: "
                  << mVkDescriptorIndexingProperties.maxPerStageDescriptorUpdateAfterBindSampledImages << std::endl;

        VkDeviceCreateInfo device_create_info {};
        device_create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        // Multiview renders all six point-shadow cube faces in a single pass
        // (one view per cube face); enable it so the point shadow depth pipeline
        // can replicate geometry across the six views in hardware.
        VkPhysicalDeviceVulkan11Features vulkan11_features {};
        vulkan11_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        vulkan11_features.multiview = VK_TRUE;
        // shaderDrawParameters exposes gl_DrawID / gl_BaseInstance for the
        // GPU-driven indirect path.
        vulkan11_features.shaderDrawParameters = VK_TRUE;
        // Descriptor indexing (bindless) and buffer device address drive the
        // bindless / GPU-driven renderer path; both verified supported above
        // before this point. drawIndirectCount is enabled only where present.
        VkPhysicalDeviceVulkan12Features vulkan12_features {};
        vulkan12_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        vulkan12_features.descriptorIndexing = VK_TRUE;
        vulkan12_features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        vulkan12_features.runtimeDescriptorArray = VK_TRUE;
        vulkan12_features.descriptorBindingPartiallyBound = VK_TRUE;
        vulkan12_features.descriptorBindingVariableDescriptorCount = VK_TRUE;
        vulkan12_features.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
        vulkan12_features.bufferDeviceAddress = VK_TRUE;
        vulkan12_features.drawIndirectCount = mHasDrawIndirectCount ? VK_TRUE : VK_FALSE;
#ifdef VK_USE_PLATFORM_METAL_EXT
        vulkan12_features.pNext = use_primitive_topology_list_restart ? &physical_device_primitive_topology_list_restart_features : nullptr;
#endif
        vulkan11_features.pNext = &vulkan12_features;
        device_create_info.pNext = &vulkan11_features;
        // Prepend the device-fault feature to the pNext chain when supported so
        // vkGetDeviceFaultInfoEXT can report the faulting address after a loss.
        VkPhysicalDeviceFaultFeaturesEXT fault_features{};
        fault_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT;
        if ( mHasDeviceFault )
        {
            fault_features.deviceFault = VK_TRUE;
            fault_features.pNext = const_cast<void*> ( device_create_info.pNext );
            device_create_info.pNext = &fault_features;
        }
        device_create_info.queueCreateInfoCount = 1;
        device_create_info.pQueueCreateInfos = &device_queue_create_info;
        device_create_info.enabledLayerCount = static_cast<uint32_t> ( mDeviceLayerNames.size() );
        device_create_info.ppEnabledLayerNames = mDeviceLayerNames.data();
        device_create_info.enabledExtensionCount = static_cast<uint32_t> ( mDeviceExtensionNames.size() );
        device_create_info.ppEnabledExtensionNames = mDeviceExtensionNames.data();
        // The cluster_mark fragment shader writes the per-cluster active-flag
        // storage buffer during the depth pre-pass; that requires the
        // fragmentStoresAndAtomics device feature. imageCubeArray lets the point
        // shadow depth array be sampled as a cube map array. independentBlend
        // lets the main pass's colour attachment keep alpha blending while its
        // deferred-specular G-buffer attachments overwrite (no blend).
        VkPhysicalDeviceFeatures enabled_features {};
        // Some AMD drivers report dynamic storage buffers as unbounded to
        // OpArrayLength without this feature, bypassing shader bounds checks.
        enabled_features.robustBufferAccess = VK_TRUE;
        enabled_features.fragmentStoresAndAtomics = VK_TRUE;
        enabled_features.imageCubeArray = VK_TRUE;
        enabled_features.independentBlend = VK_TRUE;
        // multiDrawIndirect backs the GPU-driven multi-draw path.
        enabled_features.multiDrawIndirect = VK_TRUE;
        // drawIndirectFirstInstance lets each merged indirect command carry a
        // non-zero firstInstance so it indexes the shared per-instance buffers.
        enabled_features.drawIndirectFirstInstance = VK_TRUE;
        device_create_info.pEnabledFeatures = &enabled_features;

        /// @todo Grab best device rather than first one
        if ( VkResult result = vkCreateDevice ( mVkPhysicalDevice, &device_create_info, nullptr, &mVkDevice ) )
        {
            std::ostringstream stream;
            stream << "Could not create VulkanRenderer device. error code: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
        vkGetDeviceQueue ( mVkDevice, mQueueFamilyIndex, 0, &mVkQueue );
        // Resolve the device-fault query entry point now the device exists; if it
        // cannot be resolved, disable the feature so diagnostics stay silent.
        if ( mHasDeviceFault )
        {
            mVkGetDeviceFaultInfoEXT = reinterpret_cast<PFN_vkGetDeviceFaultInfoEXT> (
                                           vkGetDeviceProcAddr ( mVkDevice, "vkGetDeviceFaultInfoEXT" ) );
            if ( mVkGetDeviceFaultInfoEXT == nullptr )
            {
                mHasDeviceFault = false;
            }
        }

        // Shadow-map comparison sampler: hardware PCF, depth <= stored => lit;
        // sampling outside the map returns the white border (1.0) so it reads as
        // lit. Device-scoped rather than per-window because it is used as an
        // immutable sampler in every shadow-map descriptor set layout, including
        // the ones VulkanPipeline builds from shader reflection. Metal only
        // supports comparison samplers baked into the shader
        // (VkPhysicalDevicePortabilitySubsetFeaturesKHR::mutableComparisonSamplers
        // is false on MoltenVK), which is exactly what an immutable sampler
        // becomes; desktop Vulkan is indifferent.
        VkSamplerCreateInfo shadow_sampler_create_info{};
        shadow_sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        shadow_sampler_create_info.magFilter = VK_FILTER_LINEAR;
        shadow_sampler_create_info.minFilter = VK_FILTER_LINEAR;
        shadow_sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        shadow_sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        shadow_sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        shadow_sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        shadow_sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        shadow_sampler_create_info.compareEnable = VK_TRUE;
        shadow_sampler_create_info.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        shadow_sampler_create_info.maxLod = 1.0f;
        if ( VkResult result = vkCreateSampler ( mVkDevice, &shadow_sampler_create_info, nullptr, &mVkShadowSampler ) )
        {
            std::ostringstream stream;
            stream << "Shadow sampler creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
    }

    void VulkanRenderer::InitializeCommandPools()
    {
        VkCommandPoolCreateInfo command_pool_create_info{};
        command_pool_create_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        command_pool_create_info.queueFamilyIndex = mQueueFamilyIndex;
        command_pool_create_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        vkCreateCommandPool ( mVkDevice, &command_pool_create_info, nullptr, &mVkSingleTimeCommandPool );
    }

    void VulkanRenderer::FinalizeCommandPools()
    {
        if ( mVkSingleTimeCommandPool != VK_NULL_HANDLE )
        {
            vkDestroyCommandPool ( mVkDevice, mVkSingleTimeCommandPool, nullptr );
            mVkSingleTimeCommandPool = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::FinalizeDebug()
    {
        if ( mVkInstance && ( mVkDebugUtilsMessengerEXT != VK_NULL_HANDLE ) )
        {
            vkDestroyDebugUtilsMessengerEXT ( mVkInstance, mVkDebugUtilsMessengerEXT, nullptr );
            mVkDebugUtilsMessengerEXT = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::FinalizeInstance()
    {
        if ( mVkInstance != VK_NULL_HANDLE )
        {
            vkDestroyInstance ( mVkInstance, nullptr );
            mVkInstance = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::FinalizeDevice()
    {
        if ( mVkDevice != VK_NULL_HANDLE )
        {
            if ( VkResult result = vkDeviceWaitIdle ( mVkDevice ) )
            {
                std::cout << LogLevel::Error << "vkDeviceWaitIdle returned " << GetVulkanResultString ( result ) << std::endl;
            }
            if ( mVkShadowSampler != VK_NULL_HANDLE )
            {
                vkDestroySampler ( mVkDevice, mVkShadowSampler, nullptr );
                mVkShadowSampler = VK_NULL_HANDLE;
            }
            vkDestroyDevice ( mVkDevice, nullptr );
            mVkDevice = VK_NULL_HANDLE;
        }
    }

    VkCommandBuffer VulkanRenderer::BeginSingleTimeCommands() const
    {
        VkCommandBufferAllocateInfo command_buffer_allocate_info{};
        VkCommandBuffer command_buffer{};
        VkCommandBufferBeginInfo beginInfo{};
        command_buffer_allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_buffer_allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_buffer_allocate_info.commandPool = mVkSingleTimeCommandPool;
        command_buffer_allocate_info.commandBufferCount = 1;
        vkAllocateCommandBuffers ( mVkDevice, &command_buffer_allocate_info, &command_buffer );
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer ( command_buffer, &beginInfo );
        return command_buffer;
    }

    void VulkanRenderer::EndSingleTimeCommands ( VkCommandBuffer aVkCommandBuffer ) const
    {
        vkEndCommandBuffer ( aVkCommandBuffer );
        VkSubmitInfo submit_info = {};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &aVkCommandBuffer;
        vkQueueSubmit ( mVkQueue, 1, &submit_info, VK_NULL_HANDLE );
        vkQueueWaitIdle ( mVkQueue );
        vkFreeCommandBuffers ( mVkDevice, mVkSingleTimeCommandPool, 1, &aVkCommandBuffer );
    }

    void VulkanRenderer::LoadMesh ( const Mesh& aMesh )
    {
        if ( aMesh.GetVertexCount() == 0 )
        {
            return;
        }
        auto it = mMeshStore.find ( aMesh.GetConsecutiveId() );
        if ( it != mMeshStore.end() )
        {
            std::cout << LogLevel::Warning << " Mesh " << aMesh.GetConsecutiveId() << " Already Loaded at: " << __FUNCTION__ << std::endl;
            return;
        }
        mMeshStore.emplace ( aMesh.GetConsecutiveId(), VulkanMesh{*this, aMesh} );
    }

    void VulkanRenderer::UnloadMesh ( const Mesh& aMesh )
    {
        auto it = mMeshStore.find ( aMesh.GetConsecutiveId() );
        if ( it != mMeshStore.end() )
        {
            mMeshStore.erase ( it );
        }
    }

    const VulkanMesh* VulkanRenderer::GetVulkanMesh ( const Mesh& aMesh )
    {
        auto it = mMeshStore.find ( aMesh.GetConsecutiveId() );
        if ( it == mMeshStore.end() )
        {
            // Find-or-emplace: on a miss, construct in place and keep the
            // iterator instead of calling LoadMesh and looking the key up again.
            // Mirrors LoadMesh's empty-mesh guard so behaviour is unchanged.
            if ( aMesh.GetVertexCount() == 0 )
            {
                return nullptr;
            }
            it = mMeshStore.emplace ( aMesh.GetConsecutiveId(), VulkanMesh{*this, aMesh} ).first;
        }
        return &it->second;
    }

    /*-----------------Pipeline-----------------------*/

    const VulkanPipeline* VulkanRenderer::GetVulkanPipeline ( const Pipeline& aPipeline, VkRenderPass aRenderPass )
    {
        auto it = mPipelineStore.find ( aPipeline.GetConsecutiveId() );
        if ( it == mPipelineStore.end() )
        {
            if ( aRenderPass != VK_NULL_HANDLE )
            {
                // The pipeline must be created against this (e.g. multiview)
                // render pass; cached on first use against it.
                it = mPipelineStore.emplace ( aPipeline.GetConsecutiveId(), VulkanPipeline{*this, aPipeline, aRenderPass} ).first;
            }
            else
            {
                // Find-or-emplace: construct in place and keep the iterator
                // rather than calling LoadPipeline and looking the key up again.
                it = mPipelineStore.emplace ( aPipeline.GetConsecutiveId(), VulkanPipeline{*this, aPipeline} ).first;
            }
        }
        if ( it != mPipelineStore.end() )
        {
            return &it->second;
        }
        return nullptr;
    }

    const VulkanPipeline* VulkanRenderer::GetVulkanPipeline ( const Pipeline& aPipeline, const Mesh& aMesh, VkRenderPass aRenderPass )
    {
        size_t key = aPipeline.GetConsecutiveId();
        const auto combine = [&key] ( size_t value )
        {
            key ^= value + 0x9e3779b97f4a7c15ull + ( key << 6 ) + ( key >> 2 );
        };
        combine ( aRenderPass == VK_NULL_HANDLE ? 0 : reinterpret_cast<size_t> ( aRenderPass ) );
        combine ( aMesh.GetStride() );
        for ( const auto& attribute : aMesh.GetAttributes() )
        {
            combine ( static_cast<size_t> ( std::get<0> ( attribute ) ) );
            combine ( std::get<1> ( attribute ) );
            combine ( static_cast<size_t> ( std::get<2> ( attribute ) ) );
            combine ( std::get<3> ( attribute ) );
            combine ( std::get<4> ( attribute ) );
        }
        auto& variants = mMeshPipelineStore[aPipeline.GetConsecutiveId()];
        auto it = variants.find ( key );
        if ( it == variants.end() )
        {
            it = variants.emplace ( key, VulkanPipeline{*this, aPipeline, aMesh.GetAttributes(),
                                    static_cast<uint32_t> ( aMesh.GetStride() ), aRenderPass} ).first;
        }
        return &it->second;
    }

    const VulkanMaterial* VulkanRenderer::GetVulkanMaterial ( const Material& aMaterial )
    {
        auto it = mMaterialStore.find ( aMaterial.GetConsecutiveId() );
        if ( it == mMaterialStore.end() )
        {
            // Find-or-emplace: construct in place and keep the iterator rather
            // than calling LoadMaterial and looking the key up again. The sampler
            // texture preload below is kept in sync with LoadMaterial.
            for ( auto& i : aMaterial.GetSamplers() )
            {
                const Texture* texture = std::get<1> ( i ).Get<Texture>();
                if ( mTextureStore.find ( texture->GetConsecutiveId() ) == mTextureStore.end() )
                {
                    LoadTexture ( *texture );
                }
            }
            it = mMaterialStore.emplace ( aMaterial.GetConsecutiveId(), VulkanMaterial{*this, aMaterial} ).first;
        }
        return &it->second;
    }

    void VulkanRenderer::LoadPipeline ( const Pipeline& aPipeline )
    {
        auto it = mPipelineStore.find ( aPipeline.GetConsecutiveId() );
        if ( it != mPipelineStore.end() )
        {
            std::cout << LogLevel::Warning << " Pipeline " << aPipeline.GetConsecutiveId() << " Already Loaded at: " << __FUNCTION__ << std::endl;
            return;
        }
        mPipelineStore.emplace ( aPipeline.GetConsecutiveId(), VulkanPipeline{*this, aPipeline} );
    }

    void VulkanRenderer::UnloadPipeline ( const Pipeline& aPipeline )
    {
        if ( auto variants = mMeshPipelineStore.find ( aPipeline.GetConsecutiveId() ); variants != mMeshPipelineStore.end() )
        {
            for ( const auto& variant : variants->second )
            {
                if ( mBoundPipeline == &variant.second )
                {
                    mBoundPipeline = nullptr;
                    break;
                }
            }
            mMeshPipelineStore.erase ( variants );
        }
        auto it = mPipelineStore.find ( aPipeline.GetConsecutiveId() );
        if ( it == mPipelineStore.end() )
        {
            return;
        }
        if ( mBoundPipeline == &it->second )
        {
            mBoundPipeline = nullptr;
        }
        mPipelineStore.erase ( it );
    }

    /*---------------------Material---------------------*/
    void VulkanRenderer::LoadMaterial ( const Material& aMaterial )
    {
        auto it = mMaterialStore.find ( aMaterial.GetConsecutiveId() );
        if ( it != mMaterialStore.end() )
        {
            std::cout << LogLevel::Warning << " Material " << aMaterial.GetConsecutiveId() << " already loaded." << std::endl;
            return;
        }
        // Preload linked textures
        for ( auto& i : aMaterial.GetSamplers() )
        {
            const Texture* texture = std::get<1> ( i ).Get<Texture>();
            if ( mTextureStore.find ( texture->GetConsecutiveId() ) == mTextureStore.end() )
            {
                LoadTexture ( *texture );
            }
        }
        mMaterialStore.emplace ( aMaterial.GetConsecutiveId(), VulkanMaterial{*this, aMaterial} );
    }

    void VulkanRenderer::UnloadMaterial ( const Material& aMaterial )
    {
        auto it = mMaterialStore.find ( aMaterial.GetConsecutiveId() );
        if ( it == mMaterialStore.end() )
        {
            return;
        }
        // Destroy the material first so its bindless sampler-image descriptors
        // are released before the linked textures and their image views.
        mMaterialStore.erase ( it );
        // Unload linked textures
        for ( auto& i : aMaterial.GetSamplers() )
        {
            const Texture* texture = std::get<1> ( i ).Get<Texture>();
            if ( mTextureStore.find ( texture->GetConsecutiveId() ) != mTextureStore.end() )
            {
                UnloadTexture ( *texture );
            }
        }
    }

    void VulkanRenderer::LoadTexture ( const Texture& aTexture )
    {
        auto it = mTextureStore.find ( aTexture.GetConsecutiveId() );
        if ( it != mTextureStore.end() )
        {
            std::cout << LogLevel::Warning << " Texture " << aTexture.GetConsecutiveId() << " already loaded at: " << __FUNCTION__ << std::endl;
            return;
        }
        mTextureStore.emplace ( aTexture.GetConsecutiveId(), VulkanTexture{*this, aTexture} );
    }

    void VulkanRenderer::UnloadTexture ( const Texture& aTexture )
    {
        auto it = mTextureStore.find ( aTexture.GetConsecutiveId() );
        if ( it == mTextureStore.end() )
        {
            return;
        }
        mTextureStore.erase ( it );
    }

    const VkDescriptorImageInfo* VulkanRenderer::GetTextureDescriptorImageInfo ( const Texture& aTexture ) const
    {
        auto it = mTextureStore.find ( aTexture.GetConsecutiveId() );
        if ( it == mTextureStore.end() )
        {
            std::ostringstream stream;
            stream << "Texture Not Found at: ( " << __FUNCTION__ << " )";
            std::string error_string = stream.str();
            std::cout << LogLevel::Error << error_string << std::endl;
            throw std::runtime_error ( error_string.c_str() );
        }
        return &it->second.GetDescriptorImageInfo();
    }

    const VkDescriptorImageInfo* VulkanRenderer::GetDefaultTextureDescriptorImageInfo() const
    {
        return GetTextureDescriptorImageInfo ( *mDefaultTexture );
    }

    const VkDescriptorImageInfo* VulkanRenderer::GetMaterialSamplerFallbackDescriptorImageInfo ( size_t aSlot ) const
    {
        return GetTextureDescriptorImageInfo ( *mMaterialSamplerFallbacks[aSlot] );
    }

    void VulkanRenderer::InitializeBindless()
    {
        // Cap the global combined-image-sampler array at a generous size clamped
        // to the device's update-after-bind limits (a combined image sampler
        // consumes one sampled-image and one sampler descriptor).
        uint32_t capacity = mSettings.mBindlessTextureCapacity;
        if ( capacity == 0 )
        {
            throw std::runtime_error ( "VulkanRenderer: bindless texture capacity must be non-zero." );
        }
        if ( mVkDescriptorIndexingProperties.maxDescriptorSetUpdateAfterBindSampledImages < capacity )
        {
            capacity = mVkDescriptorIndexingProperties.maxDescriptorSetUpdateAfterBindSampledImages;
        }
        if ( mVkDescriptorIndexingProperties.maxDescriptorSetUpdateAfterBindSamplers < capacity )
        {
            capacity = mVkDescriptorIndexingProperties.maxDescriptorSetUpdateAfterBindSamplers;
        }
        if ( capacity == 0 )
        {
            throw std::runtime_error ( "Device reports no update-after-bind sampled images; bindless textures unsupported." );
        }
        mBindlessTextureCapacity = capacity;
        mBindlessMaterialCapacity = mSettings.mBindlessMaterialCapacity;
        if ( mBindlessMaterialCapacity == 0 )
        {
            throw std::runtime_error ( "VulkanRenderer: bindless material capacity must be non-zero." );
        }

        // Global material storage buffer: one GpuMaterial record per material,
        // fetched per draw by a material index. Host-visible + coherent so the
        // records can be written directly when materials load. Created with
        // SHADER_DEVICE_ADDRESS usage so the shader reads it as a buffer_reference
        // (BDA) through a per-draw pointer instead of a descriptor.
        mMaterialStorageBuffer.Initialize (
            static_cast<VkDeviceSize> ( mBindlessMaterialCapacity ) * sizeof ( GpuMaterial ),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            nullptr );

        // Descriptor set: a single binding 0 = the combined-image-sampler array
        // (bindless textures; update-after-bind + partially bound so slots are
        // written lazily as textures load). The material storage buffer is no
        // longer a descriptor here -- it is reached by buffer device address.
        std::array<VkDescriptorSetLayoutBinding, 1> bindings{};
        bindings[0].binding = 0;
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[0].descriptorCount = mBindlessTextureCapacity;
        bindings[0].stageFlags = VK_SHADER_STAGE_ALL;
        std::array<VkDescriptorBindingFlags, 1> binding_flags
        {
            {
                VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT
            }
        };
        VkDescriptorSetLayoutBindingFlagsCreateInfo binding_flags_info{};
        binding_flags_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
        binding_flags_info.bindingCount = static_cast<uint32_t> ( binding_flags.size() );
        binding_flags_info.pBindingFlags = binding_flags.data();
        VkDescriptorSetLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout_info.pNext = &binding_flags_info;
        layout_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
        layout_info.bindingCount = static_cast<uint32_t> ( bindings.size() );
        layout_info.pBindings = bindings.data();
        if ( VkResult result = vkCreateDescriptorSetLayout ( mVkDevice, &layout_info, nullptr, &mVkBindlessDescriptorSetLayout ) )
        {
            std::ostringstream stream;
            stream << "Bindless descriptor set layout creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }

        std::array<VkDescriptorPoolSize, 1> pool_sizes
        {
            {
                { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, mBindlessTextureCapacity }
            }
        };
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
        pool_info.maxSets = 1;
        pool_info.poolSizeCount = static_cast<uint32_t> ( pool_sizes.size() );
        pool_info.pPoolSizes = pool_sizes.data();
        if ( VkResult result = vkCreateDescriptorPool ( mVkDevice, &pool_info, nullptr, &mVkBindlessDescriptorPool ) )
        {
            std::ostringstream stream;
            stream << "Bindless descriptor pool creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }

        VkDescriptorSetAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc_info.descriptorPool = mVkBindlessDescriptorPool;
        alloc_info.descriptorSetCount = 1;
        alloc_info.pSetLayouts = &mVkBindlessDescriptorSetLayout;
        if ( VkResult result = vkAllocateDescriptorSets ( mVkDevice, &alloc_info, &mVkBindlessDescriptorSet ) )
        {
            std::ostringstream stream;
            stream << "Bindless descriptor set allocation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }

        std::cout << LogLevel::Debug << "Bindless texture array capacity: " << mBindlessTextureCapacity
                  << ", material records: " << mBindlessMaterialCapacity << std::endl;
        // Log the material storage buffer's device-address range so a
        // VK_ERROR_DEVICE_LOST READ_INVALID can be matched against it: the
        // clustered shading fragment shader reads material records through this
        // buffer by device address (Materials.data[vMaterialIndex]), an
        // unchecked raw pointer, so an out-of-range index faults inside or just
        // past this range.
        std::cout << LogLevel::Debug << "Material storage buffer BDA range: 0x" << std::hex
                  << mMaterialStorageBuffer.GetDeviceAddress() << " .. 0x"
                  << ( mMaterialStorageBuffer.GetDeviceAddress() + mMaterialStorageBuffer.GetSize() )
                  << std::dec << " (" << mBindlessMaterialCapacity << " records of "
                  << ( mMaterialStorageBuffer.GetSize() / mBindlessMaterialCapacity ) << " bytes)" << std::endl;
    }

    void VulkanRenderer::FinalizeBindless()
    {
        for ( auto& entry : mBindlessSamplerCache )
        {
            if ( entry.second.sampler != VK_NULL_HANDLE )
            {
                vkDestroySampler ( mVkDevice, entry.second.sampler, nullptr );
            }
        }
        mBindlessSamplerCache.clear();
        if ( mVkBindlessDescriptorPool != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorPool ( mVkDevice, mVkBindlessDescriptorPool, nullptr );
            mVkBindlessDescriptorPool = VK_NULL_HANDLE;
            mVkBindlessDescriptorSet = VK_NULL_HANDLE;
        }
        if ( mVkBindlessDescriptorSetLayout != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorSetLayout ( mVkDevice, mVkBindlessDescriptorSetLayout, nullptr );
            mVkBindlessDescriptorSetLayout = VK_NULL_HANDLE;
        }
        mMaterialStorageBuffer.Finalize();
    }

    uint32_t VulkanRenderer::RegisterBindlessTexture ( const VkDescriptorImageInfo& aVkDescriptorImageInfo ) const
    {
        uint32_t slot;
        if ( !mBindlessTextureFreeSlots.empty() )
        {
            slot = mBindlessTextureFreeSlots.back();
            mBindlessTextureFreeSlots.pop_back();
        }
        else if ( mBindlessTextureHighWater < mBindlessTextureCapacity )
        {
            slot = mBindlessTextureHighWater++;
        }
        else
        {
            throw std::runtime_error ( "Global bindless texture array is full." );
        }
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = mVkBindlessDescriptorSet;
        write.dstBinding = 0;
        write.dstArrayElement = slot;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &aVkDescriptorImageInfo;
        vkUpdateDescriptorSets ( mVkDevice, 1, &write, 0, nullptr );
        return slot;
    }

    void VulkanRenderer::UnregisterBindlessTexture ( uint32_t aSlot ) const
    {
        if ( aSlot != UINT32_MAX )
        {
            mBindlessTextureFreeSlots.push_back ( aSlot );
        }
    }

    uint32_t VulkanRenderer::AcquireBindlessSamplerSlot ( const Texture& aTexture, const Material::SamplerState& aState ) const
    {
        const BindlessSamplerKey key{aTexture.GetConsecutiveId(), aState};
        auto it = mBindlessSamplerCache.find ( key );
        if ( it != mBindlessSamplerCache.end() )
        {
            ++it->second.references;
            return it->second.slot;
        }
        auto texture_it = mTextureStore.find ( aTexture.GetConsecutiveId() );
        if ( texture_it == mTextureStore.end() )
        {
            throw std::runtime_error ( "Texture must be loaded before acquiring a bindless sampler slot." );
        }
        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = ToBindlessFilter ( aState.mag_filter );
        sampler_info.minFilter = ToBindlessFilter ( aState.min_filter );
        sampler_info.mipmapMode = ToBindlessMipmapMode ( aState.mipmap_mode );
        sampler_info.addressModeU = ToBindlessAddressMode ( aState.address_mode_u );
        sampler_info.addressModeV = ToBindlessAddressMode ( aState.address_mode_v );
        sampler_info.addressModeW = ToBindlessAddressMode ( aState.address_mode_w );
        sampler_info.mipLodBias = aState.mip_lod_bias;
        sampler_info.anisotropyEnable = aState.anisotropy_enable ? VK_TRUE : VK_FALSE;
        sampler_info.maxAnisotropy = aState.anisotropy_enable ? aState.max_anisotropy : 1.0f;
        sampler_info.compareEnable = aState.compare_enable ? VK_TRUE : VK_FALSE;
        sampler_info.compareOp = ToBindlessCompareOp ( aState.compare_op );
        sampler_info.minLod = aState.min_lod;
        sampler_info.maxLod = aState.max_lod;
        sampler_info.borderColor = ToBindlessBorderColor ( aState.border_color );
        VkSampler sampler = VK_NULL_HANDLE;
        if ( vkCreateSampler ( mVkDevice, &sampler_info, nullptr, &sampler ) != VK_SUCCESS )
        {
            throw std::runtime_error ( "Failed to create cached bindless sampler." );
        }
        VkDescriptorImageInfo image_info = texture_it->second.GetDescriptorImageInfo();
        image_info.sampler = sampler;
        const uint32_t slot = RegisterBindlessTexture ( image_info );
        mBindlessSamplerCache.emplace ( key, BindlessSamplerEntry{sampler, slot, 1} );
        return slot;
    }

    void VulkanRenderer::ReleaseBindlessSamplerSlot ( const Texture& aTexture, const Material::SamplerState& aState ) const
    {
        const BindlessSamplerKey key{aTexture.GetConsecutiveId(), aState};
        auto it = mBindlessSamplerCache.find ( key );
        if ( it == mBindlessSamplerCache.end() )
        {
            return;
        }
        if ( --it->second.references != 0 )
        {
            return;
        }
        UnregisterBindlessTexture ( it->second.slot );
        vkDestroySampler ( mVkDevice, it->second.sampler, nullptr );
        mBindlessSamplerCache.erase ( it );
    }

    uint32_t VulkanRenderer::GetTextureBindlessSlot ( const Texture& aTexture ) const
    {
        auto it = mTextureStore.find ( aTexture.GetConsecutiveId() );
        if ( it == mTextureStore.end() )
        {
            std::ostringstream stream;
            stream << "Texture Not Found at: ( " << __FUNCTION__ << " )";
            std::string error_string = stream.str();
            std::cout << LogLevel::Error << error_string << std::endl;
            throw std::runtime_error ( error_string.c_str() );
        }
        return it->second.GetBindlessSlot();
    }

    VkDescriptorSet VulkanRenderer::GetBindlessDescriptorSet() const
    {
        return mVkBindlessDescriptorSet;
    }

    VkDescriptorSetLayout VulkanRenderer::GetBindlessDescriptorSetLayout() const
    {
        return mVkBindlessDescriptorSetLayout;
    }

    uint32_t VulkanRenderer::GetMaterialSamplerFallbackBindlessSlot ( size_t aSlot ) const
    {
        return GetTextureBindlessSlot ( *mMaterialSamplerFallbacks[aSlot] );
    }

    uint32_t VulkanRenderer::RegisterBindlessMaterial ( const GpuMaterial& aGpuMaterial ) const
    {
        uint32_t index;
        if ( !mBindlessMaterialFreeSlots.empty() )
        {
            index = mBindlessMaterialFreeSlots.back();
            mBindlessMaterialFreeSlots.pop_back();
        }
        else if ( mBindlessMaterialHighWater < mBindlessMaterialCapacity )
        {
            index = mBindlessMaterialHighWater++;
        }
        else
        {
            throw std::runtime_error ( "Global material storage buffer is full." );
        }
        mMaterialStorageBuffer.WriteMemory ( index * sizeof ( GpuMaterial ), sizeof ( GpuMaterial ), &aGpuMaterial );
        return index;
    }

    void VulkanRenderer::UnregisterBindlessMaterial ( uint32_t aIndex ) const
    {
        if ( aIndex != UINT32_MAX )
        {
            mBindlessMaterialFreeSlots.push_back ( aIndex );
        }
    }

    VkDeviceAddress VulkanRenderer::GetMaterialStorageBufferDeviceAddress() const
    {
        return mMaterialStorageBuffer.GetDeviceAddress();
    }

    void VulkanRenderer::EnsureArenaCapacity ( GeometryArena& aArena, VkDeviceSize aRequired, VkBufferUsageFlags aUsage ) const
    {
        if ( aArena.mBuffer && aArena.mCapacity >= aRequired )
        {
            return;
        }
        // Grow geometrically (at least double, at least the required size) so a
        // scene's meshes amortise to a handful of reallocations. 16 MiB start.
        constexpr VkDeviceSize kInitialCapacity{ 16u * 1024u * 1024u };
        VkDeviceSize new_capacity{ aArena.mCapacity ? aArena.mCapacity * 2 : kInitialCapacity };
        while ( new_capacity < aRequired )
        {
            new_capacity *= 2;
        }
        auto new_buffer = std::make_unique<VulkanBuffer> ( *this, new_capacity, aUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
        if ( aArena.mBuffer && aArena.mUsed > 0 )
        {
            // Copy the live contents into the larger buffer. Runs only at mesh
            // load; EndSingleTimeCommands waits for the copy to finish.
            VkCommandBuffer command_buffer = BeginSingleTimeCommands();
            VkBufferCopy copy_region{ 0, 0, aArena.mUsed };
            vkCmdCopyBuffer ( command_buffer, aArena.mBuffer->GetBuffer(), new_buffer->GetBuffer(), 1, &copy_region );
            EndSingleTimeCommands ( command_buffer );
        }
        // Retire the old buffer rather than destroying it: a frame that is still
        // recording may have bound it, and freeing it now would invalidate that
        // command buffer. Its data already lives in the new buffer.
        if ( aArena.mBuffer )
        {
            mRetiredGeometryBuffers.push_back ( std::move ( aArena.mBuffer ) );
        }
        aArena.mBuffer = std::move ( new_buffer );
        aArena.mCapacity = new_capacity;
    }

    VulkanRenderer::GeometryAllocation VulkanRenderer::RegisterMeshGeometry ( uint32_t aStride, const void* aVertexData,
            VkDeviceSize aVertexBytes, const uint32_t* aIndexData, uint32_t aIndexCount ) const
    {
        GeometryAllocation allocation{ 0, 0 };
        if ( aStride != 0 && aVertexBytes != 0 && aVertexData != nullptr )
        {
            // One arena per stride: mUsed stays a multiple of the stride (each
            // mesh contributes vertexCount*stride bytes), so base_vertex is exact.
            GeometryArena& arena = mGeometryVertexArenas[aStride];
            EnsureArenaCapacity ( arena, arena.mUsed + aVertexBytes,
                                  VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                  VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT );
            arena.mBuffer->WriteMemory ( arena.mUsed, aVertexBytes, aVertexData );
            allocation.mBaseVertex = static_cast<uint32_t> ( arena.mUsed / aStride );
            arena.mUsed += aVertexBytes;
        }
        if ( aIndexCount != 0 && aIndexData != nullptr )
        {
            const VkDeviceSize index_bytes{ static_cast<VkDeviceSize> ( aIndexCount ) * sizeof ( uint32_t ) };
            EnsureArenaCapacity ( mGeometryIndexArena, mGeometryIndexArena.mUsed + index_bytes,
                                  VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                  VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT );
            mGeometryIndexArena.mBuffer->WriteMemory ( mGeometryIndexArena.mUsed, index_bytes, aIndexData );
            allocation.mFirstIndex = static_cast<uint32_t> ( mGeometryIndexArena.mUsed / sizeof ( uint32_t ) );
            mGeometryIndexArena.mUsed += index_bytes;
        }
        return allocation;
    }

    const VkBuffer& VulkanRenderer::GetGeometryVertexBuffer ( uint32_t aStride ) const
    {
        return mGeometryVertexArenas.at ( aStride ).mBuffer->GetBuffer();
    }

    const VkBuffer& VulkanRenderer::GetGeometryIndexBuffer() const
    {
        return mGeometryIndexArena.mBuffer->GetBuffer();
    }

    void VulkanRenderer::FinalizeGeometry()
    {
        mGeometryVertexArenas.clear();
        mGeometryIndexArena.mBuffer.reset();
        mGeometryIndexArena.mUsed = 0;
        mGeometryIndexArena.mCapacity = 0;
        mRetiredGeometryBuffers.clear();
    }

    const VkDescriptorSetLayout& VulkanRenderer::GetDescriptorSetLayout ( const VkDescriptorSetLayoutCreateInfo& aDescriptorSetLayoutCreateInfo ) const
    {
        uint32_t key
        {
            crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.bindingCount ), sizeof ( uint32_t ),
                     crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.flags ), sizeof ( VkDescriptorSetLayoutCreateFlags ),
                              crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.sType ), sizeof ( VkStructureType ) ) ) )
        };

        for ( uint32_t i = 0; i < aDescriptorSetLayoutCreateInfo.bindingCount; ++i )
        {
            key =
                crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.pBindings[i].stageFlags ), sizeof ( VkShaderStageFlags ),
                         crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.pBindings[i].descriptorCount ), sizeof ( uint32_t ),
                                  crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.pBindings[i].descriptorType ), sizeof ( VkDescriptorType ),
                                           crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.pBindings[i].binding ), sizeof ( uint32_t ), key ) ) ) );
            // Immutable samplers are part of a layout's identity: two layouts
            // that differ only by them are not compatible, so they must not
            // share a cache entry.
            if ( aDescriptorSetLayoutCreateInfo.pBindings[i].pImmutableSamplers != nullptr )
            {
                for ( uint32_t j = 0; j < aDescriptorSetLayoutCreateInfo.pBindings[i].descriptorCount; ++j )
                {
                    key = crc32i ( reinterpret_cast<const char*> ( &aDescriptorSetLayoutCreateInfo.pBindings[i].pImmutableSamplers[j] ), sizeof ( VkSampler ), key );
                }
            }
        }

        auto lb = std::lower_bound ( mVkDescriptorSetLayouts.begin(), mVkDescriptorSetLayouts.end(), key,
                                     [] ( const std::tuple<size_t, VkDescriptorSetLayout>& a, size_t b )
        {
            return std::get<0> ( a ) < b;
        } );

        if ( lb != mVkDescriptorSetLayouts.end() && std::get<0> ( *lb ) == key )
        {
            return std::get<1> ( *lb );
        }
        VkDescriptorSetLayout descriptor_set_layout;
        if ( VkResult result = vkCreateDescriptorSetLayout ( mVkDevice, &aDescriptorSetLayoutCreateInfo, nullptr, &descriptor_set_layout ) )
        {
            std::ostringstream stream;
            stream << "DescriptorSet Layout creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
        lb = mVkDescriptorSetLayouts.insert ( lb, { {key}, {descriptor_set_layout} } );
        return std::get<1> ( *lb );
    }
#if 0
    const VkDescriptorSetLayout& VulkanRenderer::GetSamplerDescriptorSetLayout ( size_t aSamplerCount ) const
    {
        auto lb = std::lower_bound ( mVkDescriptorSetLayouts.begin(), mVkDescriptorSetLayouts.end(), aSamplerCount,
                                     [] ( const std::tuple<size_t, VkDescriptorSetLayout>&a, size_t b )
        {
            return std::get<0> ( a ) < b;
        } );
        if ( lb != mVkDescriptorSetLayouts.end() && std::get<0> ( *lb ) == aSamplerCount )
        {
            return std::get<1> ( *lb );
        }
        if ( aSamplerCount )
        {
            std::vector<VkDescriptorSetLayoutBinding> descriptor_set_layout_bindings;
            descriptor_set_layout_bindings.resize ( aSamplerCount );
            for ( uint32_t i = 0; i < aSamplerCount; ++i )
            {
                descriptor_set_layout_bindings[i].binding = i;
                descriptor_set_layout_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                // Descriptor Count is the count of elements in an array.
                descriptor_set_layout_bindings[i].descriptorCount = 1;
                descriptor_set_layout_bindings[i].stageFlags = VK_SHADER_STAGE_ALL;
                descriptor_set_layout_bindings[i].pImmutableSamplers = nullptr;
            }

            VkDescriptorSetLayoutCreateInfo descriptor_set_layout_create_info {};
            descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            descriptor_set_layout_create_info.pNext = nullptr;
            descriptor_set_layout_create_info.flags = 0;
            descriptor_set_layout_create_info.bindingCount = static_cast<uint32_t> ( descriptor_set_layout_bindings.size() );
            descriptor_set_layout_create_info.pBindings = descriptor_set_layout_bindings.data();
            lb = mVkDescriptorSetLayouts.insert ( lb, {{aSamplerCount}, {VK_NULL_HANDLE}} );
            if ( VkResult result = vkCreateDescriptorSetLayout ( mVkDevice, &descriptor_set_layout_create_info, nullptr,
                                   &std::get<1> ( *lb ) ) )
            {
                std::ostringstream stream;
                stream << "DescriptorSet Layout creation failed: ( " << GetVulkanResultString ( result ) << " )";
                throw std::runtime_error ( stream.str().c_str() );
            }
            return std::get<1> ( *lb );
        }
        std::cout << LogLevel::Error << "Sampler Count must be > 0" << std::endl;
        throw std::runtime_error ( "Sampler Count must be > 0" );
    }
#endif
    void VulkanRenderer::InitializeDescriptorSetLayout ( VkDescriptorSetLayout& aVkDescriptorSetLayout, VkDescriptorType aVkDescriptorType )
    {
        VkDescriptorSetLayoutBinding descriptor_set_layout_binding;
        descriptor_set_layout_binding.binding = 0;
        descriptor_set_layout_binding.descriptorType = aVkDescriptorType;
        /* We will bind just 1 UBO, descriptor count is the number of array elements, and we just use a single struct. */
        descriptor_set_layout_binding.descriptorCount = 1;
        descriptor_set_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        descriptor_set_layout_binding.pImmutableSamplers = nullptr;

        VkDescriptorSetLayoutCreateInfo descriptor_set_layout_create_info{};
        descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        descriptor_set_layout_create_info.pNext = nullptr;
        descriptor_set_layout_create_info.flags = 0;
        descriptor_set_layout_create_info.bindingCount = 1;
        descriptor_set_layout_create_info.pBindings = &descriptor_set_layout_binding;
        if ( VkResult result = vkCreateDescriptorSetLayout ( mVkDevice, &descriptor_set_layout_create_info, nullptr, &aVkDescriptorSetLayout ) )
        {
            std::ostringstream stream;
            stream << "DescriptorSet Layout creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
    }

    void VulkanRenderer::FinalizeDescriptorSetLayout ( VkDescriptorSetLayout& aVkDescriptorSetLayout )
    {
        if ( aVkDescriptorSetLayout != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorSetLayout ( mVkDevice, aVkDescriptorSetLayout, nullptr );
            aVkDescriptorSetLayout = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::AttachWindow ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it != mWindowStore.end() )
        {
            std::cout << LogLevel::Warning << " Window " << aWindowId << " Already Loaded at: " << __FUNCTION__ << std::endl;
            return;
        }
        mWindowStore.emplace ( aWindowId, VulkanWindow{*this, aWindowId} );
    }
    void VulkanRenderer::DetachWindow ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        mWindowStore.erase ( it );
    }

    void VulkanRenderer::SetProjectionMatrix ( void* aWindowId, const Matrix4x4& aMatrix )
    {
        if ( mDeviceLost )
        {
            return;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetProjectionMatrix ( aMatrix );
    }

    void VulkanRenderer::SetViewMatrix ( void* aWindowId, const Matrix4x4& aMatrix )
    {
        if ( mDeviceLost )
        {
            return;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetViewMatrix ( aMatrix );
    }

    void VulkanRenderer::SetLights ( void* aWindowId, std::span<const GpuLight> aLights )
    {
        if ( mDeviceLost )
        {
            return;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetLights ( FilterLightsByType ( aLights ) );
    }

    void VulkanRenderer::SetGlobals ( void* aWindowId, const GpuGlobals& aGlobals )
    {
        if ( mDeviceLost )
        {
            return;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetGlobals ( aGlobals );
    }

    void VulkanRenderer::SetEnvironmentMap ( void* aWindowId, const Texture* aEnvironmentMap )
    {
        if ( mDeviceLost )
        {
            return;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetEnvironmentMap ( aEnvironmentMap );
    }

    void VulkanRenderer::ResizeViewport ( void* aWindowId, int32_t aX, int32_t aY, uint32_t aWidth, uint32_t aHeight )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.ResizeViewport ( aX, aY, aWidth, aHeight );
    }

    void VulkanRenderer::BeginRender ( void* aWindowId, const Pipeline* aComputePipeline )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.BeginRender ( aComputePipeline );
    }
    bool VulkanRenderer::IsDeviceLost() const
    {
        return mDeviceLost;
    }

    void VulkanRenderer::NotifyDeviceLost()
    {
        if ( !mDeviceLost )
        {
            std::cout << LogLevel::Error << "Vulkan device lost (VK_ERROR_DEVICE_LOST)." << std::endl;
            // Query the fault info while the lost device still exists (recovery
            // destroys it next frame). Logs the faulting GPU address/type, which
            // attributes an out-of-bounds read/write or shader fault the plain
            // device-lost cannot.
            LogDeviceFaultInfo();
            // By default, HALT on the very first loss so the fault report above is
            // the last output and is not buried under repeated recovery attempts
            // (each re-enumerates the whole device and floods the log). This makes
            // the original GPU fault easy to capture. Set AEON_RECOVER_DEVICE_LOST=1
            // to instead attempt in-process recovery (useful for transient TDRs).
            const char* recover_env = std::getenv ( "AEON_RECOVER_DEVICE_LOST" );
            const bool recover = ( recover_env != nullptr ) && ( recover_env[0] != '\0' ) && ( recover_env[0] != '0' );
            if ( !recover )
            {
                std::cout << LogLevel::Error << "Halting on first device loss to preserve the GPU fault report above. "
                                                "Set AEON_RECOVER_DEVICE_LOST=1 to attempt recovery instead." << std::endl;
                std::cout.flush();
                std::cerr.flush();
                std::abort();
            }
        }
        mDeviceLost = true;
    }

    void VulkanRenderer::LogDeviceFaultInfo()
    {
        if ( mVkDevice == VK_NULL_HANDLE )
        {
            return;
        }
        if ( !mHasDeviceFault || mVkGetDeviceFaultInfoEXT == nullptr )
        {
            std::cout << LogLevel::Error << "==== GPU DEVICE FAULT REPORT ==== unavailable "
                                            "(VK_EXT_device_fault not enabled on this device)." << std::endl;
            return;
        }
        VkDeviceFaultCountsEXT counts{};
        counts.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT;
        if ( VkResult result = mVkGetDeviceFaultInfoEXT ( mVkDevice, &counts, nullptr ); result != VK_SUCCESS )
        {
            std::cout << LogLevel::Error << "==== GPU DEVICE FAULT REPORT ==== query for counts failed: "
                      << GetVulkanResultString ( result ) << std::endl;
            return;
        }
        std::vector<VkDeviceFaultAddressInfoEXT> address_infos ( counts.addressInfoCount );
        std::vector<VkDeviceFaultVendorInfoEXT> vendor_infos ( counts.vendorInfoCount );
        VkDeviceFaultInfoEXT info{};
        info.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT;
        info.pAddressInfos = address_infos.empty() ? nullptr : address_infos.data();
        info.pVendorInfos = vendor_infos.empty() ? nullptr : vendor_infos.data();
        // pVendorBinaryData is left null: the crash-dump binary is not collected.
        if ( VkResult result = mVkGetDeviceFaultInfoEXT ( mVkDevice, &counts, &info ); result != VK_SUCCESS )
        {
            std::cout << LogLevel::Error << "==== GPU DEVICE FAULT REPORT ==== query failed: "
                      << GetVulkanResultString ( result ) << std::endl;
            return;
        }
        auto address_type_name = [] ( VkDeviceFaultAddressTypeEXT aType ) -> const char*
        {
            switch ( aType )
            {
            case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT:
                return "READ_INVALID";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT:
                return "WRITE_INVALID";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT:
                return "EXECUTE_INVALID";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT:
                return "INSTRUCTION_POINTER_UNKNOWN";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT:
                return "INSTRUCTION_POINTER_INVALID";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT:
                return "INSTRUCTION_POINTER_FAULT";
            default:
                return "NONE";
            }
        };
        std::cout << LogLevel::Error << "==== GPU DEVICE FAULT REPORT ==== " << info.description
                  << " (" << counts.addressInfoCount << " address, " << counts.vendorInfoCount << " vendor)" << std::endl;
        for ( uint32_t i = 0; i < counts.addressInfoCount; ++i )
        {
            const VkDeviceFaultAddressInfoEXT& a = address_infos[i];
            std::cout << LogLevel::Error << "  address[" << i << "] " << address_type_name ( a.addressType )
                      << " reportedAddress=0x" << std::hex << a.reportedAddress
                      << " precision=0x" << a.addressPrecision << std::dec << std::endl;
        }
        for ( uint32_t i = 0; i < counts.vendorInfoCount; ++i )
        {
            const VkDeviceFaultVendorInfoEXT& v = vendor_infos[i];
            std::cout << LogLevel::Error << "  vendor[" << i << "] " << v.description
                      << " faultCode=0x" << std::hex << v.vendorFaultCode
                      << " faultData=0x" << v.vendorFaultData << std::dec << std::endl;
        }
    }

    bool VulkanRenderer::RecoverFromDeviceLost()
    {
        std::cout << LogLevel::Warning << "Attempting to recover from VK_ERROR_DEVICE_LOST..." << std::endl;

        // Best effort: drain the lost device before tearing it down. These calls
        // typically return VK_ERROR_DEVICE_LOST themselves; the return is ignored
        // because destroying objects on a lost device is valid and is exactly
        // what follows. (Per-window Finalize also issues its own idle waits.)
        if ( mVkQueue != VK_NULL_HANDLE )
        {
            vkQueueWaitIdle ( mVkQueue );
        }

        // Preserve the native window handles so the windows can be recreated
        // against the same surfaces once the device is rebuilt.
        std::vector<void*> window_ids;
        window_ids.reserve ( mWindowStore.size() );
        for ( const auto& window : mWindowStore )
        {
            window_ids.emplace_back ( window.first );
        }

        // Tear down every device-scoped object in the same order as the
        // destructor, but stop before the debug messenger and instance: those
        // are instance-scoped and survive a logical-device loss, as does the
        // physical device. The resource stores are cleared rather than reloaded
        // here -- meshes, pipelines, materials and textures reload lazily on
        // next use through the Get*/Load* paths, so only the eagerly created
        // state (device, bindless, pools, windows, overlay, fallback textures)
        // is rebuilt explicitly below.
        FinalizeOverlay();
        mWindowStore.clear();
        // Materials must be cleared before textures: a material's destructor
        // releases its bindless sampler-image descriptors, which reference the
        // textures' image views. Clearing textures first would destroy those
        // views while the descriptors still point at them (mirrors ~VulkanRenderer).
        mMaterialStore.clear();
        mTextureStore.clear();
        mPipelineStore.clear();
        mMeshPipelineStore.clear();
        mMeshStore.clear();
        FinalizeGeometry();
        for ( auto& i : mVkDescriptorSetLayouts )
        {
            vkDestroyDescriptorSetLayout ( mVkDevice, std::get<1> ( i ), nullptr );
        }
        mVkDescriptorSetLayouts.clear();
        FinalizeBindless();
        FinalizeCommandPools();
        FinalizeDevice();
        // FinalizeDevice destroys the device but leaves the (now stale) queue
        // handle; null it so a failed rebuild cannot make the destructor wait on
        // a dead queue. InitializeDevice repopulates it on success.
        mVkQueue = VK_NULL_HANDLE;

        // The bindless texture/material slot bookkeeping and the shared geometry
        // pool are rebuilt empty, so reset the allocators to match the cleared
        // stores. The cached bound pipeline pointed into the destroyed store.
        mBindlessTextureHighWater = 0;
        mBindlessTextureFreeSlots.clear();
        mBindlessMaterialHighWater = 0;
        mBindlessMaterialFreeSlots.clear();
        mBoundPipeline = nullptr;

        try
        {
            InitializeDevice();
            InitializeBindless();
            InitializeCommandPools();
            for ( void * window_id : window_ids )
            {
                AttachWindow ( window_id );
            }
            InitializeOverlay();
            // Reload the material sampler fallback textures: the constructor
            // loads them eagerly (GetDefaultTextureDescriptorImageInfo throws if
            // they are missing) and nothing reloads them lazily.
            for ( size_t i = 0; i < kMaterialSamplerSlots.size(); ++i )
            {
                ResourceId fallback{ "Texture"_crc32, kMaterialSamplerSlots[i].fallback_path };
                mMaterialSamplerFallbacks[i] = fallback.Get<Texture>();
                LoadTexture ( *mMaterialSamplerFallbacks[i] );
            }
            mDefaultTexture = mMaterialSamplerFallbacks[0];
        }
        catch ( const std::exception& e )
        {
            // A permanent failure (e.g. the GPU was physically removed) leaves
            // the renderer device-lost; the frame loop keeps skipping frames and
            // retrying, which recovers cleanly once a transient reset completes.
            std::cout << LogLevel::Error << "Device-lost recovery failed: " << e.what()
                      << " -- will retry next frame." << std::endl;
            return false;
        }

        mDeviceLost = false;
        std::cout << LogLevel::Info << "Recovered from VK_ERROR_DEVICE_LOST." << std::endl;
        return true;
    }

    void VulkanRenderer::BeginFrame ( void* aWindowId )
    {
        // A lost device is rebuilt here, at a frame boundary where nothing is
        // being recorded. If recovery fails this frame is skipped and retried on
        // the next; IsDeviceLost keeps RenderScene and the other per-frame
        // entry points from touching the (still absent) device meanwhile.
        if ( mDeviceLost )
        {
            // A hard GPU hang never lets vkCreateDevice succeed again in-process
            // (amdvlk returns VK_ERROR_DEVICE_LOST/UNKNOWN indefinitely). Stop
            // after a few tries so the log is not flooded with a full device
            // re-enumeration every second; the app keeps running but renders
            // nothing until restarted.
            if ( mRecoveryFailures >= kMaxRecoveryFailures )
            {
                return;
            }
            // Back off between failed attempts: a GPU reset (TDR) can leave
            // vkCreateDevice returning VK_ERROR_DEVICE_LOST for a while, so
            // retrying every frame just spins uselessly and floods the log.
            if ( std::chrono::steady_clock::now() < mNextRecoveryAttempt )
            {
                return;
            }
            if ( !RecoverFromDeviceLost() )
            {
                ++mRecoveryFailures;
                mNextRecoveryAttempt = std::chrono::steady_clock::now() + std::chrono::milliseconds ( 1000 );
                if ( mRecoveryFailures >= kMaxRecoveryFailures )
                {
                    std::cout << LogLevel::Error << "Device could not be recovered after " << kMaxRecoveryFailures
                              << " attempts; giving up (the GPU is likely hung -- see the device-fault report above). "
                       "Restart the application." << std::endl;
                }
                return;
            }
            // Recovered: reset the failure budget for any future loss.
            mRecoveryFailures = 0;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.BeginFrame();
    }
    void VulkanRenderer::BeginRenderPass ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.BeginRenderPass();
    }
    void VulkanRenderer::EndDepthPrePass ( void* aWindowId, const Pipeline* aComputePipeline )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.EndDepthPrePass ( aComputePipeline );
    }
    void VulkanRenderer::BeginShadowPass ( void* aWindowId, const Matrix4x4& aLightViewProjection )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.BeginShadowPass ( aLightViewProjection );
    }
    void VulkanRenderer::EndShadowPass ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.EndShadowPass();
    }
    void VulkanRenderer::SetSpotShadowParams ( void* aWindowId, const GpuSpotShadowParams& aSpotShadowParams )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetSpotShadowParams ( aSpotShadowParams );
    }
    void VulkanRenderer::BeginSpotShadowPass ( void* aWindowId, uint32_t aSlot, const Matrix4x4& aLightViewProjection )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.BeginSpotShadowPass ( aSlot, aLightViewProjection );
    }
    void VulkanRenderer::EndSpotShadowPass ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.EndSpotShadowPass();
    }
    void VulkanRenderer::SetPointShadowParams ( void* aWindowId, const GpuPointShadowParams& aPointShadowParams )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.SetPointShadowParams ( aPointShadowParams );
    }
    void VulkanRenderer::BeginPointShadowPass ( void* aWindowId, uint32_t aCaster )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.BeginPointShadowPass ( aCaster );
    }
    void VulkanRenderer::EndPointShadowPass ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.EndPointShadowPass();
    }
    void VulkanRenderer::EndRender ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.EndRender();
    }
    void VulkanRenderer::Finish ( void* aWindowId )
    {
        // Block until every submission is complete so the caller can safely map
        // GPU-written buffers or capture the surface. With multiple frames in
        // flight BeginFrame only waits on its own slot's fence, so this explicit
        // drain is what guarantees a correct CPU read-back.
        if ( mWindowStore.find ( aWindowId ) == mWindowStore.end() )
        {
            return;
        }
        if ( VkResult result = vkDeviceWaitIdle ( mVkDevice ) )
        {
            std::cout << LogLevel::Error << "vkDeviceWaitIdle failed in Finish: " << GetVulkanResultString ( result ) << std::endl;
        }
    }
    bool VulkanRenderer::ReadPixels ( void* aWindowId, Texture& aTexture ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return false;
        }
        return it->second.ReadPixels ( aTexture );
    }
    void VulkanRenderer::RequestCapture ( void* aWindowId )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.RequestCapture();
    }
    void VulkanRenderer::SubmitRenderQueue ( void* aWindowId, const Scene& aScene, RenderPass aRenderPass )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        VulkanWindow& window = it->second;
        const std::vector<RenderItem>& queue = aScene.GetRenderQueue();
        const size_t count = queue.size();
        // A "poolable" item is a weightless, indexed static mesh living in the
        // shared geometry pool; poolable items sharing a pipeline draw together.
        auto poolable = [this] ( const RenderItem & aItem ) -> bool
        {
            return aItem.mSkinnedVertices == nullptr &&
            aItem.mMesh->GetIndexCount() != 0 &&
            GetVulkanMesh ( *aItem.mMesh )->IsPooled();
        };

        if ( aRenderPass == RenderPass::Shading )
        {
            const auto can_gpu_batch = [&poolable] ( const RenderItem & aItem )
            {
                return !aItem.mPipeline->UsesMaterialUniform() && poolable ( aItem );
            };
            // GPU-driven shading: frustum-cull each pooled pipeline group on the
            // GPU (outside any render pass), then begin the shading pass and draw
            // the compacted commands with vkCmdDrawIndexedIndirectCount. Skinned /
            // private / non-indexed items draw individually afterwards.
            size_t i = 0;
            while ( i < count )
            {
                if ( !can_gpu_batch ( queue[i] ) )
                {
                    ++i;
                    continue;
                }
                const RenderItem& head = queue[i];
                // The batch is drawn with one vertex-buffer binding taken from
                // the representative mesh, and the geometry pool is per-stride,
                // so a run must not span strides: the other arena's meshes would
                // be fetched from the wrong buffer at a base vertex that only
                // indexes their own.
                const size_t head_stride = head.mMesh->GetStride();
                size_t j = i + 1;
                while ( j < count && queue[j].mPipeline == head.mPipeline && can_gpu_batch ( queue[j] ) &&
                        queue[j].mMesh->GetStride() == head_stride )
                {
                    ++j;
                }
                mCullInstances.clear();
                mCullInstances.reserve ( j - i );
                for ( size_t k = i; k < j; ++k )
                {
                    const RenderItem& item = queue[k];
                    const VulkanMesh* vulkan_mesh = GetVulkanMesh ( *item.mMesh );
                    const AABB& aabb = item.mMesh->GetAABB();
                    const Vector3& center = aabb.GetCenter();
                    const Vector3& radii = aabb.GetRadii();
                    GpuCullInstance instance{};
                    instance.mModel = item.mTransform;
                    instance.mCenter[0] = center.GetX();
                    instance.mCenter[1] = center.GetY();
                    instance.mCenter[2] = center.GetZ();
                    instance.mRadii[0] = radii.GetX();
                    instance.mRadii[1] = radii.GetY();
                    instance.mRadii[2] = radii.GetZ();
                    instance.mDraw[0] = item.mMesh->GetIndexCount();
                    instance.mDraw[1] = vulkan_mesh->GetFirstIndex();
                    instance.mDraw[2] = vulkan_mesh->GetBaseVertex();
                    instance.mDraw[3] = item.mMaterial ? GetVulkanMaterial ( *item.mMaterial )->GetBindlessMaterialIndex() : 0u;
                    mCullInstances.push_back ( instance );
                }
                window.CullShadingBatch ( *head.mPipeline, *head.mMesh, mCullInstances );
                i = j;
            }
            window.BarrierComputeToIndirect();
            window.BeginShadingRenderPass();
            window.DrawCulledShadingBatches();
            for ( size_t k = 0; k < count; ++k )
            {
                const RenderItem& item = queue[k];
                if ( can_gpu_batch ( item ) )
                {
                    continue;
                }
                window.Render ( item.mTransform, *item.mMesh, *item.mPipeline, item.mMaterial,
                                Topology::TRIANGLE_LIST, 0, 0xffffffff, 1, 0, item.mSkinnedVertices, aRenderPass );
            }
            return;
        }

        // Shadow / depth passes: CPU-built indirect multi-draw for pooled groups
        // plus individual draws for skinned / private / non-indexed items. The
        // queue is sorted by (pipeline, material, mesh) so poolable runs -- and
        // within them each mesh's instances -- are contiguous.
        size_t i = 0;
        while ( i < count )
        {
            const RenderItem& head = queue[i];
            if ( !poolable ( head ) )
            {
                window.Render ( head.mTransform, *head.mMesh, *head.mPipeline, head.mMaterial,
                                Topology::TRIANGLE_LIST, 0, 0xffffffff, 1, 0, head.mSkinnedVertices, aRenderPass );
                ++i;
                continue;
            }
            // One vertex-buffer binding serves the whole run, and the geometry
            // pool is per-stride, so a run must not span strides.
            const size_t head_stride = head.mMesh->GetStride();
            size_t j = i + 1;
            while ( j < count && queue[j].mPipeline == head.mPipeline && poolable ( queue[j] ) &&
                    queue[j].mMesh->GetStride() == head_stride )
            {
                ++j;
            }
            mInstanceTransforms.clear();
            mSuperBatchMeshes.clear();
            mSuperBatchMaterials.clear();
            for ( size_t k = i; k < j; ++k )
            {
                mInstanceTransforms.push_back ( queue[k].mTransform );
                mSuperBatchMeshes.push_back ( queue[k].mMesh );
                mSuperBatchMaterials.push_back ( queue[k].mMaterial );
            }
            window.RenderMultiBatch ( *head.mPipeline, mInstanceTransforms, mSuperBatchMeshes, mSuperBatchMaterials, aRenderPass );
            i = j;
        }
    }
    bool VulkanRenderer::IsValidWindow ( void* aWindowId ) const
    {
        return mWindowStore.find ( aWindowId ) != mWindowStore.end();
    }
    void VulkanRenderer::Render ( void* aWindowId,
                                  const Matrix4x4& aModelMatrix,
                                  const Mesh& aMesh,
                                  const Pipeline& aPipeline,
                                  const Material* aMaterial,
                                  Topology aTopology,
                                  uint32_t aVertexStart,
                                  uint32_t aVertexCount,
                                  uint32_t aInstanceCount,
                                  uint32_t aFirstInstance,
                                  const BufferAccessor* aSkinnedVertices,
                                  RenderPass aRenderPass ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.Render ( aModelMatrix, aMesh, aPipeline, aMaterial, aTopology, aVertexStart, aVertexCount, aInstanceCount, aFirstInstance, aSkinnedVertices, aRenderPass );
    }

    void VulkanRenderer::RenderInstanced ( void* aWindowId,
                                           std::span<const Matrix4x4> aModelMatrices,
                                           const Mesh& aMesh,
                                           const Pipeline& aPipeline,
                                           const Material* aMaterial,
                                           Topology aTopology,
                                           uint32_t aVertexStart,
                                           uint32_t aVertexCount,
                                           RenderPass aRenderPass )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.RenderInstanced ( aModelMatrices, aMesh, aPipeline, aMaterial, aTopology, aVertexStart, aVertexCount, aRenderPass );
    }

    void VulkanRenderer::Dispatch ( void* aWindowId,
                                    const Pipeline& aPipeline,
                                    uint32_t aGroupCountX,
                                    uint32_t aGroupCountY,
                                    uint32_t aGroupCountZ,
                                    std::span<const StorageBufferBinding> aStorageBuffers,
                                    uint32_t aComputeStageIndex ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.Dispatch ( aPipeline, aGroupCountX, aGroupCountY, aGroupCountZ, aStorageBuffers, aComputeStageIndex );
    }

    void VulkanRenderer::Skin ( void* aWindowId,
                                const Pipeline& aSkinningPipeline,
                                const Mesh& aMesh,
                                const BufferAccessor& aSkinningMatrices,
                                const BufferAccessor& aSkinnedVertices ) const
    {
        if ( mDeviceLost )
        {
            return;
        }
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.Skin ( aSkinningPipeline, aMesh, aSkinningMatrices, aSkinnedVertices );
    }

    void VulkanRenderer::Barrier ( void* aWindowId ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        it->second.Barrier();
    }

    const Frustum& VulkanRenderer::GetFrustum ( void* aWindowId ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            std::cout << LogLevel::Error << "Unknown Window Id." << std::endl;
            throw std::runtime_error ( "Unknown Window Id." );
        }
        return it->second.GetFrustum();
    }

    const Matrix4x4& VulkanRenderer::GetProjectionMatrix ( void* aWindowId ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            std::cout << LogLevel::Error << "Unknown Window Id." << std::endl;
            throw std::runtime_error ( "Unknown Window Id." );
        }
        return it->second.GetProjectionMatrix();
    }

    const BufferAccessor* VulkanRenderer::GetFrameLightGrid ( void* aWindowId ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return nullptr;
        }
        return &it->second.GetFrameLightGrid();
    }

    const BufferAccessor* VulkanRenderer::GetFrameClusterActive ( void* aWindowId ) const
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return nullptr;
        }
        return &it->second.GetFrameClusterActive();
    }

    BufferAccessor VulkanRenderer::AllocateSingleFrameUniformMemory ( void* aWindowId, size_t aSize )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            std::cout << LogLevel::Error << "Unknown Window Id." << std::endl;
            throw std::runtime_error ( "Unknown Window Id." );
        }
        return it->second.AllocateSingleFrameUniformMemory ( aSize );
    }

    BufferAccessor VulkanRenderer::AllocateSingleFrameStorageMemory ( void* aWindowId, size_t aSize )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            std::cout << LogLevel::Error << "Unknown Window Id." << std::endl;
            throw std::runtime_error ( "Unknown Window Id." );
        }
        return it->second.AllocateSingleFrameStorageMemory ( aSize );
    }

    void VulkanRenderer::SetClearColor ( void* aWindowId, float R, float G, float B, float A )
    {
        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }
        ///@todo finish this
        //it->second.SetClearColor ( R, G, B, A );
    }

    static const char overlay_vertex_shader_code[] =
        R"(#version 450
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec2 aTexCoords;

layout (location = 0) out vec2 TexCoords;

void main()
{
    gl_Position = vec4(aPos.x, aPos.y, 0.0, 1.0);
    TexCoords = aTexCoords;
}
)";

    static const char overlay_fragment_shader_code[] =
        R"(#version 450
layout (location = 0) in vec2 TexCoords;

layout (location = 0) out vec4 FragColor;

layout (set = 0, binding = 0) uniform sampler2D OverlayTexture;

void main()
{
    FragColor = texture(OverlayTexture, TexCoords);
}
)";

    // Fullscreen quad as a triangle strip: (TL, BL, TR) + (BL, TR, BR). A fan
    // would be the natural fit but MoltenVK reports triangleFans as unsupported
    // (VkPhysicalDevicePortabilitySubsetFeaturesKHR::triangleFans), and strips
    // are universally available. Rasterization culls nothing, so the winding
    // flip between the two strip triangles is irrelevant.
    static const float overlay_vertices[] =
        {
            // positions   // texCoords
            -1.0f,  1.0f,  0.0f, 1.0f,
            -1.0f, -1.0f,  0.0f, 0.0f,
            1.0f,  1.0f,  1.0f, 1.0f,
            1.0f, -1.0f,  1.0f, 0.0f
        };

    void VulkanRenderer::InitializeOverlay()
    {
        // Compile shaders to SPIR-V
        CompilerLinker compiler_linker;
        compiler_linker.AddShaderSource ( EShLangVertex, overlay_vertex_shader_code );
        compiler_linker.AddShaderSource ( EShLangFragment, overlay_fragment_shader_code );
        if ( CompilerLinker::FailCode result = compiler_linker.CompileAndLink() )
        {
            std::ostringstream stream;
            stream << "Overlay shader " << ( ( result == CompilerLinker::EFailCompile ) ? "compilation" : "linking" )
                   << " failed:" << std::endl << compiler_linker.GetLog();
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        const auto& vert_spirv = compiler_linker.GetSpirV ( EShLangVertex );
        const auto& frag_spirv = compiler_linker.GetSpirV ( EShLangFragment );

        VkShaderModule vert_module{ VK_NULL_HANDLE };
        VkShaderModule frag_module{ VK_NULL_HANDLE };

        VkShaderModuleCreateInfo shader_module_create_info{};
        shader_module_create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        shader_module_create_info.codeSize = vert_spirv.size() * sizeof ( uint32_t );
        shader_module_create_info.pCode = vert_spirv.data();
        if ( VkResult result = vkCreateShaderModule ( mVkDevice, &shader_module_create_info, nullptr, &vert_module ) )
        {
            std::ostringstream stream;
            stream << "Overlay vertex shader module creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        shader_module_create_info.codeSize = frag_spirv.size() * sizeof ( uint32_t );
        shader_module_create_info.pCode = frag_spirv.data();
        if ( VkResult result = vkCreateShaderModule ( mVkDevice, &shader_module_create_info, nullptr, &frag_module ) )
        {
            vkDestroyShaderModule ( mVkDevice, vert_module, nullptr );
            std::ostringstream stream;
            stream << "Overlay fragment shader module creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        // Create sampler
        VkSamplerCreateInfo sampler_create_info{};
        sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_create_info.magFilter = VK_FILTER_NEAREST;
        sampler_create_info.minFilter = VK_FILTER_NEAREST;
        sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.maxLod = 1.0f;
        sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        if ( VkResult result = vkCreateSampler ( mVkDevice, &sampler_create_info, nullptr, &mOverlaySampler ) )
        {
            vkDestroyShaderModule ( mVkDevice, vert_module, nullptr );
            vkDestroyShaderModule ( mVkDevice, frag_module, nullptr );
            std::ostringstream stream;
            stream << "Overlay sampler creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        // Create descriptor set layout (one combined image sampler)
        VkDescriptorSetLayoutBinding binding{};
        binding.binding = 0;
        binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutCreateInfo descriptor_set_layout_create_info{};
        descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        descriptor_set_layout_create_info.bindingCount = 1;
        descriptor_set_layout_create_info.pBindings = &binding;
        if ( VkResult result = vkCreateDescriptorSetLayout ( mVkDevice, &descriptor_set_layout_create_info, nullptr, &mOverlayDescriptorSetLayout ) )
        {
            vkDestroyShaderModule ( mVkDevice, vert_module, nullptr );
            vkDestroyShaderModule ( mVkDevice, frag_module, nullptr );
            std::ostringstream stream;
            stream << "Overlay descriptor set layout creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        // Create pipeline layout
        VkPipelineLayoutCreateInfo pipeline_layout_create_info{};
        pipeline_layout_create_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipeline_layout_create_info.setLayoutCount = 1;
        pipeline_layout_create_info.pSetLayouts = &mOverlayDescriptorSetLayout;
        if ( VkResult result = vkCreatePipelineLayout ( mVkDevice, &pipeline_layout_create_info, nullptr, &mOverlayPipelineLayout ) )
        {
            vkDestroyShaderModule ( mVkDevice, vert_module, nullptr );
            vkDestroyShaderModule ( mVkDevice, frag_module, nullptr );
            std::ostringstream stream;
            stream << "Overlay pipeline layout creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        // Shader stages
        std::array<VkPipelineShaderStageCreateInfo, 2> shader_stages{};
        shader_stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        shader_stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        shader_stages[0].module = vert_module;
        shader_stages[0].pName = "main";
        shader_stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        shader_stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        shader_stages[1].module = frag_module;
        shader_stages[1].pName = "main";

        // Vertex input: 2 floats position + 2 floats texcoord
        VkVertexInputBindingDescription vertex_binding{};
        vertex_binding.binding = 0;
        vertex_binding.stride = 4 * sizeof ( float );
        vertex_binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        std::array<VkVertexInputAttributeDescription, 2> vertex_attributes{};
        vertex_attributes[0].location = 0;
        vertex_attributes[0].binding = 0;
        vertex_attributes[0].format = VK_FORMAT_R32G32_SFLOAT;
        vertex_attributes[0].offset = 0;
        vertex_attributes[1].location = 1;
        vertex_attributes[1].binding = 0;
        vertex_attributes[1].format = VK_FORMAT_R32G32_SFLOAT;
        vertex_attributes[1].offset = 2 * sizeof ( float );

        VkPipelineVertexInputStateCreateInfo vertex_input_state{};
        vertex_input_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex_input_state.vertexBindingDescriptionCount = 1;
        vertex_input_state.pVertexBindingDescriptions = &vertex_binding;
        vertex_input_state.vertexAttributeDescriptionCount = static_cast<uint32_t> ( vertex_attributes.size() );
        vertex_input_state.pVertexAttributeDescriptions = vertex_attributes.data();

        VkPipelineInputAssemblyStateCreateInfo input_assembly{};
        input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;

        VkPipelineViewportStateCreateInfo viewport_state{};
        viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport_state.viewportCount = 1;
        viewport_state.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterization{};
        rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterization.polygonMode = VK_POLYGON_MODE_FILL;
        rasterization.cullMode = VK_CULL_MODE_NONE;
        rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterization.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisample{};
        multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depth_stencil{};
        depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth_stencil.depthTestEnable = VK_FALSE;
        depth_stencil.depthWriteEnable = VK_FALSE;

        // The overlay is composited in the window's main render pass, whose
        // subpass has one HDR colour attachment plus the deferred-specular
        // G-buffer attachments (3 colour attachments total). Vulkan requires a
        // graphics pipeline's colour blend state to declare exactly as many
        // attachments as the subpass it targets
        // (VUID-VkGraphicsPipelineCreateInfo-renderPass-07609). The overlay is a
        // 2D composite over the HDR colour only: attachment 0 alpha-blends the
        // UI, while the G-buffer attachments are masked off (colorWriteMask 0)
        // so the overlay never overwrites the normals/specular a later pass reads.
        constexpr uint32_t main_pass_color_attachment_count = 3;
        std::array<VkPipelineColorBlendAttachmentState, main_pass_color_attachment_count> blend_attachments{};
        blend_attachments[0].blendEnable = VK_TRUE;
        blend_attachments[0].srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend_attachments[0].dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_attachments[0].colorBlendOp = VK_BLEND_OP_ADD;
        blend_attachments[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachments[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blend_attachments[0].alphaBlendOp = VK_BLEND_OP_ADD;
        blend_attachments[0].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        for ( uint32_t a = 1; a < main_pass_color_attachment_count; ++a )
        {
            blend_attachments[a].blendEnable = VK_FALSE;
            blend_attachments[a].colorWriteMask = 0;
        }

        VkPipelineColorBlendStateCreateInfo color_blend{};
        color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        color_blend.attachmentCount = static_cast<uint32_t> ( blend_attachments.size() );
        color_blend.pAttachments = blend_attachments.data();

        std::array<VkDynamicState, 2> dynamic_states{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamic_state{};
        dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic_state.dynamicStateCount = static_cast<uint32_t> ( dynamic_states.size() );
        dynamic_state.pDynamicStates = dynamic_states.data();

        VkGraphicsPipelineCreateInfo pipeline_create_info{};
        pipeline_create_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipeline_create_info.stageCount = static_cast<uint32_t> ( shader_stages.size() );
        pipeline_create_info.pStages = shader_stages.data();
        pipeline_create_info.pVertexInputState = &vertex_input_state;
        pipeline_create_info.pInputAssemblyState = &input_assembly;
        pipeline_create_info.pViewportState = &viewport_state;
        pipeline_create_info.pRasterizationState = &rasterization;
        pipeline_create_info.pMultisampleState = &multisample;
        pipeline_create_info.pDepthStencilState = &depth_stencil;
        pipeline_create_info.pColorBlendState = &color_blend;
        pipeline_create_info.pDynamicState = &dynamic_state;
        pipeline_create_info.layout = mOverlayPipelineLayout;
        pipeline_create_info.renderPass = GetRenderPass();
        pipeline_create_info.subpass = 0;

        if ( VkResult result = vkCreateGraphicsPipelines ( mVkDevice, VK_NULL_HANDLE, 1, &pipeline_create_info, nullptr, &mOverlayPipeline ) )
        {
            vkDestroyShaderModule ( mVkDevice, vert_module, nullptr );
            vkDestroyShaderModule ( mVkDevice, frag_module, nullptr );
            std::ostringstream stream;
            stream << "Overlay pipeline creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        vkDestroyShaderModule ( mVkDevice, vert_module, nullptr );
        vkDestroyShaderModule ( mVkDevice, frag_module, nullptr );

        // Create vertex buffer
        VkBufferCreateInfo buffer_create_info{};
        buffer_create_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_create_info.size = sizeof ( overlay_vertices );
        buffer_create_info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        buffer_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if ( VkResult result = vkCreateBuffer ( mVkDevice, &buffer_create_info, nullptr, &mOverlayVertexBuffer ) )
        {
            std::ostringstream stream;
            stream << "Overlay vertex buffer creation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }

        VkMemoryRequirements mem_reqs{};
        vkGetBufferMemoryRequirements ( mVkDevice, mOverlayVertexBuffer, &mem_reqs );
        VkMemoryAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = mem_reqs.size;
        alloc_info.memoryTypeIndex = FindMemoryTypeIndex ( mem_reqs.memoryTypeBits,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
        if ( VkResult result = vkAllocateMemory ( mVkDevice, &alloc_info, nullptr, &mOverlayVertexBufferMemory ) )
        {
            std::ostringstream stream;
            stream << "Overlay vertex buffer memory allocation failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str();
            throw std::runtime_error ( stream.str().c_str() );
        }
        vkBindBufferMemory ( mVkDevice, mOverlayVertexBuffer, mOverlayVertexBufferMemory, 0 );

        void* mapped = nullptr;
        vkMapMemory ( mVkDevice, mOverlayVertexBufferMemory, 0, sizeof ( overlay_vertices ), 0, &mapped );
        memcpy ( mapped, overlay_vertices, sizeof ( overlay_vertices ) );
        vkUnmapMemory ( mVkDevice, mOverlayVertexBufferMemory );
    }

    void VulkanRenderer::FinalizeOverlay()
    {
        if ( mVkDevice == VK_NULL_HANDLE )
        {
            return;
        }
        for ( auto& [window_id, cache] : mOverlayTextureCache )
        {
            ( void ) window_id;
            if ( cache.stagingBuffer != VK_NULL_HANDLE )
            {
                vkDestroyBuffer ( mVkDevice, cache.stagingBuffer, nullptr );
            }
            if ( cache.stagingMemory != VK_NULL_HANDLE )
            {
                vkFreeMemory ( mVkDevice, cache.stagingMemory, nullptr );
            }
            if ( cache.descriptorPool != VK_NULL_HANDLE )
            {
                vkDestroyDescriptorPool ( mVkDevice, cache.descriptorPool, nullptr );
            }
            if ( cache.imageView != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( mVkDevice, cache.imageView, nullptr );
            }
            if ( cache.image != VK_NULL_HANDLE )
            {
                vkDestroyImage ( mVkDevice, cache.image, nullptr );
            }
            if ( cache.memory != VK_NULL_HANDLE )
            {
                vkFreeMemory ( mVkDevice, cache.memory, nullptr );
            }
        }
        mOverlayTextureCache.clear();
        if ( mOverlayVertexBuffer != VK_NULL_HANDLE )
        {
            vkDestroyBuffer ( mVkDevice, mOverlayVertexBuffer, nullptr );
            mOverlayVertexBuffer = VK_NULL_HANDLE;
        }
        if ( mOverlayVertexBufferMemory != VK_NULL_HANDLE )
        {
            vkFreeMemory ( mVkDevice, mOverlayVertexBufferMemory, nullptr );
            mOverlayVertexBufferMemory = VK_NULL_HANDLE;
        }
        if ( mOverlayPipeline != VK_NULL_HANDLE )
        {
            vkDestroyPipeline ( mVkDevice, mOverlayPipeline, nullptr );
            mOverlayPipeline = VK_NULL_HANDLE;
        }
        if ( mOverlayPipelineLayout != VK_NULL_HANDLE )
        {
            vkDestroyPipelineLayout ( mVkDevice, mOverlayPipelineLayout, nullptr );
            mOverlayPipelineLayout = VK_NULL_HANDLE;
        }
        if ( mOverlayDescriptorSetLayout != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorSetLayout ( mVkDevice, mOverlayDescriptorSetLayout, nullptr );
            mOverlayDescriptorSetLayout = VK_NULL_HANDLE;
        }
        if ( mOverlaySampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( mVkDevice, mOverlaySampler, nullptr );
            mOverlaySampler = VK_NULL_HANDLE;
        }
    }

    void VulkanRenderer::RenderOverlay ( void* aWindowId, const GuiOverlay& aGuiOverlay )
    {
        const uint8_t* pixels = aGuiOverlay.GetPixels();
        const uint32_t width = aGuiOverlay.GetWidth();
        const uint32_t height = aGuiOverlay.GetHeight();
        if ( !pixels || !width || !height )
        {
            return;
        }

        auto it = mWindowStore.find ( aWindowId );
        if ( it == mWindowStore.end() )
        {
            return;
        }

        auto& cache = mOverlayTextureCache[aWindowId];
        const VkDeviceSize image_size = static_cast<VkDeviceSize> ( width ) * height * 4;

        // Recreate texture resources if size changed
        if ( cache.width != width || cache.height != height )
        {
            vkQueueWaitIdle ( mVkQueue );

            // Clean up old resources
            if ( cache.stagingBuffer != VK_NULL_HANDLE )
            {
                vkDestroyBuffer ( mVkDevice, cache.stagingBuffer, nullptr );
                cache.stagingBuffer = VK_NULL_HANDLE;
            }
            if ( cache.stagingMemory != VK_NULL_HANDLE )
            {
                vkFreeMemory ( mVkDevice, cache.stagingMemory, nullptr );
                cache.stagingMemory = VK_NULL_HANDLE;
            }
            if ( cache.descriptorPool != VK_NULL_HANDLE )
            {
                vkDestroyDescriptorPool ( mVkDevice, cache.descriptorPool, nullptr );
                cache.descriptorPool = VK_NULL_HANDLE;
                cache.descriptorSet = VK_NULL_HANDLE;
            }
            if ( cache.imageView != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( mVkDevice, cache.imageView, nullptr );
                cache.imageView = VK_NULL_HANDLE;
            }
            if ( cache.image != VK_NULL_HANDLE )
            {
                vkDestroyImage ( mVkDevice, cache.image, nullptr );
                cache.image = VK_NULL_HANDLE;
            }
            if ( cache.memory != VK_NULL_HANDLE )
            {
                vkFreeMemory ( mVkDevice, cache.memory, nullptr );
                cache.memory = VK_NULL_HANDLE;
            }

            // Create staging buffer
            VkBufferCreateInfo staging_buffer_info{};
            staging_buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            staging_buffer_info.size = image_size;
            staging_buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            staging_buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            vkCreateBuffer ( mVkDevice, &staging_buffer_info, nullptr, &cache.stagingBuffer );

            VkMemoryRequirements staging_mem_reqs{};
            vkGetBufferMemoryRequirements ( mVkDevice, cache.stagingBuffer, &staging_mem_reqs );
            VkMemoryAllocateInfo staging_alloc_info{};
            staging_alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            staging_alloc_info.allocationSize = staging_mem_reqs.size;
            staging_alloc_info.memoryTypeIndex = FindMemoryTypeIndex ( staging_mem_reqs.memoryTypeBits,
                                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
            vkAllocateMemory ( mVkDevice, &staging_alloc_info, nullptr, &cache.stagingMemory );
            vkBindBufferMemory ( mVkDevice, cache.stagingBuffer, cache.stagingMemory, 0 );

            // Create image
            VkImageCreateInfo image_info{};
            image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_info.imageType = VK_IMAGE_TYPE_2D;
            image_info.format = VK_FORMAT_B8G8R8A8_UNORM;
            image_info.extent = { width, height, 1 };
            image_info.mipLevels = 1;
            image_info.arrayLayers = 1;
            image_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            vkCreateImage ( mVkDevice, &image_info, nullptr, &cache.image );

            VkMemoryRequirements img_mem_reqs{};
            vkGetImageMemoryRequirements ( mVkDevice, cache.image, &img_mem_reqs );
            VkMemoryAllocateInfo img_alloc_info{};
            img_alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            img_alloc_info.allocationSize = img_mem_reqs.size;
            img_alloc_info.memoryTypeIndex = FindMemoryTypeIndex ( img_mem_reqs.memoryTypeBits,
                                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
            vkAllocateMemory ( mVkDevice, &img_alloc_info, nullptr, &cache.memory );
            vkBindImageMemory ( mVkDevice, cache.image, cache.memory, 0 );

            // Create image view
            VkImageViewCreateInfo view_info{};
            view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view_info.image = cache.image;
            view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view_info.format = VK_FORMAT_B8G8R8A8_UNORM;
            view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view_info.subresourceRange.levelCount = 1;
            view_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( mVkDevice, &view_info, nullptr, &cache.imageView );

            // Create descriptor pool and set
            VkDescriptorPoolSize pool_size{};
            pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            pool_size.descriptorCount = 1;
            VkDescriptorPoolCreateInfo pool_info{};
            pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            pool_info.maxSets = 1;
            pool_info.poolSizeCount = 1;
            pool_info.pPoolSizes = &pool_size;
            vkCreateDescriptorPool ( mVkDevice, &pool_info, nullptr, &cache.descriptorPool );

            VkDescriptorSetAllocateInfo set_alloc_info{};
            set_alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            set_alloc_info.descriptorPool = cache.descriptorPool;
            set_alloc_info.descriptorSetCount = 1;
            set_alloc_info.pSetLayouts = &mOverlayDescriptorSetLayout;
            vkAllocateDescriptorSets ( mVkDevice, &set_alloc_info, &cache.descriptorSet );

            // Update descriptor set
            VkDescriptorImageInfo descriptor_image_info{};
            descriptor_image_info.sampler = mOverlaySampler;
            descriptor_image_info.imageView = cache.imageView;
            descriptor_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            VkWriteDescriptorSet write_set{};
            write_set.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write_set.dstSet = cache.descriptorSet;
            write_set.dstBinding = 0;
            write_set.descriptorCount = 1;
            write_set.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write_set.pImageInfo = &descriptor_image_info;
            vkUpdateDescriptorSets ( mVkDevice, 1, &write_set, 0, nullptr );

            cache.width = width;
            cache.height = height;
        }

        // Upload pixels to staging buffer
        void* mapped = nullptr;
        vkMapMemory ( mVkDevice, cache.stagingMemory, 0, image_size, 0, &mapped );
        memcpy ( mapped, pixels, image_size );
        vkUnmapMemory ( mVkDevice, cache.stagingMemory );

        // Copy staging buffer to image via single-time commands
        VkCommandBuffer cmd = BeginSingleTimeCommands();

        // Transition image to transfer dst
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = cache.image;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier ( cmd,
                               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &barrier );

        // Copy buffer to image
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = { width, height, 1 };
        vkCmdCopyBufferToImage ( cmd, cache.stagingBuffer, cache.image,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region );

        // Transition image to shader read
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( cmd,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &barrier );

        EndSingleTimeCommands ( cmd );

        // Draw the overlay quad within the current render pass
        VkCommandBuffer render_cmd = it->second.GetCommandBuffer();
        vkCmdBindPipeline ( render_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mOverlayPipeline );
        vkCmdBindDescriptorSets ( render_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  mOverlayPipelineLayout, 0, 1, &cache.descriptorSet, 0, nullptr );
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers ( render_cmd, 0, 1, &mOverlayVertexBuffer, &offset );
        vkCmdDraw ( render_cmd, 4, 1, 0, 0 );
    }
}
