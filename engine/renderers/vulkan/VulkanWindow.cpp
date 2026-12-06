/*
Copyright (C) 2017-2021,2025,2026 Rodrigo Jose Hernandez Cordoba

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
#include "VulkanWindow.hpp"
#include "VulkanRenderer.hpp"
#include "VulkanPipeline.hpp"
#include "VulkanMaterial.hpp"
#include "VulkanUtilities.hpp"
#include "VulkanMesh.hpp"
#include "VulkanBuffer.hpp"
#include "VulkanStorageMemoryPoolBuffer.hpp"
#include <sstream>
#include <iostream>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <utility>
#include <cstring>
#include <cstdlib>
#include <cassert>
#include <vector>
#include "aeongames/Frustum.hpp"
#include "aeongames/Material.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/AABB.hpp"
#include "aeongames/Scene.hpp"
#include "aeongames/Node.hpp"
#include "aeongames/Mesh.hpp"
#include "aeongames/Pipeline.hpp"
#include "aeongames/Material.hpp"
#include "aeongames/LogLevel.hpp"
#include "aeongames/MemoryPool.hpp"
#include "aeongames/BufferAccessor.hpp"
#include "aeongames/CRC.hpp"
#include "aeongames/ResourceId.hpp"
#include "aeongames/GpuShadowParams.hpp"
#include "aeongames/Texture.hpp"

#if defined(__APPLE__)
// Helper function to get CAMetalLayer from NSView (implemented in MacOSMetalHelper.mm)
extern "C" void* GetMetalLayerFromNSView ( void* nsview_ptr );
#endif

namespace AeonGames
{
    VulkanWindow::VulkanWindow ( VulkanRenderer&  aVulkanRenderer, void* aWindowId ) :
        mVulkanRenderer { aVulkanRenderer }, mWindowId{aWindowId}
    {
        std::cout << LogLevel::Info << "Creating VulkanWindow." << std::endl;
        // Build the per-frame-in-flight transient allocator rings before
        // Initialize(); reserve first so the move-only pool objects (which hold
        // Vulkan handles) are never relocated during emplacement.
        mMemoryPoolBuffers.reserve ( kFramesInFlight );
        mStorageMemoryPoolBuffers.reserve ( kFramesInFlight );
        mMatrices.reserve ( kFramesInFlight );
        mLights.reserve ( kFramesInFlight );
        mClusterParams.reserve ( kFramesInFlight );
        mGlobals.reserve ( kFramesInFlight );
        mShadowParams.reserve ( kFramesInFlight );
        mSpotShadowParams.reserve ( kFramesInFlight );
        mPointShadowParams.reserve ( kFramesInFlight );
        mSpotShadowDepthMatrices.reserve ( kFramesInFlight );
        mPointShadowDepthMatrices.reserve ( kFramesInFlight );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            // The per-frame uniform pool granularity is a Vulkan-specific knob
            // (unlike the shared storage pool): read it from the plugin property
            // bag by name, falling back to 64 KiB when the config omits it.
            mMemoryPoolBuffers.emplace_back ( mVulkanRenderer,
                                              static_cast<size_t> ( mVulkanRenderer.GetSettings().GetPluginProperty ( "UniformPoolInitialCapacity"_crc32, 64 * 1024 ) ) );
            mStorageMemoryPoolBuffers.emplace_back ( mVulkanRenderer, mVulkanRenderer.GetSettings().mStoragePoolInitialCapacity );
            mMatrices.emplace_back ( mVulkanRenderer );
            mLights.emplace_back ( mVulkanRenderer );
            mClusterParams.emplace_back ( mVulkanRenderer );
            mGlobals.emplace_back ( mVulkanRenderer );
            mShadowParams.emplace_back ( mVulkanRenderer );
            mSpotShadowParams.emplace_back ( mVulkanRenderer );
            mPointShadowParams.emplace_back ( mVulkanRenderer );
            mSpotShadowDepthMatrices.emplace_back ( mVulkanRenderer );
            mPointShadowDepthMatrices.emplace_back ( mVulkanRenderer );
        }
        try
        {
            Initialize();
        }
        catch ( ... )
        {
            Finalize();
            throw;
        }
    }

    VulkanWindow::VulkanWindow ( VulkanWindow&& aVulkanWindow ) :
        mVulkanRenderer { aVulkanWindow.mVulkanRenderer },
        mMemoryPoolBuffers{std::move ( aVulkanWindow.mMemoryPoolBuffers ) },
        mStorageMemoryPoolBuffers{std::move ( aVulkanWindow.mStorageMemoryPoolBuffers ) },
        mMatrices{std::move ( aVulkanWindow.mMatrices ) },
        mLights{std::move ( aVulkanWindow.mLights ) },
        mClusterParams{std::move ( aVulkanWindow.mClusterParams ) },
        mGlobals{std::move ( aVulkanWindow.mGlobals ) },
        mShadowParams{std::move ( aVulkanWindow.mShadowParams ) },
        mSpotShadowParams{std::move ( aVulkanWindow.mSpotShadowParams ) },
        mSpotShadowDepthMatrices{std::move ( aVulkanWindow.mSpotShadowDepthMatrices ) },
        mPointShadowParams{std::move ( aVulkanWindow.mPointShadowParams ) },
        mPointShadowDepthMatrices{std::move ( aVulkanWindow.mPointShadowDepthMatrices ) }
    {
        std::cout << LogLevel::Debug << "Moving VulkanWindow." << std::endl;
        std::swap ( mWindowId, aVulkanWindow.mWindowId );
        std::swap ( mFrustum, aVulkanWindow.mFrustum );
        std::swap ( mProjectionMatrix, aVulkanWindow.mProjectionMatrix );
        std::swap ( mViewMatrix, aVulkanWindow.mViewMatrix );
        std::swap ( mVkSurfaceKHR, aVulkanWindow.mVkSurfaceKHR );
        std::swap ( mVkSurfaceCapabilitiesKHR, aVulkanWindow.mVkSurfaceCapabilitiesKHR );
        std::swap ( mSwapchainImageCount, aVulkanWindow.mSwapchainImageCount );
        std::swap ( mSwapchainReadable, aVulkanWindow.mSwapchainReadable );
        std::swap ( mCaptureRequested, aVulkanWindow.mCaptureRequested );
        std::swap ( mCaptureWidth, aVulkanWindow.mCaptureWidth );
        std::swap ( mCaptureHeight, aVulkanWindow.mCaptureHeight );
        std::swap ( mCaptureBuffer, aVulkanWindow.mCaptureBuffer );
        std::swap ( mVkSwapchainKHR, aVulkanWindow.mVkSwapchainKHR );
        std::swap ( mVkDepthStencilImage, aVulkanWindow.mVkDepthStencilImage );
        std::swap ( mVkDepthStencilImageMemory, aVulkanWindow.mVkDepthStencilImageMemory );
        std::swap ( mVkDepthStencilImageView, aVulkanWindow.mVkDepthStencilImageView );
        std::swap ( mVkDepthSampleImageView, aVulkanWindow.mVkDepthSampleImageView );
        std::swap ( mVkDepthSampler, aVulkanWindow.mVkDepthSampler );
        // Hi-Z pyramid resources (created in InitializeHiZ; the build pipeline is
        // lazily (re)loaded so, like mCullPipeline, it is intentionally not moved).
        std::swap ( mVkHiZImage, aVulkanWindow.mVkHiZImage );
        std::swap ( mVkHiZImageMemory, aVulkanWindow.mVkHiZImageMemory );
        std::swap ( mVkHiZMipStorageViews, aVulkanWindow.mVkHiZMipStorageViews );
        std::swap ( mVkHiZMipSampleViews, aVulkanWindow.mVkHiZMipSampleViews );
        std::swap ( mVkHiZSampleView, aVulkanWindow.mVkHiZSampleView );
        std::swap ( mVkHiZSampler, aVulkanWindow.mVkHiZSampler );
        std::swap ( mHiZMipCount, aVulkanWindow.mHiZMipCount );
        std::swap ( mHiZBaseExtent, aVulkanWindow.mHiZBaseExtent );
        std::swap ( mHiZDescriptorPool, aVulkanWindow.mHiZDescriptorPool );
        std::swap ( mHiZSourceSets, aVulkanWindow.mHiZSourceSets );
        std::swap ( mHiZDestSets, aVulkanWindow.mHiZDestSets );
        std::swap ( mHiZCullSets, aVulkanWindow.mHiZCullSets );
        std::swap ( mHasStencil, aVulkanWindow.mHasStencil );
        std::swap ( mActiveImageIndex, aVulkanWindow.mActiveImageIndex );
        std::swap ( mVkViewport, aVulkanWindow.mVkViewport );
        std::swap ( mVkScissor, aVulkanWindow.mVkScissor );
        std::swap ( mVkDepthStencilFormat, aVulkanWindow.mVkDepthStencilFormat );
        std::swap ( mVkSurfaceFormatKHR, aVulkanWindow.mVkSurfaceFormatKHR );
        std::swap ( mVkRenderPass, aVulkanWindow.mVkRenderPass );
        std::swap ( mVkShadingRenderPass, aVulkanWindow.mVkShadingRenderPass );
        std::swap ( mVkHdrColorImage, aVulkanWindow.mVkHdrColorImage );
        std::swap ( mVkHdrColorImageMemory, aVulkanWindow.mVkHdrColorImageMemory );
        std::swap ( mVkHdrColorImageView, aVulkanWindow.mVkHdrColorImageView );
        std::swap ( mVkGNormalRoughImage, aVulkanWindow.mVkGNormalRoughImage );
        std::swap ( mVkGNormalRoughImageMemory, aVulkanWindow.mVkGNormalRoughImageMemory );
        std::swap ( mVkGNormalRoughImageView, aVulkanWindow.mVkGNormalRoughImageView );
        std::swap ( mVkGSpecWeightImage, aVulkanWindow.mVkGSpecWeightImage );
        std::swap ( mVkGSpecWeightImageMemory, aVulkanWindow.mVkGSpecWeightImageMemory );
        std::swap ( mVkGSpecWeightImageView, aVulkanWindow.mVkGSpecWeightImageView );
        std::swap ( mVkHdrFramebuffer, aVulkanWindow.mVkHdrFramebuffer );
        std::swap ( mVkHdrSampler, aVulkanWindow.mVkHdrSampler );
        std::swap ( mVkTonemapRenderPass, aVulkanWindow.mVkTonemapRenderPass );
        std::swap ( mTonemapDescriptorPool, aVulkanWindow.mTonemapDescriptorPool );
        std::swap ( mTonemapDescriptorSet, aVulkanWindow.mTonemapDescriptorSet );
        std::swap ( mEnvironmentTexture, aVulkanWindow.mEnvironmentTexture );
        std::swap ( mVkEnvImage, aVulkanWindow.mVkEnvImage );
        std::swap ( mVkEnvImageMemory, aVulkanWindow.mVkEnvImageMemory );
        std::swap ( mVkEnvImageView, aVulkanWindow.mVkEnvImageView );
        std::swap ( mVkEnvSampler, aVulkanWindow.mVkEnvSampler );
        std::swap ( mEnvDescriptorPool, aVulkanWindow.mEnvDescriptorPool );
        std::swap ( mEnvDescriptorSet, aVulkanWindow.mEnvDescriptorSet );
        std::swap ( mVkPrefilteredEnvImage, aVulkanWindow.mVkPrefilteredEnvImage );
        std::swap ( mVkPrefilteredEnvImageMemory, aVulkanWindow.mVkPrefilteredEnvImageMemory );
        std::swap ( mVkPrefilteredEnvImageView, aVulkanWindow.mVkPrefilteredEnvImageView );
        std::swap ( mVkPrefilteredEnvSampler, aVulkanWindow.mVkPrefilteredEnvSampler );
        std::swap ( mPrefilteredEnvDescriptorPool, aVulkanWindow.mPrefilteredEnvDescriptorPool );
        std::swap ( mPrefilteredEnvDescriptorSet, aVulkanWindow.mPrefilteredEnvDescriptorSet );
        std::swap ( mMatricesDescriptorPool, aVulkanWindow.mMatricesDescriptorPool );
        std::swap ( mMatricesDescriptorSets, aVulkanWindow.mMatricesDescriptorSets );
        std::swap ( mMatricesDescriptorSet, aVulkanWindow.mMatricesDescriptorSet );
        std::swap ( mLightsDescriptorPool, aVulkanWindow.mLightsDescriptorPool );
        std::swap ( mLightsDescriptorSets, aVulkanWindow.mLightsDescriptorSets );
        std::swap ( mLightsDescriptorSet, aVulkanWindow.mLightsDescriptorSet );
        std::swap ( mClusterParamsDescriptorPool, aVulkanWindow.mClusterParamsDescriptorPool );
        std::swap ( mClusterParamsDescriptorSets, aVulkanWindow.mClusterParamsDescriptorSets );
        std::swap ( mClusterParamsDescriptorSet, aVulkanWindow.mClusterParamsDescriptorSet );
        std::swap ( mGlobalsDescriptorPool, aVulkanWindow.mGlobalsDescriptorPool );
        std::swap ( mGlobalsDescriptorSets, aVulkanWindow.mGlobalsDescriptorSets );
        std::swap ( mGlobalsDescriptorSet, aVulkanWindow.mGlobalsDescriptorSet );
        std::swap ( mVkShadowDepthImage, aVulkanWindow.mVkShadowDepthImage );
        std::swap ( mVkShadowDepthImageMemory, aVulkanWindow.mVkShadowDepthImageMemory );
        std::swap ( mVkShadowDepthImageView, aVulkanWindow.mVkShadowDepthImageView );
        std::swap ( mVkShadowColorImage, aVulkanWindow.mVkShadowColorImage );
        std::swap ( mVkShadowColorImageMemory, aVulkanWindow.mVkShadowColorImageMemory );
        std::swap ( mVkShadowColorImageView, aVulkanWindow.mVkShadowColorImageView );
        std::swap ( mVkShadowRenderPass, aVulkanWindow.mVkShadowRenderPass );
        std::swap ( mVkShadowFramebuffer, aVulkanWindow.mVkShadowFramebuffer );
        std::swap ( mShadowParamsDescriptorPool, aVulkanWindow.mShadowParamsDescriptorPool );
        std::swap ( mShadowParamsDescriptorSets, aVulkanWindow.mShadowParamsDescriptorSets );
        std::swap ( mShadowParamsDescriptorSet, aVulkanWindow.mShadowParamsDescriptorSet );
        std::swap ( mShadowMapDescriptorPool, aVulkanWindow.mShadowMapDescriptorPool );
        std::swap ( mShadowMapDescriptorSet, aVulkanWindow.mShadowMapDescriptorSet );
        std::swap ( mVkSpotShadowDepthImage, aVulkanWindow.mVkSpotShadowDepthImage );
        std::swap ( mVkSpotShadowDepthImageMemory, aVulkanWindow.mVkSpotShadowDepthImageMemory );
        std::swap ( mVkSpotShadowDepthArrayView, aVulkanWindow.mVkSpotShadowDepthArrayView );
        std::swap ( mVkSpotShadowDepthLayerViews, aVulkanWindow.mVkSpotShadowDepthLayerViews );
        std::swap ( mVkSpotShadowColorImage, aVulkanWindow.mVkSpotShadowColorImage );
        std::swap ( mVkSpotShadowColorImageMemory, aVulkanWindow.mVkSpotShadowColorImageMemory );
        std::swap ( mVkSpotShadowColorImageView, aVulkanWindow.mVkSpotShadowColorImageView );
        std::swap ( mVkSpotShadowFramebuffers, aVulkanWindow.mVkSpotShadowFramebuffers );
        std::swap ( mSpotShadowParamsDescriptorPool, aVulkanWindow.mSpotShadowParamsDescriptorPool );
        std::swap ( mSpotShadowParamsDescriptorSets, aVulkanWindow.mSpotShadowParamsDescriptorSets );
        std::swap ( mSpotShadowParamsDescriptorSet, aVulkanWindow.mSpotShadowParamsDescriptorSet );
        std::swap ( mSpotShadowMapDescriptorPool, aVulkanWindow.mSpotShadowMapDescriptorPool );
        std::swap ( mSpotShadowMapDescriptorSet, aVulkanWindow.mSpotShadowMapDescriptorSet );
        std::swap ( mSpotShadowDepthMatricesDescriptorPool, aVulkanWindow.mSpotShadowDepthMatricesDescriptorPool );
        std::swap ( mSpotShadowDepthMatricesDescriptorSets, aVulkanWindow.mSpotShadowDepthMatricesDescriptorSets );
        std::swap ( mSpotShadowDepthMatrixStride, aVulkanWindow.mSpotShadowDepthMatrixStride );
        std::swap ( mVkPointShadowDepthImage, aVulkanWindow.mVkPointShadowDepthImage );
        std::swap ( mVkPointShadowDepthImageMemory, aVulkanWindow.mVkPointShadowDepthImageMemory );
        std::swap ( mVkPointShadowDepthArrayView, aVulkanWindow.mVkPointShadowDepthArrayView );
        std::swap ( mVkPointShadowDepthCasterViews, aVulkanWindow.mVkPointShadowDepthCasterViews );
        std::swap ( mVkPointShadowColorImage, aVulkanWindow.mVkPointShadowColorImage );
        std::swap ( mVkPointShadowColorImageMemory, aVulkanWindow.mVkPointShadowColorImageMemory );
        std::swap ( mVkPointShadowColorImageView, aVulkanWindow.mVkPointShadowColorImageView );
        std::swap ( mVkPointShadowRenderPass, aVulkanWindow.mVkPointShadowRenderPass );
        std::swap ( mVkPointShadowFramebuffers, aVulkanWindow.mVkPointShadowFramebuffers );
        std::swap ( mPointShadowParamsDescriptorPool, aVulkanWindow.mPointShadowParamsDescriptorPool );
        std::swap ( mPointShadowParamsDescriptorSets, aVulkanWindow.mPointShadowParamsDescriptorSets );
        std::swap ( mPointShadowParamsDescriptorSet, aVulkanWindow.mPointShadowParamsDescriptorSet );
        std::swap ( mPointShadowMapDescriptorPool, aVulkanWindow.mPointShadowMapDescriptorPool );
        std::swap ( mPointShadowMapDescriptorSet, aVulkanWindow.mPointShadowMapDescriptorSet );
        std::swap ( mPointShadowDepthMatricesDescriptorPool, aVulkanWindow.mPointShadowDepthMatricesDescriptorPool );
        std::swap ( mPointShadowDepthMatricesDescriptorSets, aVulkanWindow.mPointShadowDepthMatricesDescriptorSets );
        std::swap ( mPointShadowDepthMatrixStride, aVulkanWindow.mPointShadowDepthMatrixStride );
        std::swap ( mFrameParamsDescriptorPool, aVulkanWindow.mFrameParamsDescriptorPool );
        std::swap ( mFrameParamsDescriptorSets, aVulkanWindow.mFrameParamsDescriptorSets );
        std::swap ( mShadowMapsDescriptorPool, aVulkanWindow.mShadowMapsDescriptorPool );
        std::swap ( mShadowMapsDescriptorSets, aVulkanWindow.mShadowMapsDescriptorSets );
        std::swap ( mFrameLightGrid, aVulkanWindow.mFrameLightGrid );
        std::swap ( mFrameLightIndexList, aVulkanWindow.mFrameLightIndexList );
        std::swap ( mVkCommandPools, aVulkanWindow.mVkCommandPools );
        std::swap ( mVkCommandBuffers, aVulkanWindow.mVkCommandBuffers );
        std::swap ( mVkCommandBuffer, aVulkanWindow.mVkCommandBuffer );
        std::swap ( mFrameIndex, aVulkanWindow.mFrameIndex );
        std::swap ( mVkAcquireSemaphores, aVulkanWindow.mVkAcquireSemaphores );
        std::swap ( mVkFences, aVulkanWindow.mVkFences );
        mVkSwapchainImages.swap ( aVulkanWindow.mVkSwapchainImages );
        mVkSwapchainImageViews.swap ( aVulkanWindow.mVkSwapchainImageViews );
        mVkFramebuffers.swap ( aVulkanWindow.mVkFramebuffers );
        mVkSubmitSemaphores.swap ( aVulkanWindow.mVkSubmitSemaphores );
        mImagesInFlight.swap ( aVulkanWindow.mImagesInFlight );
    }

    VulkanWindow::~VulkanWindow()
    {
        std::cout << LogLevel::Info << "Destroying VulkanWindow." << std::endl;
        Finalize();
    }

    void VulkanWindow::InitializeSurface()
    {
#if defined ( VK_USE_PLATFORM_WIN32_KHR )
        VkWin32SurfaceCreateInfoKHR win32_surface_create_info_khr {};
        win32_surface_create_info_khr.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        win32_surface_create_info_khr.hwnd = reinterpret_cast<HWND> ( mWindowId );
        win32_surface_create_info_khr.hinstance = reinterpret_cast<HINSTANCE> ( GetWindowLongPtr ( win32_surface_create_info_khr.hwnd, GWLP_HINSTANCE ) );
        if ( VkResult result = vkCreateWin32SurfaceKHR ( mVulkanRenderer.GetInstance(), &win32_surface_create_info_khr, nullptr, &mVkSurfaceKHR ) )
        {
            std::ostringstream stream;
            stream << "Call to vkCreateWin32SurfaceKHR failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
#elif defined( VK_USE_PLATFORM_METAL_EXT )
        VkMetalSurfaceCreateInfoEXT metal_surface_create_info_ext {};
        metal_surface_create_info_ext.sType = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT;
        metal_surface_create_info_ext.pLayer = reinterpret_cast<CAMetalLayer*> ( GetMetalLayerFromNSView ( mWindowId ) );
        if ( VkResult result = vkCreateMetalSurfaceEXT ( mVulkanRenderer.GetInstance(), &metal_surface_create_info_ext, nullptr, &mVkSurfaceKHR ) )
        {
            std::ostringstream stream;
            stream << "Call to vkCreateMetalSurfaceEXT failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
#elif defined( VK_USE_PLATFORM_XLIB_KHR )
        VkXlibSurfaceCreateInfoKHR xlib_surface_create_info_khr {};
        xlib_surface_create_info_khr.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
        xlib_surface_create_info_khr.dpy = mVulkanRenderer.GetDisplay();
        xlib_surface_create_info_khr.window = reinterpret_cast<::Window> ( mWindowId );
        if ( VkResult result = vkCreateXlibSurfaceKHR ( mVulkanRenderer.GetInstance(), &xlib_surface_create_info_khr, nullptr, &mVkSurfaceKHR ) )
        {
            std::ostringstream stream;
            stream << "Call to vkCreateXlibSurfaceKHR failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
#endif
        VkBool32 wsi_supported = false;
        vkGetPhysicalDeviceSurfaceSupportKHR ( mVulkanRenderer.GetPhysicalDevice(), mVulkanRenderer.GetQueueFamilyIndex(), mVkSurfaceKHR, &wsi_supported );
        if ( !wsi_supported )
        {
            std::ostringstream stream;
            stream << "WSI not supported.";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
    }

    void VulkanWindow::InitializeSwapchain()
    {
        std::cout << LogLevel::Debug << "Initializing VulkanWindow Swapchain." << std::endl;
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR ( mVulkanRenderer.GetPhysicalDevice(), mVkSurfaceKHR, &mVkSurfaceCapabilitiesKHR );

        if ( mVkSurfaceCapabilitiesKHR.currentExtent.width == 0 ||
             mVkSurfaceCapabilitiesKHR.currentExtent.height == 0 )
        {
            std::ostringstream stream;
            stream << "Cannot create swapchain with zero area. (" << mVkSurfaceCapabilitiesKHR.currentExtent.width << "x" << mVkSurfaceCapabilitiesKHR.currentExtent.height << ")" << std::endl;
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }

        // Seed the viewport and scissor from the surface extent so the very
        // first frame has a valid (non-zero) render area even before the
        // platform delivers its initial resize. On Win32 WM_SIZE arrives before
        // the first paint, but on X11 the render loop can draw a frame before
        // the asynchronous Expose event calls ResizeViewport; without this the
        // first frame's mVkScissor is 0x0 (VUID-VkRenderPassBeginInfo-None-08996).
        // ResizeViewport overwrites these with the real values when it runs.
        mVkViewport.x = 0.0f;
        mVkViewport.y = 0.0f;
        mVkViewport.width = static_cast<float> ( mVkSurfaceCapabilitiesKHR.currentExtent.width );
        mVkViewport.height = static_cast<float> ( mVkSurfaceCapabilitiesKHR.currentExtent.height );
        mVkViewport.minDepth = 0.0f;
        mVkViewport.maxDepth = 1.0f;
        mVkScissor.offset = { 0, 0 };
        mVkScissor.extent = mVkSurfaceCapabilitiesKHR.currentExtent;

        if ( mSwapchainImageCount < mVkSurfaceCapabilitiesKHR.minImageCount )
        {
            mSwapchainImageCount = mVkSurfaceCapabilitiesKHR.minImageCount;
        }
        if ( ( mVkSurfaceCapabilitiesKHR.maxImageCount > 0 ) &&
             ( mSwapchainImageCount > mVkSurfaceCapabilitiesKHR.maxImageCount ) )
        {
            mSwapchainImageCount = mVkSurfaceCapabilitiesKHR.maxImageCount;
        }
        VkSwapchainCreateInfoKHR swapchain_create_info{};
        swapchain_create_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        swapchain_create_info.surface = mVkSurfaceKHR;
        swapchain_create_info.minImageCount = mSwapchainImageCount;
        swapchain_create_info.imageFormat = mVkSurfaceFormatKHR.format;
        swapchain_create_info.imageColorSpace = mVkSurfaceFormatKHR.colorSpace;
        swapchain_create_info.imageExtent.width = mVkSurfaceCapabilitiesKHR.currentExtent.width;
        swapchain_create_info.imageExtent.height = mVkSurfaceCapabilitiesKHR.currentExtent.height;
        swapchain_create_info.imageArrayLayers = 1;
        swapchain_create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        // TRANSFER_SRC lets ReadPixels copy the presented image out. Not every
        // surface allows it, so it is requested only when advertised and the
        // capability is remembered rather than assumed.
        mSwapchainReadable = ( mVkSurfaceCapabilitiesKHR.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT ) != 0;
        if ( mSwapchainReadable )
        {
            swapchain_create_info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        }
        swapchain_create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        swapchain_create_info.queueFamilyIndexCount = 0;
        swapchain_create_info.pQueueFamilyIndices = nullptr;
        swapchain_create_info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        swapchain_create_info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        swapchain_create_info.presentMode = VK_PRESENT_MODE_FIFO_KHR; // This may be reset below.
        swapchain_create_info.clipped = VK_TRUE;
        swapchain_create_info.oldSwapchain = mVkSwapchainKHR; // Used for Resizing.
        {
            uint32_t present_mode_count = 0;
            vkGetPhysicalDeviceSurfacePresentModesKHR ( mVulkanRenderer.GetPhysicalDevice(), mVkSurfaceKHR, &present_mode_count, nullptr );
            std::vector<VkPresentModeKHR> present_mode_list ( present_mode_count );
            vkGetPhysicalDeviceSurfacePresentModesKHR ( mVulkanRenderer.GetPhysicalDevice(), mVkSurfaceKHR, &present_mode_count, present_mode_list.data() );
            for ( auto& i : present_mode_list )
            {
                if ( i == VK_PRESENT_MODE_MAILBOX_KHR )
                {
                    swapchain_create_info.presentMode = i;
                    break;
                }
            }
        }
        if ( VkResult result = vkCreateSwapchainKHR ( mVulkanRenderer.GetDevice(), &swapchain_create_info, nullptr, &mVkSwapchainKHR ) )
        {
            std::ostringstream stream;
            stream << "Call to vkCreateSwapchainKHR failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
        if ( swapchain_create_info.oldSwapchain != VK_NULL_HANDLE )
        {
            vkDestroySwapchainKHR ( mVulkanRenderer.GetDevice(), swapchain_create_info.oldSwapchain, nullptr );
        }

        std::cout << LogLevel::Debug << "VulkanWindow Swapchain created with " << mSwapchainImageCount << " images." << std::endl;
        // Create sync objects. Acquire semaphores and frame fences are per frame
        // in flight (the acquire happens before the image index is known, and
        // each in-flight frame owns its fence so the CPU can record the next
        // frame while the GPU still works on a previous one). Submit/present
        // semaphores stay per swapchain image.
        VkSemaphoreCreateInfo semaphore_create_info{};
        semaphore_create_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkFenceCreateInfo fence_create_info{};
        fence_create_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_create_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            if ( VkResult result = vkCreateSemaphore ( mVulkanRenderer.GetDevice(), &semaphore_create_info, nullptr, &mVkAcquireSemaphores[i] ) )
            {
                std::ostringstream stream;
                stream << "Could not create VulkanRenderer semaphore. error code: ( " << GetVulkanResultString ( result ) << " )";
                throw std::runtime_error ( stream.str().c_str() );
            }
            vkCreateFence ( mVulkanRenderer.GetDevice(), &fence_create_info, nullptr, &mVkFences[i] );
        }
        std::cout << LogLevel::Debug << "Created " << kFramesInFlight << " acquire semaphores + frame fences" << std::endl;
        mVkSubmitSemaphores.resize ( mSwapchainImageCount );
        for ( size_t i = 0; i < mSwapchainImageCount; ++i )
        {
            if ( VkResult result = vkCreateSemaphore ( mVulkanRenderer.GetDevice(), &semaphore_create_info, nullptr, &mVkSubmitSemaphores[i] ) )
            {
                std::ostringstream stream;
                stream << "Could not create VulkanRenderer semaphore. error code: ( " << GetVulkanResultString ( result ) << " )";
                throw std::runtime_error ( stream.str().c_str() );
            }
            std::cout << LogLevel::Debug << "Created Submit Semaphore " << std::hex << mVkSubmitSemaphores[i] << std::endl;
        }
        // Per-image guard slots start empty; no image is in flight yet.
        mImagesInFlight.assign ( mSwapchainImageCount, VK_NULL_HANDLE );
    }

    void VulkanWindow::InitializeImageViews()
    {
        if ( mVkSwapchainKHR == VK_NULL_HANDLE )
        {
            std::ostringstream stream;
            stream << "Cannot initialize swapchain image views with no swapchain.";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
        if ( VkResult result = vkGetSwapchainImagesKHR ( mVulkanRenderer.GetDevice(), mVkSwapchainKHR, &mSwapchainImageCount, nullptr ) )
        {
            std::ostringstream stream;
            stream << "Get swapchain image count failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
        mVkSwapchainImages.resize ( mSwapchainImageCount );
        mVkSwapchainImageViews.resize ( mSwapchainImageCount );
        if ( VkResult result = vkGetSwapchainImagesKHR ( mVulkanRenderer.GetDevice(),
                               mVkSwapchainKHR,
                               &mSwapchainImageCount,
                               mVkSwapchainImages.data() ) )
        {
            std::ostringstream stream;
            stream << "Get swapchain images failed: ( " << GetVulkanResultString ( result ) << " )";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }
        for ( uint32_t i = 0; i < mSwapchainImageCount; ++i )
        {
            VkImageViewCreateInfo image_view_create_info{};
            image_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            image_view_create_info.pNext = nullptr;
            image_view_create_info.flags = 0;
            image_view_create_info.image = mVkSwapchainImages[i];
            image_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            image_view_create_info.format = mVkSurfaceFormatKHR.format;
            image_view_create_info.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            image_view_create_info.subresourceRange.baseMipLevel = 0;
            image_view_create_info.subresourceRange.levelCount = 1;
            image_view_create_info.subresourceRange.baseArrayLayer = 0;
            image_view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( mVulkanRenderer.GetDevice(), &image_view_create_info, nullptr, &mVkSwapchainImageViews[i] );
        }
    }

    void VulkanWindow::InitializeDepthStencil()
    {
        if ( mVkSurfaceCapabilitiesKHR.currentExtent.width == 0 ||
             mVkSurfaceCapabilitiesKHR.currentExtent.height == 0 )
        {
            std::cout << LogLevel::Debug << "Cannot create depth stencil with zero area. (" << mVkSurfaceCapabilitiesKHR.currentExtent.width << "x" << mVkSurfaceCapabilitiesKHR.currentExtent.height << ")" << std::endl;
            return;
        }

        mHasStencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );

        // Ring one depth target per frame in flight so an in-flight frame's depth
        // (still being sampled by that frame's SSR composite) is never overwritten
        // by the next frame's scene pass under overlap.
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            VkImageCreateInfo image_create_info{};
            image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_create_info.flags = 0;
            image_create_info.format = mVkDepthStencilFormat;
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            image_create_info.extent.width = mVkSurfaceCapabilitiesKHR.currentExtent.width;
            image_create_info.extent.height = mVkSurfaceCapabilitiesKHR.currentExtent.height;
            image_create_info.extent.depth = 1;
            image_create_info.mipLevels = 1;
            image_create_info.arrayLayers = 1;
            image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            // SAMPLED so the SSR composite can read the scene depth to reconstruct
            // view-space positions and ray-march reflections.
            image_create_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_create_info.queueFamilyIndexCount = 0;
            image_create_info.pQueueFamilyIndices = nullptr;
            image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if ( VkResult result = vkCreateImage ( mVulkanRenderer.GetDevice(), &image_create_info, nullptr, &mVkDepthStencilImage[frame] ) )
            {
                std::ostringstream stream;
                stream << "Call to vkCreateImage failed: ( " << GetVulkanResultString ( result ) << " )";
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }

            VkMemoryRequirements memory_requirements;
            vkGetImageMemoryRequirements ( mVulkanRenderer.GetDevice(), mVkDepthStencilImage[frame], &memory_requirements );

            auto required_bits = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            uint32_t memory_index = UINT32_MAX;
            for ( uint32_t i = 0; i < mVulkanRenderer.GetPhysicalDeviceMemoryProperties().memoryTypeCount; ++i )
            {
                if ( memory_requirements.memoryTypeBits & ( 1 << i ) )
                {
                    if ( ( mVulkanRenderer.GetPhysicalDeviceMemoryProperties().memoryTypes[i].propertyFlags & required_bits ) == required_bits )
                    {
                        memory_index = i;
                        break;
                    }
                }
            }

            if ( memory_index == UINT32_MAX )
            {
                std::ostringstream stream;
                stream << "Could not find a suitable memory index.";
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }
            VkMemoryAllocateInfo memory_allocate_info{};
            memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memory_allocate_info.allocationSize = memory_requirements.size;
            memory_allocate_info.memoryTypeIndex = memory_index;
            vkAllocateMemory ( mVulkanRenderer.GetDevice(), &memory_allocate_info, nullptr, &mVkDepthStencilImageMemory[frame] );
            vkBindImageMemory ( mVulkanRenderer.GetDevice(), mVkDepthStencilImage[frame], mVkDepthStencilImageMemory[frame], 0 );

            VkImageViewCreateInfo image_view_create_info{};
            image_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            image_view_create_info.image = mVkDepthStencilImage[frame];
            image_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            image_view_create_info.format = mVkDepthStencilFormat;
            image_view_create_info.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
            image_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( mHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
            image_view_create_info.subresourceRange.baseMipLevel = 0;
            image_view_create_info.subresourceRange.levelCount = 1;
            image_view_create_info.subresourceRange.baseArrayLayer = 0;
            image_view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( mVulkanRenderer.GetDevice(), &image_view_create_info, nullptr, &mVkDepthStencilImageView[frame] );

            // Depth-only view for sampling in the SSR composite (a combined
            // depth-stencil image cannot be sampled through a depth+stencil view).
            VkImageViewCreateInfo depth_sample_view_create_info = image_view_create_info;
            depth_sample_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            vkCreateImageView ( mVulkanRenderer.GetDevice(), &depth_sample_view_create_info, nullptr, &mVkDepthSampleImageView[frame] );
        }

        // Point-sampled, clamped, non-comparison sampler for the composite's raw
        // depth and G-buffer inputs. NEAREST avoids blending depth, normals,
        // roughness and specular weights across silhouettes.
        VkSamplerCreateInfo depth_sampler_create_info{};
        depth_sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        depth_sampler_create_info.magFilter = VK_FILTER_NEAREST;
        depth_sampler_create_info.minFilter = VK_FILTER_NEAREST;
        depth_sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        depth_sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        depth_sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        depth_sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        depth_sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        vkCreateSampler ( mVulkanRenderer.GetDevice(), &depth_sampler_create_info, nullptr, &mVkDepthSampler );
    }

    void VulkanWindow::InitializeHiZ()
    {
        if ( mVkSurfaceCapabilitiesKHR.currentExtent.width == 0 ||
             mVkSurfaceCapabilitiesKHR.currentExtent.height == 0 )
        {
            return;
        }
        // Hi-Z level 0 is HALF the depth resolution; each further level halves
        // again down to 1x1. The depth buffer (full res) is the source reduced
        // into level 0, so a screen footprint measured in depth texels maps to a
        // Hi-Z LOD via log2(footprint) - 1 (the -1 for the half-res base) in the
        // cull shader.
        const uint32_t depth_w = mVkSurfaceCapabilitiesKHR.currentExtent.width;
        const uint32_t depth_h = mVkSurfaceCapabilitiesKHR.currentExtent.height;
        mHiZBaseExtent.width  = depth_w > 1u ? depth_w / 2u : 1u;
        mHiZBaseExtent.height = depth_h > 1u ? depth_h / 2u : 1u;
        uint32_t max_dim = mHiZBaseExtent.width > mHiZBaseExtent.height ? mHiZBaseExtent.width : mHiZBaseExtent.height;
        mHiZMipCount = 1u;
        while ( ( max_dim >>= 1 ) != 0u )
        {
            ++mHiZMipCount;
        }

        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            VkImageCreateInfo image_create_info{};
            image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_create_info.format = VK_FORMAT_R32_SFLOAT;
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            image_create_info.extent.width = mHiZBaseExtent.width;
            image_create_info.extent.height = mHiZBaseExtent.height;
            image_create_info.extent.depth = 1;
            image_create_info.mipLevels = mHiZMipCount;
            image_create_info.arrayLayers = 1;
            image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            // SAMPLED so the cull compute samples the pyramid by LOD; STORAGE so
            // hiz_build writes each mip via imageStore. R32_SFLOAT is a mandatory
            // storage-image format, so no feature query is needed.
            image_create_info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
            image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if ( VkResult result = vkCreateImage ( mVulkanRenderer.GetDevice(), &image_create_info, nullptr, &mVkHiZImage[frame] ) )
            {
                std::ostringstream stream;
                stream << "Hi-Z vkCreateImage failed: ( " << GetVulkanResultString ( result ) << " )";
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }

            VkMemoryRequirements memory_requirements;
            vkGetImageMemoryRequirements ( mVulkanRenderer.GetDevice(), mVkHiZImage[frame], &memory_requirements );
            uint32_t memory_index = UINT32_MAX;
            for ( uint32_t i = 0; i < mVulkanRenderer.GetPhysicalDeviceMemoryProperties().memoryTypeCount; ++i )
            {
                if ( ( memory_requirements.memoryTypeBits & ( 1 << i ) ) &&
                     ( ( mVulkanRenderer.GetPhysicalDeviceMemoryProperties().memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ) == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ) )
                {
                    memory_index = i;
                    break;
                }
            }
            if ( memory_index == UINT32_MAX )
            {
                throw std::runtime_error ( "Hi-Z: no suitable device-local memory type." );
            }
            VkMemoryAllocateInfo memory_allocate_info{};
            memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memory_allocate_info.allocationSize = memory_requirements.size;
            memory_allocate_info.memoryTypeIndex = memory_index;
            vkAllocateMemory ( mVulkanRenderer.GetDevice(), &memory_allocate_info, nullptr, &mVkHiZImageMemory[frame] );
            vkBindImageMemory ( mVulkanRenderer.GetDevice(), mVkHiZImage[frame], mVkHiZImageMemory[frame], 0 );

            // Full-chain sampled view (all mips) for the cull shader's textureLod.
            VkImageViewCreateInfo view_create_info{};
            view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view_create_info.image = mVkHiZImage[frame];
            view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view_create_info.format = VK_FORMAT_R32_SFLOAT;
            view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view_create_info.subresourceRange.baseMipLevel = 0;
            view_create_info.subresourceRange.levelCount = mHiZMipCount;
            view_create_info.subresourceRange.baseArrayLayer = 0;
            view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( mVulkanRenderer.GetDevice(), &view_create_info, nullptr, &mVkHiZSampleView[frame] );

            // Single-mip storage (write) + sampled (read) views per level.
            mVkHiZMipStorageViews[frame].resize ( mHiZMipCount, VK_NULL_HANDLE );
            mVkHiZMipSampleViews[frame].resize ( mHiZMipCount, VK_NULL_HANDLE );
            for ( uint32_t level = 0; level < mHiZMipCount; ++level )
            {
                VkImageViewCreateInfo mip_view = view_create_info;
                mip_view.subresourceRange.baseMipLevel = level;
                mip_view.subresourceRange.levelCount = 1;
                vkCreateImageView ( mVulkanRenderer.GetDevice(), &mip_view, nullptr, &mVkHiZMipStorageViews[frame][level] );
                vkCreateImageView ( mVulkanRenderer.GetDevice(), &mip_view, nullptr, &mVkHiZMipSampleViews[frame][level] );
            }
        }

        // NEAREST, clamped sampler with a full LOD range so the cull shader can
        // textureLod any pyramid level. hiz_build reads its source via texelFetch,
        // which bypasses sampler filtering.
        VkSamplerCreateInfo sampler_create_info{};
        sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_create_info.magFilter = VK_FILTER_NEAREST;
        sampler_create_info.minFilter = VK_FILTER_NEAREST;
        sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.minLod = 0.0f;
        sampler_create_info.maxLod = static_cast<float> ( mHiZMipCount );
        sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        vkCreateSampler ( mVulkanRenderer.GetDevice(), &sampler_create_info, nullptr, &mVkHiZSampler );

        // Build-dispatch descriptor sets. The layouts mirror hiz_build's
        // reflected sets (set 0 combined-image-sampler, set 1 storage image);
        // stageFlags = ALL matches VulkanPipeline's reflection so the sets are
        // layout-compatible with the pipeline at bind time.
        VkDescriptorSetLayoutBinding source_binding{};
        source_binding.binding = 0;
        source_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        source_binding.descriptorCount = 1;
        source_binding.stageFlags = VK_SHADER_STAGE_ALL;
        VkDescriptorSetLayoutCreateInfo source_layout_create_info{};
        source_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        source_layout_create_info.bindingCount = 1;
        source_layout_create_info.pBindings = &source_binding;
        const VkDescriptorSetLayout source_layout = mVulkanRenderer.GetDescriptorSetLayout ( source_layout_create_info );

        VkDescriptorSetLayoutBinding dest_binding{};
        dest_binding.binding = 0;
        dest_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        dest_binding.descriptorCount = 1;
        dest_binding.stageFlags = VK_SHADER_STAGE_ALL;
        VkDescriptorSetLayoutCreateInfo dest_layout_create_info{};
        dest_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dest_layout_create_info.bindingCount = 1;
        dest_layout_create_info.pBindings = &dest_binding;
        const VkDescriptorSetLayout dest_layout = mVulkanRenderer.GetDescriptorSetLayout ( dest_layout_create_info );

        // set_pairs source (sampler) + set_pairs dest (storage) build sets, plus
        // kFramesInFlight sampler sets for the cull compute's pyramid read.
        const uint32_t set_pairs = kFramesInFlight * mHiZMipCount;
        std::vector<VkDescriptorPoolSize> pool_sizes;
        pool_sizes.reserve ( 2u * set_pairs + kFramesInFlight );
        for ( uint32_t i = 0; i < set_pairs + kFramesInFlight; ++i )
        {
            pool_sizes.push_back ( { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1u } );
        }
        for ( uint32_t i = 0; i < set_pairs; ++i )
        {
            pool_sizes.push_back ( { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1u } );
        }
        mHiZDescriptorPool = CreateDescriptorPool ( mVulkanRenderer.GetDevice(), pool_sizes );

        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mHiZSourceSets[frame].resize ( mHiZMipCount, VK_NULL_HANDLE );
            mHiZDestSets[frame].resize ( mHiZMipCount, VK_NULL_HANDLE );
            for ( uint32_t level = 0; level < mHiZMipCount; ++level )
            {
                mHiZSourceSets[frame][level] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mHiZDescriptorPool, source_layout );
                VkDescriptorImageInfo source_info{};
                if ( level == 0 )
                {
                    // Level 0 reduces the scene depth (sampled in READ_ONLY).
                    source_info.sampler = mVkDepthSampler;
                    source_info.imageView = mVkDepthSampleImageView[frame];
                    source_info.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
                }
                else
                {
                    // Level k reduces Hi-Z mip k-1 (kept in GENERAL).
                    source_info.sampler = mVkHiZSampler;
                    source_info.imageView = mVkHiZMipSampleViews[frame][level - 1];
                    source_info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                }
                VkWriteDescriptorSet source_write{};
                source_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                source_write.dstSet = mHiZSourceSets[frame][level];
                source_write.dstBinding = 0;
                source_write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                source_write.descriptorCount = 1;
                source_write.pImageInfo = &source_info;

                mHiZDestSets[frame][level] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mHiZDescriptorPool, dest_layout );
                VkDescriptorImageInfo dest_info{};
                dest_info.imageView = mVkHiZMipStorageViews[frame][level];
                dest_info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                VkWriteDescriptorSet dest_write{};
                dest_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                dest_write.dstSet = mHiZDestSets[frame][level];
                dest_write.dstBinding = 0;
                dest_write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                dest_write.descriptorCount = 1;
                dest_write.pImageInfo = &dest_info;

                const VkWriteDescriptorSet writes[] = { source_write, dest_write };
                vkUpdateDescriptorSets ( mVulkanRenderer.GetDevice(), 2, writes, 0, nullptr );
            }
        }

        // Per-frame set the cull compute samples the whole pyramid through
        // (GENERAL layout, full-chain view); bound at HI_Z by Dispatch.
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mHiZCullSets[frame] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mHiZDescriptorPool, source_layout );
            VkDescriptorImageInfo cull_info{};
            cull_info.sampler = mVkHiZSampler;
            cull_info.imageView = mVkHiZSampleView[frame];
            cull_info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            VkWriteDescriptorSet cull_write{};
            cull_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            cull_write.dstSet = mHiZCullSets[frame];
            cull_write.dstBinding = 0;
            cull_write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            cull_write.descriptorCount = 1;
            cull_write.pImageInfo = &cull_info;
            vkUpdateDescriptorSets ( mVulkanRenderer.GetDevice(), 1, &cull_write, 0, nullptr );
        }
    }

    void VulkanWindow::InitializeFrameBuffers()
    {
        if ( mVkSurfaceCapabilitiesKHR.currentExtent.width == 0 ||
             mVkSurfaceCapabilitiesKHR.currentExtent.height == 0 )
        {
            std::cout << LogLevel::Debug << "Cannot create framebuffers with zero area. (" << mVkSurfaceCapabilitiesKHR.currentExtent.width << "x" << mVkSurfaceCapabilitiesKHR.currentExtent.height << ")" << std::endl;
            return;
        }
        const VkDevice device = mVulkanRenderer.GetDevice();
        const uint32_t width = mVkSurfaceCapabilitiesKHR.currentExtent.width;
        const uint32_t height = mVkSurfaceCapabilitiesKHR.currentExtent.height;

        // HDR offscreen colour image the scene renders linear radiance into, plus
        // the deferred-specular G-buffer (view normal + roughness, specular
        // weight). All three are RGBA16F colour attachments of the main pass,
        // sampled by the composite/tonemap pass, and extent-dependent.
        auto create_color_target = [&] ( VkImage & aImage, VkDeviceMemory & aMemory, VkImageView & aView )
        {
            VkImageCreateInfo image_create_info{};
            image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_create_info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            image_create_info.extent = { width, height, 1 };
            image_create_info.mipLevels = 1;
            image_create_info.arrayLayers = 1;
            image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            image_create_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            vkCreateImage ( device, &image_create_info, nullptr, &aImage );
            VkMemoryRequirements memory_requirements;
            vkGetImageMemoryRequirements ( device, aImage, &memory_requirements );
            VkMemoryAllocateInfo memory_allocate_info{};
            memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memory_allocate_info.allocationSize = memory_requirements.size;
            memory_allocate_info.memoryTypeIndex = mVulkanRenderer.FindMemoryTypeIndex ( memory_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
            vkAllocateMemory ( device, &memory_allocate_info, nullptr, &aMemory );
            vkBindImageMemory ( device, aImage, aMemory, 0 );
            VkImageViewCreateInfo view_create_info{};
            view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view_create_info.image = aImage;
            view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view_create_info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
            view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view_create_info.subresourceRange.levelCount = 1;
            view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( device, &view_create_info, nullptr, &aView );
        };
        // Create the tonemap/composite descriptor layout + pool once; the set,
        // HDR colour, G-buffer and scene framebuffer are ring-buffered one per
        // frame in flight so a frame still being composited is never overwritten.
        std::array<VkDescriptorSetLayoutBinding, 4> tonemap_layout_bindings{};
        for ( uint32_t b = 0; b < tonemap_layout_bindings.size(); ++b )
        {
            tonemap_layout_bindings[b].binding = b;
            tonemap_layout_bindings[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            tonemap_layout_bindings[b].descriptorCount = 1;
            tonemap_layout_bindings[b].stageFlags = VK_SHADER_STAGE_ALL;
        }
        VkDescriptorSetLayoutCreateInfo tonemap_layout_create_info{};
        tonemap_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        tonemap_layout_create_info.bindingCount = static_cast<uint32_t> ( tonemap_layout_bindings.size() );
        tonemap_layout_create_info.pBindings = tonemap_layout_bindings.data();
        const VkDescriptorSetLayout tonemap_layout = mVulkanRenderer.GetDescriptorSetLayout ( tonemap_layout_create_info );
        // One pool-size entry per frame in flight: CreateDescriptorPool derives
        // maxSets from the entry count, so kFramesInFlight entries of 4 samplers
        // each yields maxSets=kFramesInFlight with room for N*4 samplers.
        mTonemapDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 } ) );

        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            create_color_target ( mVkHdrColorImage[frame], mVkHdrColorImageMemory[frame], mVkHdrColorImageView[frame] );
            create_color_target ( mVkGNormalRoughImage[frame], mVkGNormalRoughImageMemory[frame], mVkGNormalRoughImageView[frame] );
            create_color_target ( mVkGSpecWeightImage[frame], mVkGSpecWeightImageMemory[frame], mVkGSpecWeightImageView[frame] );

            // Scene framebuffer: HDR colour + the two G-buffer attachments + this
            // frame's depth-stencil, drawn with the main render pass.
            std::array<VkImageView, 4> hdr_attachments { { mVkHdrColorImageView[frame], mVkGNormalRoughImageView[frame], mVkGSpecWeightImageView[frame], mVkDepthStencilImageView[frame] } };
            VkFramebufferCreateInfo hdr_framebuffer_create_info{};
            hdr_framebuffer_create_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            hdr_framebuffer_create_info.renderPass = mVkRenderPass;
            hdr_framebuffer_create_info.attachmentCount = static_cast<uint32_t> ( hdr_attachments.size() );
            hdr_framebuffer_create_info.pAttachments = hdr_attachments.data();
            hdr_framebuffer_create_info.width = width;
            hdr_framebuffer_create_info.height = height;
            hdr_framebuffer_create_info.layers = 1;
            vkCreateFramebuffer ( device, &hdr_framebuffer_create_info, nullptr, &mVkHdrFramebuffer[frame] );

            // Tonemap/composite descriptor set (set 0): this frame's HDR colour
            // (binding 0) plus the deferred G-buffer normal+roughness (1),
            // specular weight (2) and scene depth (3) sampled by tonemap.frag.
            mTonemapDescriptorSet[frame] = CreateDescriptorSet ( device, mTonemapDescriptorPool, tonemap_layout );
            const VkImageView tonemap_views[4] = { mVkHdrColorImageView[frame], mVkGNormalRoughImageView[frame], mVkGSpecWeightImageView[frame], mVkDepthSampleImageView[frame] };
            const VkSampler tonemap_samplers[4] = { mVkHdrSampler, mVkDepthSampler, mVkDepthSampler, mVkDepthSampler };
            std::array<VkDescriptorImageInfo, 4> tonemap_image_infos{};
            std::array<VkWriteDescriptorSet, 4> tonemap_writes{};
            for ( uint32_t b = 0; b < 4; ++b )
            {
                tonemap_image_infos[b].sampler = tonemap_samplers[b];
                tonemap_image_infos[b].imageView = tonemap_views[b];
                tonemap_image_infos[b].imageLayout = ( b == 3 ) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                tonemap_writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                tonemap_writes[b].dstSet = mTonemapDescriptorSet[frame];
                tonemap_writes[b].dstBinding = b;
                tonemap_writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                tonemap_writes[b].descriptorCount = 1;
                tonemap_writes[b].pImageInfo = &tonemap_image_infos[b];
            }
            vkUpdateDescriptorSets ( device, 4, tonemap_writes.data(), 0, nullptr );
        }

        // Tonemap framebuffers: one per swapchain image (colour only), drawn with
        // the tonemap render pass. Not ring-buffered — these track the swapchain
        // images, which the acquire index already rotates through.
        mVkFramebuffers.resize ( mSwapchainImageCount );
        for ( uint32_t i = 0; i < mSwapchainImageCount; ++i )
        {
            VkFramebufferCreateInfo framebuffer_create_info{};
            framebuffer_create_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebuffer_create_info.renderPass = mVkTonemapRenderPass;
            framebuffer_create_info.attachmentCount = 1;
            framebuffer_create_info.pAttachments = &mVkSwapchainImageViews[i];
            framebuffer_create_info.width = width;
            framebuffer_create_info.height = height;
            framebuffer_create_info.layers = 1;
            vkCreateFramebuffer ( device, &framebuffer_create_info, nullptr, &mVkFramebuffers[i] );
        }
    }

    void VulkanWindow::InitializeRenderPass()
    {
        uint32_t surface_format_count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR ( mVulkanRenderer.GetPhysicalDevice(), mVkSurfaceKHR, &surface_format_count, nullptr );
        if ( surface_format_count == 0 )
        {
            std::ostringstream stream;
            stream << "Physical device reports no surface formats.";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }

        std::vector<VkSurfaceFormatKHR> surface_format_list ( surface_format_count );
        vkGetPhysicalDeviceSurfaceFormatsKHR (
            mVulkanRenderer.GetPhysicalDevice(),
            mVkSurfaceKHR,
            &surface_format_count,
            surface_format_list.data() );

        if ( surface_format_list[0].format == VK_FORMAT_UNDEFINED )
        {
            mVkSurfaceFormatKHR.format = VK_FORMAT_B8G8R8A8_UNORM;
            mVkSurfaceFormatKHR.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        }
        else
        {
            // Prefer a UNORM (non-sRGB) surface so the fragment shader's own sRGB
            // encode is the only gamma applied, keeping brightness consistent with
            // the OpenGL path (which does not enable GL_FRAMEBUFFER_SRGB). Fall
            // back to the driver's first advertised format.
            mVkSurfaceFormatKHR = surface_format_list[0];
            for ( const VkSurfaceFormatKHR& candidate : surface_format_list )
            {
                if ( ( candidate.format == VK_FORMAT_B8G8R8A8_UNORM ) ||
                     ( candidate.format == VK_FORMAT_R8G8B8A8_UNORM ) )
                {
                    mVkSurfaceFormatKHR = candidate;
                    break;
                }
            }
        }
        std::array<VkFormat, 5> try_formats
        {
            {
                VK_FORMAT_D32_SFLOAT_S8_UINT,
                VK_FORMAT_D24_UNORM_S8_UINT,
                VK_FORMAT_D16_UNORM_S8_UINT,
                VK_FORMAT_D32_SFLOAT,
                VK_FORMAT_D16_UNORM
            }
        };
        for ( auto format : try_formats )
        {
            VkFormatProperties format_properties{};
            vkGetPhysicalDeviceFormatProperties ( mVulkanRenderer.GetPhysicalDevice(), format, &format_properties );
            if ( format_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT )
            {
                mVkDepthStencilFormat = format;
                break;
            }
        }

        if ( std::find ( try_formats.begin(), try_formats.end(), mVkDepthStencilFormat ) == try_formats.end() )
        {
            std::ostringstream stream;
            stream << "Unable to find a suitable depth stencil format";
            std::cout << LogLevel::Error << stream.str() << std::endl;
            throw std::runtime_error ( stream.str().c_str() );
        }

        std::array<VkAttachmentDescription, 4> attachment_descriptions{ {} };
        // Attachments 0..2 are the RGBA16F scene colour + deferred G-buffer (view
        // normal + roughness, specular weight); all cleared, stored and left in
        // SHADER_READ_ONLY for the composite/tonemap pass. Attachment 3 is depth.
        for ( uint32_t c = 0; c < 3; ++c )
        {
            attachment_descriptions[c].flags = 0;
            attachment_descriptions[c].format = VK_FORMAT_R16G16B16A16_SFLOAT;
            attachment_descriptions[c].samples = VK_SAMPLE_COUNT_1_BIT;
            attachment_descriptions[c].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment_descriptions[c].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment_descriptions[c].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment_descriptions[c].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment_descriptions[c].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachment_descriptions[c].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }

        attachment_descriptions[3].flags = 0;
        attachment_descriptions[3].format = mVkDepthStencilFormat;
        attachment_descriptions[3].samples = VK_SAMPLE_COUNT_1_BIT;
        attachment_descriptions[3].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        // STORE (was DONT_CARE) so the depth pre-pass's depth survives the render
        // pass and can be sampled by the Hi-Z pyramid builder (and the SSR
        // composite) afterwards. The shading pass re-clears depth on load, so
        // this only preserves the pre-pass result for the compute reduce.
        attachment_descriptions[3].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment_descriptions[3].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment_descriptions[3].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment_descriptions[3].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachment_descriptions[3].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        std::array<VkAttachmentReference, 3> color_attachment_references{};
        for ( uint32_t c = 0; c < 3; ++c )
        {
            color_attachment_references[c].attachment = c;
            color_attachment_references[c].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }

        VkAttachmentReference depth_stencil_attachment_reference{};
        depth_stencil_attachment_reference.attachment = 3;
        depth_stencil_attachment_reference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        std::array<VkSubpassDescription, 1> subpass_descriptions{};
        subpass_descriptions[0].flags = 0;
        subpass_descriptions[0].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass_descriptions[0].inputAttachmentCount = 0;
        subpass_descriptions[0].pInputAttachments = nullptr;
        subpass_descriptions[0].colorAttachmentCount = static_cast<uint32_t> ( color_attachment_references.size() );
        subpass_descriptions[0].pColorAttachments = color_attachment_references.data();
        subpass_descriptions[0].pResolveAttachments = nullptr;
        subpass_descriptions[0].pDepthStencilAttachment = &depth_stencil_attachment_reference;
        subpass_descriptions[0].preserveAttachmentCount = 0;
        subpass_descriptions[0].pPreserveAttachments = nullptr;

        std::array<VkSubpassDependency, 2> subpass_dependencies{};
        // Cover both the colour attachments and the depth attachment. The depth
        // target is ring-buffered per frame in flight, so a reused slot's layout
        // transition + loadOp clear (EARLY/LATE_FRAGMENT_TESTS,
        // DEPTH_STENCIL_ATTACHMENT_WRITE) must be ordered after the previous
        // frame's depth writes; without the depth stages/access here the
        // write-after-write is a real hazard once frames overlap (surfaced by
        // synchronization validation).
        subpass_dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        subpass_dependencies[0].dstSubpass = 0;
        subpass_dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        subpass_dependencies[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        subpass_dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        subpass_dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        // Make the HDR colour writes available/visible to the tonemap pass's
        // fragment-shader sample of this image.
        subpass_dependencies[1].srcSubpass = 0;
        subpass_dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        subpass_dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        subpass_dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        subpass_dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        subpass_dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo render_pass_create_info{};
        render_pass_create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        render_pass_create_info.attachmentCount = static_cast<uint32_t> ( attachment_descriptions.size() );
        render_pass_create_info.pAttachments = attachment_descriptions.data();
        render_pass_create_info.dependencyCount = static_cast<uint32_t> ( subpass_dependencies.size() );
        render_pass_create_info.pDependencies = subpass_dependencies.data();
        render_pass_create_info.subpassCount = static_cast<uint32_t> ( subpass_descriptions.size() );
        render_pass_create_info.pSubpasses = subpass_descriptions.data();
        vkCreateRenderPass ( mVulkanRenderer.GetDevice(), &render_pass_create_info, nullptr, &mVkRenderPass );

        // Early-Z shading render pass: identical attachments, but the depth
        // attachment LOADs the depth pre-pass result (which BuildHiZPyramid
        // leaves in ATTACHMENT_OPTIMAL) instead of clearing, so the shading pass
        // reuses it for early depth rejection. Colour still clears (the pre-pass
        // wrote only throwaway sentinels). Layouts differ from mVkRenderPass but
        // attachment formats/counts match, so the two are render-pass compatible.
        attachment_descriptions[3].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment_descriptions[3].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        vkCreateRenderPass ( mVulkanRenderer.GetDevice(), &render_pass_create_info, nullptr, &mVkShadingRenderPass );
        attachment_descriptions[3].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachment_descriptions[3].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        // --- Tonemap resolve resources (extent-independent) ---------------------
        // Linear sampler for the HDR colour image (clamp; no depth comparison).
        VkSamplerCreateInfo hdr_sampler_create_info{};
        hdr_sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        hdr_sampler_create_info.magFilter = VK_FILTER_LINEAR;
        hdr_sampler_create_info.minFilter = VK_FILTER_LINEAR;
        hdr_sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        hdr_sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        hdr_sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        hdr_sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        hdr_sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        hdr_sampler_create_info.maxLod = 1.0f;
        vkCreateSampler ( mVulkanRenderer.GetDevice(), &hdr_sampler_create_info, nullptr, &mVkHdrSampler );

        // Tonemap render pass: one swapchain colour attachment, no depth. The
        // fullscreen pass overwrites every pixel (loadOp DONT_CARE) and leaves
        // the result ready to present.
        VkAttachmentDescription tonemap_attachment{};
        tonemap_attachment.format = mVkSurfaceFormatKHR.format;
        tonemap_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        tonemap_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        tonemap_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        tonemap_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        tonemap_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        tonemap_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        tonemap_attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference tonemap_color_reference{};
        tonemap_color_reference.attachment = 0;
        tonemap_color_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription tonemap_subpass{};
        tonemap_subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        tonemap_subpass.colorAttachmentCount = 1;
        tonemap_subpass.pColorAttachments = &tonemap_color_reference;
        VkSubpassDependency tonemap_dependency{};
        tonemap_dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        tonemap_dependency.dstSubpass = 0;
        tonemap_dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        tonemap_dependency.srcAccessMask = 0;
        tonemap_dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        tonemap_dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo tonemap_render_pass_create_info{};
        tonemap_render_pass_create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        tonemap_render_pass_create_info.attachmentCount = 1;
        tonemap_render_pass_create_info.pAttachments = &tonemap_attachment;
        tonemap_render_pass_create_info.subpassCount = 1;
        tonemap_render_pass_create_info.pSubpasses = &tonemap_subpass;
        tonemap_render_pass_create_info.dependencyCount = 1;
        tonemap_render_pass_create_info.pDependencies = &tonemap_dependency;
        vkCreateRenderPass ( mVulkanRenderer.GetDevice(), &tonemap_render_pass_create_info, nullptr, &mVkTonemapRenderPass );
    }

    void VulkanWindow::FinalizeRenderPass()
    {
        if ( mVkRenderPass != VK_NULL_HANDLE )
        {
            vkDestroyRenderPass ( mVulkanRenderer.GetDevice(), mVkRenderPass, nullptr );
            mVkRenderPass = VK_NULL_HANDLE;
        }
        if ( mVkShadingRenderPass != VK_NULL_HANDLE )
        {
            vkDestroyRenderPass ( mVulkanRenderer.GetDevice(), mVkShadingRenderPass, nullptr );
            mVkShadingRenderPass = VK_NULL_HANDLE;
        }
        if ( mVkTonemapRenderPass != VK_NULL_HANDLE )
        {
            vkDestroyRenderPass ( mVulkanRenderer.GetDevice(), mVkTonemapRenderPass, nullptr );
            mVkTonemapRenderPass = VK_NULL_HANDLE;
        }
        if ( mVkHdrSampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( mVulkanRenderer.GetDevice(), mVkHdrSampler, nullptr );
            mVkHdrSampler = VK_NULL_HANDLE;
        }
    }

    void VulkanWindow::InitializeMatrices()
    {
        VkDescriptorSetLayoutCreateInfo matrices_descriptor_set_layout_create_info{};
        matrices_descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        matrices_descriptor_set_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding matrices_descriptor_set_layout_binding{};
        matrices_descriptor_set_layout_binding.binding = 0;
        matrices_descriptor_set_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        matrices_descriptor_set_layout_binding.descriptorCount = 1;
        // we're assuming only vertex shaders will access matrices for now
        //matrices_descriptor_set_layout_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        matrices_descriptor_set_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        matrices_descriptor_set_layout_binding.pImmutableSamplers = nullptr;
        matrices_descriptor_set_layout_create_info.pBindings = &matrices_descriptor_set_layout_binding;

        // One uniform buffer + descriptor set per frame in flight; the pool is
        // sized for kFramesInFlight sets (CreateDescriptorPool derives maxSets
        // from the number of pool-size entries).
        mMatricesDescriptorPool = CreateDescriptorPool ( mVulkanRenderer.GetDevice(), std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mMatrices[i].Initialize (
                sizeof ( float ) * 16 * 2,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
            mMatricesDescriptorSets[i] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mMatricesDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( matrices_descriptor_set_layout_create_info ) );
            VkDescriptorBufferInfo descriptor_buffer_info{};
            descriptor_buffer_info.buffer = mMatrices[i].GetBuffer();
            descriptor_buffer_info.offset = 0;
            descriptor_buffer_info.range = mMatrices[i].GetSize();
            VkWriteDescriptorSet write_descriptor_set{};
            write_descriptor_set.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write_descriptor_set.pNext = nullptr;
            write_descriptor_set.dstSet = mMatricesDescriptorSets[i];
            write_descriptor_set.dstBinding = 0;
            write_descriptor_set.dstArrayElement = 0;
            write_descriptor_set.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write_descriptor_set.descriptorCount = 1;
            write_descriptor_set.pBufferInfo = &descriptor_buffer_info;
            write_descriptor_set.pImageInfo = nullptr;
            write_descriptor_set.pTexelBufferView = nullptr;
            vkUpdateDescriptorSets ( mVulkanRenderer.GetDevice(), 1, &write_descriptor_set, 0, nullptr );
        }
        mMatricesDescriptorSet = mMatricesDescriptorSets[0];
    }

    void VulkanWindow::FinalizeMatrices()
    {
        DestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mMatricesDescriptorPool );
        for ( VulkanBuffer& buffer : mMatrices )
        {
            buffer.Finalize();
        }
    }

    void VulkanWindow::InitializeLights()
    {
        VkDescriptorSetLayoutCreateInfo lights_descriptor_set_layout_create_info{};
        lights_descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        lights_descriptor_set_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding lights_descriptor_set_layout_binding{};
        lights_descriptor_set_layout_binding.binding = 0;
        lights_descriptor_set_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        lights_descriptor_set_layout_binding.descriptorCount = 1;
        lights_descriptor_set_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        lights_descriptor_set_layout_binding.pImmutableSamplers = nullptr;
        lights_descriptor_set_layout_create_info.pBindings = &lights_descriptor_set_layout_binding;

        // Per-frame Lights is a persistent storage buffer (SSBO): the light cap
        // is large (MAX_LIGHTS_PER_FRAME) so it no longer fits a uniform buffer.
        // One buffer + descriptor set per frame in flight.
        const GpuLightsHeader empty_header{};
        mLightsDescriptorPool = CreateDescriptorPool ( mVulkanRenderer.GetDevice(), std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mLights[i].Initialize (
                GpuLightsBufferSize,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                nullptr );
            // Zero the header so a frame that draws before SetLights reads no lights.
            mLights[i].WriteMemory ( 0, sizeof ( empty_header ), &empty_header );
            mLightsDescriptorSets[i] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mLightsDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( lights_descriptor_set_layout_create_info ) );
            VkDescriptorBufferInfo descriptor_buffer_info{};
            descriptor_buffer_info.buffer = mLights[i].GetBuffer();
            descriptor_buffer_info.offset = 0;
            descriptor_buffer_info.range = mLights[i].GetSize();
            VkWriteDescriptorSet write_descriptor_set{};
            write_descriptor_set.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write_descriptor_set.pNext = nullptr;
            write_descriptor_set.dstSet = mLightsDescriptorSets[i];
            write_descriptor_set.dstBinding = 0;
            write_descriptor_set.dstArrayElement = 0;
            write_descriptor_set.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write_descriptor_set.descriptorCount = 1;
            write_descriptor_set.pBufferInfo = &descriptor_buffer_info;
            write_descriptor_set.pImageInfo = nullptr;
            write_descriptor_set.pTexelBufferView = nullptr;
            vkUpdateDescriptorSets ( mVulkanRenderer.GetDevice(), 1, &write_descriptor_set, 0, nullptr );
        }
        mLightsDescriptorSet = mLightsDescriptorSets[0];
    }

    void VulkanWindow::FinalizeLights()
    {
        DestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mLightsDescriptorPool );
        for ( VulkanBuffer& buffer : mLights )
        {
            buffer.Finalize();
        }
    }

    void VulkanWindow::InitializeClusterParams()
    {
        GpuClusterParams empty{};

        VkDescriptorSetLayoutCreateInfo cluster_params_descriptor_set_layout_create_info{};
        cluster_params_descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        cluster_params_descriptor_set_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding cluster_params_descriptor_set_layout_binding{};
        cluster_params_descriptor_set_layout_binding.binding = 0;
        cluster_params_descriptor_set_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        cluster_params_descriptor_set_layout_binding.descriptorCount = 1;
        cluster_params_descriptor_set_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        cluster_params_descriptor_set_layout_binding.pImmutableSamplers = nullptr;
        cluster_params_descriptor_set_layout_create_info.pBindings = &cluster_params_descriptor_set_layout_binding;

        mClusterParamsDescriptorPool = CreateDescriptorPool ( mVulkanRenderer.GetDevice(), std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mClusterParams[i].Initialize (
                sizeof ( GpuClusterParams ),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &empty );
            mClusterParamsDescriptorSets[i] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mClusterParamsDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( cluster_params_descriptor_set_layout_create_info ) );
            VkDescriptorBufferInfo descriptor_buffer_info{};
            descriptor_buffer_info.buffer = mClusterParams[i].GetBuffer();
            descriptor_buffer_info.offset = 0;
            descriptor_buffer_info.range = mClusterParams[i].GetSize();
            VkWriteDescriptorSet write_descriptor_set{};
            write_descriptor_set.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write_descriptor_set.pNext = nullptr;
            write_descriptor_set.dstSet = mClusterParamsDescriptorSets[i];
            write_descriptor_set.dstBinding = 0;
            write_descriptor_set.dstArrayElement = 0;
            write_descriptor_set.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write_descriptor_set.descriptorCount = 1;
            write_descriptor_set.pBufferInfo = &descriptor_buffer_info;
            write_descriptor_set.pImageInfo = nullptr;
            write_descriptor_set.pTexelBufferView = nullptr;
            vkUpdateDescriptorSets ( mVulkanRenderer.GetDevice(), 1, &write_descriptor_set, 0, nullptr );
        }
        mClusterParamsDescriptorSet = mClusterParamsDescriptorSets[0];
    }

    void VulkanWindow::FinalizeClusterParams()
    {
        DestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mClusterParamsDescriptorPool );
        for ( VulkanBuffer& buffer : mClusterParams )
        {
            buffer.Finalize();
        }
    }

    void VulkanWindow::InitializeGlobals()
    {
        GpuGlobals empty{};

        VkDescriptorSetLayoutCreateInfo globals_descriptor_set_layout_create_info{};
        globals_descriptor_set_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        globals_descriptor_set_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding globals_descriptor_set_layout_binding{};
        globals_descriptor_set_layout_binding.binding = 0;
        globals_descriptor_set_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        globals_descriptor_set_layout_binding.descriptorCount = 1;
        globals_descriptor_set_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        globals_descriptor_set_layout_binding.pImmutableSamplers = nullptr;
        globals_descriptor_set_layout_create_info.pBindings = &globals_descriptor_set_layout_binding;

        mGlobalsDescriptorPool = CreateDescriptorPool ( mVulkanRenderer.GetDevice(), std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mGlobals[i].Initialize (
                sizeof ( GpuGlobals ),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &empty );
            mGlobalsDescriptorSets[i] = CreateDescriptorSet ( mVulkanRenderer.GetDevice(), mGlobalsDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( globals_descriptor_set_layout_create_info ) );
            VkDescriptorBufferInfo descriptor_buffer_info{};
            descriptor_buffer_info.buffer = mGlobals[i].GetBuffer();
            descriptor_buffer_info.offset = 0;
            descriptor_buffer_info.range = mGlobals[i].GetSize();
            VkWriteDescriptorSet write_descriptor_set{};
            write_descriptor_set.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write_descriptor_set.pNext = nullptr;
            write_descriptor_set.dstSet = mGlobalsDescriptorSets[i];
            write_descriptor_set.dstBinding = 0;
            write_descriptor_set.dstArrayElement = 0;
            write_descriptor_set.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write_descriptor_set.descriptorCount = 1;
            write_descriptor_set.pBufferInfo = &descriptor_buffer_info;
            write_descriptor_set.pImageInfo = nullptr;
            write_descriptor_set.pTexelBufferView = nullptr;
            vkUpdateDescriptorSets ( mVulkanRenderer.GetDevice(), 1, &write_descriptor_set, 0, nullptr );
        }
        mGlobalsDescriptorSet = mGlobalsDescriptorSets[0];
    }

    void VulkanWindow::FinalizeGlobals()
    {
        DestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mGlobalsDescriptorPool );
        for ( VulkanBuffer& buffer : mGlobals )
        {
            buffer.Finalize();
        }
    }

    void VulkanWindow::SetGlobals ( const GpuGlobals& aGlobals )
    {
        mGlobals[mFrameIndex].WriteMemory ( 0, sizeof ( GpuGlobals ), &aGlobals );
    }

    void VulkanWindow::FinalizeEnvironmentMap()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        if ( mEnvDescriptorPool != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorPool ( device, mEnvDescriptorPool, nullptr );
            mEnvDescriptorPool = VK_NULL_HANDLE;
            mEnvDescriptorSet = VK_NULL_HANDLE;
        }
        if ( mVkEnvSampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( device, mVkEnvSampler, nullptr );
            mVkEnvSampler = VK_NULL_HANDLE;
        }
        if ( mVkEnvImageView != VK_NULL_HANDLE )
        {
            vkDestroyImageView ( device, mVkEnvImageView, nullptr );
            mVkEnvImageView = VK_NULL_HANDLE;
        }
        if ( mVkEnvImage != VK_NULL_HANDLE )
        {
            vkDestroyImage ( device, mVkEnvImage, nullptr );
            mVkEnvImage = VK_NULL_HANDLE;
        }
        if ( mVkEnvImageMemory != VK_NULL_HANDLE )
        {
            vkFreeMemory ( device, mVkEnvImageMemory, nullptr );
            mVkEnvImageMemory = VK_NULL_HANDLE;
        }
    }

    void VulkanWindow::InitializePrefilteredEnvironment()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        // Persistent descriptor set (1 combined image sampler, VK_SHADER_STAGE_ALL)
        // repointed at the prefiltered image whenever the environment changes, so
        // the shading pass can always bind PREFILTERED_ENVIRONMENT.
        VkDescriptorSetLayoutCreateInfo layout_create_info{};
        layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding layout_binding{};
        layout_binding.binding = 0;
        layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        layout_binding.descriptorCount = 1;
        layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        layout_create_info.pBindings = &layout_binding;
        mPrefilteredEnvDescriptorPool = CreateDescriptorPool ( device, {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}} );
        mPrefilteredEnvDescriptorSet = CreateDescriptorSet ( device, mPrefilteredEnvDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( layout_create_info ) );
        // Start with the 1x1 dummy so shading binds a valid set before any env;
        // the shader's textureSize gate then keeps the flat ambient specular.
        UpdatePrefilteredEnvironmentImage ( nullptr );
    }

    void VulkanWindow::UpdatePrefilteredEnvironmentImage ( const Texture* aEnvironmentMap )
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        // CPU mip data: the real GGX-prefiltered chain when an environment is
        // provided, otherwise a single 1x1 opaque-black texel (the "no env"
        // sentinel the shader detects via textureSize).
        std::vector<std::vector<float>> mips;
        uint32_t face_size = 1;
        uint32_t mip_count = 1;
        if ( aEnvironmentMap != nullptr &&
             PrefilterEnvironmentCube ( *aEnvironmentMap, settings.mPrefilteredEnvironmentFaceSize,
                                        settings.mPrefilteredEnvironmentMipCount, mips ) )
        {
            face_size = settings.mPrefilteredEnvironmentFaceSize;
            mip_count = static_cast<uint32_t> ( mips.size() );
        }
        else
        {
            // 1x1x6 opaque-black cube: the "no environment" sentinel the shader
            // detects via textureSize.
            std::vector<float> dummy ( static_cast<size_t> ( 6 ) * 4, 0.0f );
            for ( int face = 0; face < 6; ++face )
            {
                dummy[static_cast<size_t> ( face ) * 4 + 3] = 1.0f;
            }
            mips.assign ( 1, dummy );
        }

        // Release the previous image/view/sampler (keep the descriptor set/pool).
        vkDeviceWaitIdle ( device );
        if ( mVkPrefilteredEnvSampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( device, mVkPrefilteredEnvSampler, nullptr );
            mVkPrefilteredEnvSampler = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvImageView != VK_NULL_HANDLE )
        {
            vkDestroyImageView ( device, mVkPrefilteredEnvImageView, nullptr );
            mVkPrefilteredEnvImageView = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvImage != VK_NULL_HANDLE )
        {
            vkDestroyImage ( device, mVkPrefilteredEnvImage, nullptr );
            mVkPrefilteredEnvImage = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvImageMemory != VK_NULL_HANDLE )
        {
            vkFreeMemory ( device, mVkPrefilteredEnvImageMemory, nullptr );
            mVkPrefilteredEnvImageMemory = VK_NULL_HANDLE;
        }

        // Device-local mipped RGBA32F cube image (RGBA because 3-channel 32F is
        // not a guaranteed sampled format); six array layers, cube-compatible.
        VkImageCreateInfo image_create_info{};
        image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_create_info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        image_create_info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        image_create_info.imageType = VK_IMAGE_TYPE_2D;
        image_create_info.extent = { face_size, face_size, 1 };
        image_create_info.mipLevels = mip_count;
        image_create_info.arrayLayers = 6;
        image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_create_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        vkCreateImage ( device, &image_create_info, nullptr, &mVkPrefilteredEnvImage );
        VkMemoryRequirements memory_requirements;
        vkGetImageMemoryRequirements ( device, mVkPrefilteredEnvImage, &memory_requirements );
        VkMemoryAllocateInfo memory_allocate_info{};
        memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        memory_allocate_info.allocationSize = memory_requirements.size;
        memory_allocate_info.memoryTypeIndex = mVulkanRenderer.FindMemoryTypeIndex ( memory_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
        vkAllocateMemory ( device, &memory_allocate_info, nullptr, &mVkPrefilteredEnvImageMemory );
        vkBindImageMemory ( device, mVkPrefilteredEnvImage, mVkPrefilteredEnvImageMemory, 0 );

        VkImageViewCreateInfo view_create_info{};
        view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_create_info.image = mVkPrefilteredEnvImage;
        view_create_info.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        view_create_info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_create_info.subresourceRange.levelCount = mip_count;
        view_create_info.subresourceRange.layerCount = 6;
        vkCreateImageView ( device, &view_create_info, nullptr, &mVkPrefilteredEnvImageView );

        // Trilinear sampler so roughness selects and blends across mips. Cube
        // sampling is seamless across faces; all address modes clamp.
        VkSamplerCreateInfo sampler_create_info{};
        sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_create_info.magFilter = VK_FILTER_LINEAR;
        sampler_create_info.minFilter = VK_FILTER_LINEAR;
        sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.minLod = 0.0f;
        sampler_create_info.maxLod = static_cast<float> ( mip_count - 1 );
        sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        vkCreateSampler ( device, &sampler_create_info, nullptr, &mVkPrefilteredEnvSampler );

        // Staging buffer holding every mip level back to back.
        VkDeviceSize staging_size = 0;
        for ( const std::vector<float>& level : mips )
        {
            staging_size += static_cast<VkDeviceSize> ( level.size() ) * sizeof ( float );
        }
        VkBuffer staging_buffer{};
        VkDeviceMemory staging_memory{};
        VkBufferCreateInfo buffer_create_info{};
        buffer_create_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_create_info.size = staging_size;
        buffer_create_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        buffer_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        vkCreateBuffer ( device, &buffer_create_info, nullptr, &staging_buffer );
        VkMemoryRequirements buffer_requirements;
        vkGetBufferMemoryRequirements ( device, staging_buffer, &buffer_requirements );
        VkMemoryAllocateInfo buffer_allocate_info{};
        buffer_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        buffer_allocate_info.allocationSize = buffer_requirements.size;
        buffer_allocate_info.memoryTypeIndex = mVulkanRenderer.FindMemoryTypeIndex ( buffer_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
        vkAllocateMemory ( device, &buffer_allocate_info, nullptr, &staging_memory );
        vkBindBufferMemory ( device, staging_buffer, staging_memory, 0 );

        void* mapped = nullptr;
        vkMapMemory ( device, staging_memory, 0, staging_size, 0, &mapped );
        std::vector<VkBufferImageCopy> copies ( mips.size() );
        VkDeviceSize offset = 0;
        char* dst = static_cast<char*> ( mapped );
        for ( uint32_t level = 0; level < mips.size(); ++level )
        {
            const VkDeviceSize bytes = static_cast<VkDeviceSize> ( mips[level].size() ) * sizeof ( float );
            std::memcpy ( dst + offset, mips[level].data(), static_cast<size_t> ( bytes ) );
            VkBufferImageCopy& copy = copies[level];
            copy = {};
            copy.bufferOffset = offset;
            copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copy.imageSubresource.mipLevel = level;
            copy.imageSubresource.layerCount = 6;
            copy.imageExtent = { std::max<uint32_t> ( 1, face_size >> level ),
                                 std::max<uint32_t> ( 1, face_size >> level ), 1
                               };
            offset += bytes;
        }
        vkUnmapMemory ( device, staging_memory );

        VkCommandBuffer command_buffer = mVulkanRenderer.BeginSingleTimeCommands();
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = mVkPrefilteredEnvImage;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = mip_count;
        barrier.subresourceRange.layerCount = 6;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier ( command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier );
        vkCmdCopyBufferToImage ( command_buffer, staging_buffer, mVkPrefilteredEnvImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t> ( copies.size() ), copies.data() );
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier );
        mVulkanRenderer.EndSingleTimeCommands ( command_buffer );
        vkDestroyBuffer ( device, staging_buffer, nullptr );
        vkFreeMemory ( device, staging_memory, nullptr );

        // Repoint the persistent descriptor set at the new image/sampler.
        VkDescriptorImageInfo image_info{};
        image_info.sampler = mVkPrefilteredEnvSampler;
        image_info.imageView = mVkPrefilteredEnvImageView;
        image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = mPrefilteredEnvDescriptorSet;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = 1;
        write.pImageInfo = &image_info;
        vkUpdateDescriptorSets ( device, 1, &write, 0, nullptr );
    }

    void VulkanWindow::FinalizePrefilteredEnvironment()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        if ( mPrefilteredEnvDescriptorPool != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorPool ( device, mPrefilteredEnvDescriptorPool, nullptr );
            mPrefilteredEnvDescriptorPool = VK_NULL_HANDLE;
            mPrefilteredEnvDescriptorSet = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvSampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( device, mVkPrefilteredEnvSampler, nullptr );
            mVkPrefilteredEnvSampler = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvImageView != VK_NULL_HANDLE )
        {
            vkDestroyImageView ( device, mVkPrefilteredEnvImageView, nullptr );
            mVkPrefilteredEnvImageView = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvImage != VK_NULL_HANDLE )
        {
            vkDestroyImage ( device, mVkPrefilteredEnvImage, nullptr );
            mVkPrefilteredEnvImage = VK_NULL_HANDLE;
        }
        if ( mVkPrefilteredEnvImageMemory != VK_NULL_HANDLE )
        {
            vkFreeMemory ( device, mVkPrefilteredEnvImageMemory, nullptr );
            mVkPrefilteredEnvImageMemory = VK_NULL_HANDLE;
        }
    }

    void VulkanWindow::SetEnvironmentMap ( const Texture* aEnvironmentMap )
    {
        // Upload only when the source changes (it is handed in every frame). A 4K
        // HDR re-upload is far too expensive to repeat per frame.
        if ( aEnvironmentMap == mEnvironmentTexture )
        {
            return;
        }
        mEnvironmentTexture = aEnvironmentMap;
        if ( aEnvironmentMap == nullptr )
        {
            return;
        }
        const VkDevice device = mVulkanRenderer.GetDevice();
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        // Compile the skybox pipeline the first time a scene provides an env.
        if ( !mSkyboxLoaded )
        {
            mSkyboxPipeline.LoadBuiltin ( BuiltinProgram::SKYBOX );
            mSkyboxLoaded = true;
        }
        const uint32_t width = aEnvironmentMap->GetWidth();
        const uint32_t height = aEnvironmentMap->GetHeight();
        if ( width == 0 || height == 0 )
        {
            return;
        }
        // Release any previous environment (scene swap) before rebuilding.
        vkDeviceWaitIdle ( device );
        FinalizeEnvironmentMap();

        // Resample the equirect HDR into a cube map for the skybox (uniform
        // angular resolution, seamless edges, no pole distortion). One sharp mip;
        // PrefilterEnvironmentCube with mip count 1 is a plain resample.
        std::vector<std::vector<float>> env_faces;
        if ( !PrefilterEnvironmentCube ( *aEnvironmentMap, settings.mSkyboxEnvironmentFaceSize, 1, env_faces ) )
        {
            return;
        }
        const uint32_t face_size = settings.mSkyboxEnvironmentFaceSize;

        // Device-local RGBA32F cube image (RGBA because 3-channel 32F is not a
        // guaranteed sampled format); six array layers, cube-compatible.
        VkImageCreateInfo image_create_info{};
        image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_create_info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        image_create_info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        image_create_info.imageType = VK_IMAGE_TYPE_2D;
        image_create_info.extent = { face_size, face_size, 1 };
        image_create_info.mipLevels = 1;
        image_create_info.arrayLayers = 6;
        image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_create_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        vkCreateImage ( device, &image_create_info, nullptr, &mVkEnvImage );
        VkMemoryRequirements memory_requirements;
        vkGetImageMemoryRequirements ( device, mVkEnvImage, &memory_requirements );
        VkMemoryAllocateInfo memory_allocate_info{};
        memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        memory_allocate_info.allocationSize = memory_requirements.size;
        memory_allocate_info.memoryTypeIndex = mVulkanRenderer.FindMemoryTypeIndex ( memory_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
        vkAllocateMemory ( device, &memory_allocate_info, nullptr, &mVkEnvImageMemory );
        vkBindImageMemory ( device, mVkEnvImage, mVkEnvImageMemory, 0 );

        VkImageViewCreateInfo view_create_info{};
        view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_create_info.image = mVkEnvImage;
        view_create_info.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        view_create_info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_create_info.subresourceRange.levelCount = 1;
        view_create_info.subresourceRange.layerCount = 6;
        vkCreateImageView ( device, &view_create_info, nullptr, &mVkEnvImageView );

        // Linear sampler; cube sampling is seamless across faces, all clamp.
        VkSamplerCreateInfo sampler_create_info{};
        sampler_create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_create_info.magFilter = VK_FILTER_LINEAR;
        sampler_create_info.minFilter = VK_FILTER_LINEAR;
        sampler_create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler_create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_create_info.maxLod = 1.0f;
        sampler_create_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        vkCreateSampler ( device, &sampler_create_info, nullptr, &mVkEnvSampler );

        // Staging buffer holding the six cube faces back to back (already RGBA).
        const VkDeviceSize staging_size = static_cast<VkDeviceSize> ( env_faces[0].size() ) * sizeof ( float );
        VkBuffer staging_buffer{};
        VkDeviceMemory staging_memory{};
        VkBufferCreateInfo buffer_create_info{};
        buffer_create_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_create_info.size = staging_size;
        buffer_create_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        buffer_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        vkCreateBuffer ( device, &buffer_create_info, nullptr, &staging_buffer );
        VkMemoryRequirements buffer_requirements;
        vkGetBufferMemoryRequirements ( device, staging_buffer, &buffer_requirements );
        VkMemoryAllocateInfo buffer_allocate_info{};
        buffer_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        buffer_allocate_info.allocationSize = buffer_requirements.size;
        buffer_allocate_info.memoryTypeIndex = mVulkanRenderer.FindMemoryTypeIndex ( buffer_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
        vkAllocateMemory ( device, &buffer_allocate_info, nullptr, &staging_memory );
        vkBindBufferMemory ( device, staging_buffer, staging_memory, 0 );

        void* mapped = nullptr;
        vkMapMemory ( device, staging_memory, 0, staging_size, 0, &mapped );
        std::memcpy ( mapped, env_faces[0].data(), static_cast<size_t> ( staging_size ) );
        vkUnmapMemory ( device, staging_memory );

        // Upload + layout transitions (UNDEFINED -> TRANSFER_DST -> SHADER_READ).
        VkCommandBuffer command_buffer = mVulkanRenderer.BeginSingleTimeCommands();
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = mVkEnvImage;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 6;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier ( command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier );
        VkBufferImageCopy copy{};
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = 6;
        copy.imageExtent = { face_size, face_size, 1 };
        vkCmdCopyBufferToImage ( command_buffer, staging_buffer, mVkEnvImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier );
        mVulkanRenderer.EndSingleTimeCommands ( command_buffer );
        vkDestroyBuffer ( device, staging_buffer, nullptr );
        vkFreeMemory ( device, staging_memory, nullptr );

        // Descriptor set: the environment cube sampled by skybox.frag. Mirrors
        // the tonemap set (1 combined image sampler, VK_SHADER_STAGE_ALL).
        VkDescriptorSetLayoutCreateInfo layout_create_info{};
        layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding layout_binding{};
        layout_binding.binding = 0;
        layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        layout_binding.descriptorCount = 1;
        layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        layout_create_info.pBindings = &layout_binding;
        mEnvDescriptorPool = CreateDescriptorPool ( device, {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}} );
        mEnvDescriptorSet = CreateDescriptorSet ( device, mEnvDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( layout_create_info ) );
        VkDescriptorImageInfo image_info{};
        image_info.sampler = mVkEnvSampler;
        image_info.imageView = mVkEnvImageView;
        image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = mEnvDescriptorSet;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = 1;
        write.pImageInfo = &image_info;
        vkUpdateDescriptorSets ( device, 1, &write, 0, nullptr );

        // Rebuild the GGX-prefiltered specular mip chain from the new environment
        // and repoint its descriptor set (used by the shading pass).
        UpdatePrefilteredEnvironmentImage ( aEnvironmentMap );
    }

    void VulkanWindow::InitializeShadowMap()
    {
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        const VkDevice device = mVulkanRenderer.GetDevice();
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );

        // Local helper: create a device-local 2D image and bind fresh memory.
        auto create_image = [&] ( VkFormat format, VkImageUsageFlags usage,
                                  VkImage & image, VkDeviceMemory & memory )
        {
            VkImageCreateInfo image_create_info{};
            image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_create_info.format = format;
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            image_create_info.extent.width = settings.mDirectionalShadowMapResolution;
            image_create_info.extent.height = settings.mDirectionalShadowMapResolution;
            image_create_info.extent.depth = 1;
            image_create_info.mipLevels = 1;
            image_create_info.arrayLayers = 1;
            image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            image_create_info.usage = usage;
            image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if ( VkResult result = vkCreateImage ( device, &image_create_info, nullptr, &image ) )
            {
                std::ostringstream stream;
                stream << "Shadow vkCreateImage failed: ( " << GetVulkanResultString ( result ) << " )";
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }
            VkMemoryRequirements memory_requirements;
            vkGetImageMemoryRequirements ( device, image, &memory_requirements );
            VkMemoryAllocateInfo memory_allocate_info{};
            memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memory_allocate_info.allocationSize = memory_requirements.size;
            memory_allocate_info.memoryTypeIndex =
                mVulkanRenderer.FindMemoryTypeIndex ( memory_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
            vkAllocateMemory ( device, &memory_allocate_info, nullptr, &memory );
            vkBindImageMemory ( device, image, memory, 0 );
        };

        // Ring one directional shadow depth target (+ its throwaway colour and,
        // below, framebuffer / shadow-map set) per frame in flight, so the shading
        // pass sampling this frame's map is never overwritten by the next frame's
        // shadow pass once frames overlap.
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            // Sampleable depth target the shadow pass writes; uses the same depth
            // format as the main pass so the shadow render pass stays
            // attachment-compatible with pipelines created against the main pass.
            create_image ( mVkDepthStencilFormat,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           mVkShadowDepthImage[frame], mVkShadowDepthImageMemory[frame] );
            // Throwaway color attachment, never sampled, carried only for
            // render-pass compatibility with the main color+depth render pass.
            create_image ( mVkSurfaceFormatKHR.format,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                           mVkShadowColorImage[frame], mVkShadowColorImageMemory[frame] );

            // Depth view (depth aspect only so it can be sampled as sampler2DShadow).
            VkImageViewCreateInfo depth_view_create_info{};
            depth_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            depth_view_create_info.image = mVkShadowDepthImage[frame];
            depth_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            depth_view_create_info.format = mVkDepthStencilFormat;
            depth_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            depth_view_create_info.subresourceRange.levelCount = 1;
            depth_view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( device, &depth_view_create_info, nullptr, &mVkShadowDepthImageView[frame] );

            VkImageViewCreateInfo color_view_create_info{};
            color_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            color_view_create_info.image = mVkShadowColorImage[frame];
            color_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            color_view_create_info.format = mVkSurfaceFormatKHR.format;
            color_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            color_view_create_info.subresourceRange.levelCount = 1;
            color_view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( device, &color_view_create_info, nullptr, &mVkShadowColorImageView[frame] );
        }

        // Comparison sampler: hardware PCF, depth <= stored => lit; sampling
        // outside the map returns the white border (1.0) so it reads as lit.
        // Device-scoped and declared immutable in every layout below, because
        // Metal cannot bind a comparison sampler through a descriptor.

        // Shadow render pass. Attachment 0 (color) is throwaway; attachment 1
        // (depth) is cleared, stored, and left in SHADER_READ_ONLY for sampling.
        std::array<VkAttachmentDescription, 2> attachment_descriptions{ {} };
        attachment_descriptions[0].format = mVkSurfaceFormatKHR.format;
        attachment_descriptions[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachment_descriptions[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment_descriptions[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment_descriptions[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment_descriptions[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment_descriptions[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachment_descriptions[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment_descriptions[1].format = mVkDepthStencilFormat;
        attachment_descriptions[1].samples = VK_SAMPLE_COUNT_1_BIT;
        attachment_descriptions[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachment_descriptions[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment_descriptions[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment_descriptions[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment_descriptions[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachment_descriptions[1].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference color_attachment_reference{};
        color_attachment_reference.attachment = 0;
        color_attachment_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference depth_attachment_reference{};
        depth_attachment_reference.attachment = 1;
        depth_attachment_reference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass_description{};
        subpass_description.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass_description.colorAttachmentCount = 1;
        subpass_description.pColorAttachments = &color_attachment_reference;
        subpass_description.pDepthStencilAttachment = &depth_attachment_reference;

        // The shadow depth pipeline is created against the window's main render
        // pass but executed here; render-pass compatibility (Vulkan spec, Render
        // Pass Compatibility) depends only on the attachment references, NOT on
        // subpass dependencies, so this pass carries its own dependency covering
        // the ring-buffered depth target: a reused frame slot's layout
        // transition + loadOp clear (EARLY/LATE_FRAGMENT_TESTS,
        // DEPTH_STENCIL_ATTACHMENT_WRITE) must be ordered after the previous
        // frame's depth writes. The within-frame depth-write -> shader-read
        // hazard is still handled by the explicit barrier in End(Spot)ShadowPass.
        VkSubpassDependency subpass_dependency{};
        subpass_dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        subpass_dependency.dstSubpass = 0;
        subpass_dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        subpass_dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        subpass_dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        subpass_dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo render_pass_create_info{};
        render_pass_create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        render_pass_create_info.attachmentCount = static_cast<uint32_t> ( attachment_descriptions.size() );
        render_pass_create_info.pAttachments = attachment_descriptions.data();
        render_pass_create_info.subpassCount = 1;
        render_pass_create_info.pSubpasses = &subpass_description;
        render_pass_create_info.dependencyCount = 1;
        render_pass_create_info.pDependencies = &subpass_dependency;
        vkCreateRenderPass ( device, &render_pass_create_info, nullptr, &mVkShadowRenderPass );

        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            std::array<VkImageView, 2> framebuffer_attachments{ { mVkShadowColorImageView[frame], mVkShadowDepthImageView[frame] } };
            VkFramebufferCreateInfo framebuffer_create_info{};
            framebuffer_create_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebuffer_create_info.renderPass = mVkShadowRenderPass;
            framebuffer_create_info.attachmentCount = static_cast<uint32_t> ( framebuffer_attachments.size() );
            framebuffer_create_info.pAttachments = framebuffer_attachments.data();
            framebuffer_create_info.width = settings.mDirectionalShadowMapResolution;
            framebuffer_create_info.height = settings.mDirectionalShadowMapResolution;
            framebuffer_create_info.layers = 1;
            vkCreateFramebuffer ( device, &framebuffer_create_info, nullptr, &mVkShadowFramebuffer[frame] );
        }

        // ShadowParams UBO (light view-projection + bias/PCF/enable), shared by
        // the shadow depth vertex shader (set 8) and the shading fragment shader.
        // One per frame in flight.
        const GpuShadowParams empty_shadow_params{};
        VkDescriptorSetLayoutCreateInfo shadow_params_layout_create_info{};
        shadow_params_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        shadow_params_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding shadow_params_layout_binding{};
        shadow_params_layout_binding.binding = 0;
        shadow_params_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        shadow_params_layout_binding.descriptorCount = 1;
        shadow_params_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        shadow_params_layout_create_info.pBindings = &shadow_params_layout_binding;

        mShadowParamsDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mShadowParams[i].Initialize (
                sizeof ( GpuShadowParams ),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &empty_shadow_params );
            mShadowParamsDescriptorSets[i] = CreateDescriptorSet ( device, mShadowParamsDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( shadow_params_layout_create_info ) );
            VkDescriptorBufferInfo shadow_params_buffer_info{};
            shadow_params_buffer_info.buffer = mShadowParams[i].GetBuffer();
            shadow_params_buffer_info.offset = 0;
            shadow_params_buffer_info.range = mShadowParams[i].GetSize();
            VkWriteDescriptorSet shadow_params_write{};
            shadow_params_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            shadow_params_write.dstSet = mShadowParamsDescriptorSets[i];
            shadow_params_write.dstBinding = 0;
            shadow_params_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            shadow_params_write.descriptorCount = 1;
            shadow_params_write.pBufferInfo = &shadow_params_buffer_info;
            vkUpdateDescriptorSets ( device, 1, &shadow_params_write, 0, nullptr );
        }
        mShadowParamsDescriptorSet = mShadowParamsDescriptorSets[0];

        // ShadowMap combined image sampler (set 9), sampled by the shading pass.
        VkDescriptorSetLayoutCreateInfo shadow_map_layout_create_info{};
        shadow_map_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        shadow_map_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding shadow_map_layout_binding{};
        shadow_map_layout_binding.binding = 0;
        shadow_map_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        shadow_map_layout_binding.descriptorCount = 1;
        shadow_map_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        shadow_map_layout_binding.pImmutableSamplers = mVulkanRenderer.GetShadowSamplerPtr();
        shadow_map_layout_create_info.pBindings = &shadow_map_layout_binding;

        mShadowMapDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1} ) );
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mShadowMapDescriptorSet[frame] = CreateDescriptorSet ( device, mShadowMapDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( shadow_map_layout_create_info ) );
            VkDescriptorImageInfo shadow_map_image_info{};
            // The layout's immutable sampler is used; this field is ignored.
            shadow_map_image_info.sampler = VK_NULL_HANDLE;
            shadow_map_image_info.imageView = mVkShadowDepthImageView[frame];
            shadow_map_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkWriteDescriptorSet shadow_map_write{};
            shadow_map_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            shadow_map_write.dstSet = mShadowMapDescriptorSet[frame];
            shadow_map_write.dstBinding = 0;
            shadow_map_write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            shadow_map_write.descriptorCount = 1;
            shadow_map_write.pImageInfo = &shadow_map_image_info;
            vkUpdateDescriptorSets ( device, 1, &shadow_map_write, 0, nullptr );
        }

        // Transition the shadow depth image to the sampled layout once, so a
        // frame that draws no caster (ShadowParams.enabled == 0, shader skips
        // the sample) still presents a descriptor in a valid layout.
        VkCommandBuffer command_buffer = mVulkanRenderer.BeginSingleTimeCommands();
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = mVkShadowDepthImage[frame];
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier ( command_buffer,
                                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                   0, 0, nullptr, 0, nullptr, 1, &barrier );
        }
        mVulkanRenderer.EndSingleTimeCommands ( command_buffer );
    }

    void VulkanWindow::InitializeSpotShadowMap()
    {
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        const VkDevice device = mVulkanRenderer.GetDevice();
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );

        // Local helper: create a device-local image (optionally a 2D array) and
        // bind fresh memory.
        auto create_image = [&] ( VkFormat format, VkImageUsageFlags usage,
                                  uint32_t array_layers, VkImage & image, VkDeviceMemory & memory )
        {
            VkImageCreateInfo image_create_info{};
            image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_create_info.format = format;
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            image_create_info.extent.width = settings.mSpotShadowMapResolution;
            image_create_info.extent.height = settings.mSpotShadowMapResolution;
            image_create_info.extent.depth = 1;
            image_create_info.mipLevels = 1;
            image_create_info.arrayLayers = array_layers;
            image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            image_create_info.usage = usage;
            image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if ( VkResult result = vkCreateImage ( device, &image_create_info, nullptr, &image ) )
            {
                std::ostringstream stream;
                stream << "Spot shadow vkCreateImage failed: ( " << GetVulkanResultString ( result ) << " )";
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }
            VkMemoryRequirements memory_requirements;
            vkGetImageMemoryRequirements ( device, image, &memory_requirements );
            VkMemoryAllocateInfo memory_allocate_info{};
            memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memory_allocate_info.allocationSize = memory_requirements.size;
            memory_allocate_info.memoryTypeIndex =
                mVulkanRenderer.FindMemoryTypeIndex ( memory_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
            vkAllocateMemory ( device, &memory_allocate_info, nullptr, &memory );
            vkBindImageMemory ( device, image, memory, 0 );
        };

        // Ring the whole spot shadow depth array (+ per-caster layer views and
        // framebuffers, and the throwaway colour) per frame in flight, so the
        // shading pass sampling this frame's array is never overwritten by the
        // next frame's spot depth passes once frames overlap.
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            // Sampleable depth array: one layer per caster, written by the spot
            // depth passes and sampled together as a sampler2DArrayShadow.
            create_image ( mVkDepthStencilFormat,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           MAX_SPOT_SHADOW_CASTERS, mVkSpotShadowDepthImage[frame], mVkSpotShadowDepthImageMemory[frame] );
            // One throwaway color image, shared by every layer's framebuffer, only
            // for render-pass compatibility with the shared shadow render pass.
            create_image ( mVkSurfaceFormatKHR.format,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                           1, mVkSpotShadowColorImage[frame], mVkSpotShadowColorImageMemory[frame] );

            // 2D-array view (all layers) for sampling.
            VkImageViewCreateInfo array_view_create_info{};
            array_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            array_view_create_info.image = mVkSpotShadowDepthImage[frame];
            array_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            array_view_create_info.format = mVkDepthStencilFormat;
            array_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            array_view_create_info.subresourceRange.levelCount = 1;
            array_view_create_info.subresourceRange.layerCount = MAX_SPOT_SHADOW_CASTERS;
            vkCreateImageView ( device, &array_view_create_info, nullptr, &mVkSpotShadowDepthArrayView[frame] );

            VkImageViewCreateInfo color_view_create_info{};
            color_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            color_view_create_info.image = mVkSpotShadowColorImage[frame];
            color_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            color_view_create_info.format = mVkSurfaceFormatKHR.format;
            color_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            color_view_create_info.subresourceRange.levelCount = 1;
            color_view_create_info.subresourceRange.layerCount = 1;
            vkCreateImageView ( device, &color_view_create_info, nullptr, &mVkSpotShadowColorImageView[frame] );

            // Per-layer single-layer depth views + framebuffers (reusing the shared
            // shadow render pass, which is compatible: same color/depth formats).
            for ( uint32_t slot = 0; slot < MAX_SPOT_SHADOW_CASTERS; ++slot )
            {
                VkImageViewCreateInfo layer_view_create_info{};
                layer_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                layer_view_create_info.image = mVkSpotShadowDepthImage[frame];
                layer_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
                layer_view_create_info.format = mVkDepthStencilFormat;
                layer_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
                layer_view_create_info.subresourceRange.levelCount = 1;
                layer_view_create_info.subresourceRange.baseArrayLayer = slot;
                layer_view_create_info.subresourceRange.layerCount = 1;
                vkCreateImageView ( device, &layer_view_create_info, nullptr, &mVkSpotShadowDepthLayerViews[frame][slot] );

                std::array<VkImageView, 2> framebuffer_attachments{ { mVkSpotShadowColorImageView[frame], mVkSpotShadowDepthLayerViews[frame][slot] } };
                VkFramebufferCreateInfo framebuffer_create_info{};
                framebuffer_create_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
                framebuffer_create_info.renderPass = mVkShadowRenderPass;
                framebuffer_create_info.attachmentCount = static_cast<uint32_t> ( framebuffer_attachments.size() );
                framebuffer_create_info.pAttachments = framebuffer_attachments.data();
                framebuffer_create_info.width = settings.mSpotShadowMapResolution;
                framebuffer_create_info.height = settings.mSpotShadowMapResolution;
                framebuffer_create_info.layers = 1;
                vkCreateFramebuffer ( device, &framebuffer_create_info, nullptr, &mVkSpotShadowFramebuffers[frame][slot] );
            }
        }

        // Spot ShadowParams UBO (all caster matrices + positions), sampled by
        // the shading fragment shader (set 10). One per frame in flight.
        const GpuSpotShadowParams empty_spot_params{};
        VkDescriptorSetLayoutCreateInfo spot_params_layout_create_info{};
        spot_params_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        spot_params_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding spot_params_layout_binding{};
        spot_params_layout_binding.binding = 0;
        spot_params_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        spot_params_layout_binding.descriptorCount = 1;
        spot_params_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        spot_params_layout_create_info.pBindings = &spot_params_layout_binding;

        mSpotShadowParamsDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mSpotShadowParams[i].Initialize (
                sizeof ( GpuSpotShadowParams ),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &empty_spot_params );
            mSpotShadowParamsDescriptorSets[i] = CreateDescriptorSet ( device, mSpotShadowParamsDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( spot_params_layout_create_info ) );
            VkDescriptorBufferInfo spot_params_buffer_info{};
            spot_params_buffer_info.buffer = mSpotShadowParams[i].GetBuffer();
            spot_params_buffer_info.offset = 0;
            spot_params_buffer_info.range = mSpotShadowParams[i].GetSize();
            VkWriteDescriptorSet spot_params_write{};
            spot_params_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            spot_params_write.dstSet = mSpotShadowParamsDescriptorSets[i];
            spot_params_write.dstBinding = 0;
            spot_params_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            spot_params_write.descriptorCount = 1;
            spot_params_write.pBufferInfo = &spot_params_buffer_info;
            vkUpdateDescriptorSets ( device, 1, &spot_params_write, 0, nullptr );
        }
        mSpotShadowParamsDescriptorSet = mSpotShadowParamsDescriptorSets[0];

        // SpotShadowMap combined image sampler (set 11): the depth array sampled
        // with the same comparison sampler the directional map uses.
        VkDescriptorSetLayoutCreateInfo spot_map_layout_create_info{};
        spot_map_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        spot_map_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding spot_map_layout_binding{};
        spot_map_layout_binding.binding = 0;
        spot_map_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        spot_map_layout_binding.descriptorCount = 1;
        spot_map_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        spot_map_layout_binding.pImmutableSamplers = mVulkanRenderer.GetShadowSamplerPtr();
        spot_map_layout_create_info.pBindings = &spot_map_layout_binding;

        mSpotShadowMapDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1} ) );
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mSpotShadowMapDescriptorSet[frame] = CreateDescriptorSet ( device, mSpotShadowMapDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( spot_map_layout_create_info ) );
            VkDescriptorImageInfo spot_map_image_info{};
            // The layout's immutable sampler is used; this field is ignored.
            spot_map_image_info.sampler = VK_NULL_HANDLE;
            spot_map_image_info.imageView = mVkSpotShadowDepthArrayView[frame];
            spot_map_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkWriteDescriptorSet spot_map_write{};
            spot_map_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            spot_map_write.dstSet = mSpotShadowMapDescriptorSet[frame];
            spot_map_write.dstBinding = 0;
            spot_map_write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            spot_map_write.descriptorCount = 1;
            spot_map_write.pImageInfo = &spot_map_image_info;
            vkUpdateDescriptorSets ( device, 1, &spot_map_write, 0, nullptr );
        }

        // Per-slot depth matrices: one UBO holding MAX_SPOT_SHADOW_CASTERS
        // aligned GpuShadowParams slots, with one descriptor set per slot bound
        // at its region. Each spot depth pass binds its slot's set at the depth
        // pipeline's ShadowParams slot, so every pass reads its own matrix from
        // a distinct buffer region (no single-buffer write hazard).
        const VkDeviceSize alignment =
            mVulkanRenderer.GetPhysicalDeviceProperties().limits.minUniformBufferOffsetAlignment;
        mSpotShadowDepthMatrixStride =
            ( ( sizeof ( GpuShadowParams ) - 1 ) | ( ( alignment > 0 ? alignment : 1 ) - 1 ) ) + 1;

        VkDescriptorSetLayoutCreateInfo depth_matrix_layout_create_info{};
        depth_matrix_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        depth_matrix_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding depth_matrix_layout_binding{};
        depth_matrix_layout_binding.binding = 0;
        depth_matrix_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        depth_matrix_layout_binding.descriptorCount = 1;
        depth_matrix_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        depth_matrix_layout_create_info.pBindings = &depth_matrix_layout_binding;
        const VkDescriptorSetLayout depth_matrix_layout = mVulkanRenderer.GetDescriptorSetLayout ( depth_matrix_layout_create_info );

        // One buffer (MAX_SPOT_SHADOW_CASTERS aligned slots) plus its caster
        // descriptor sets per frame in flight; the pool covers all of them.
        std::vector<VkDescriptorPoolSize> depth_matrix_pool_sizes ( kFramesInFlight * MAX_SPOT_SHADOW_CASTERS, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} );
        mSpotShadowDepthMatricesDescriptorPool = CreateDescriptorPool ( device, depth_matrix_pool_sizes );
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mSpotShadowDepthMatrices[frame].Initialize (
                mSpotShadowDepthMatrixStride * MAX_SPOT_SHADOW_CASTERS,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                nullptr );
            for ( uint32_t slot = 0; slot < MAX_SPOT_SHADOW_CASTERS; ++slot )
            {
                mSpotShadowDepthMatricesDescriptorSets[frame][slot] =
                    CreateDescriptorSet ( device, mSpotShadowDepthMatricesDescriptorPool, depth_matrix_layout );
                VkDescriptorBufferInfo depth_matrix_buffer_info{};
                depth_matrix_buffer_info.buffer = mSpotShadowDepthMatrices[frame].GetBuffer();
                depth_matrix_buffer_info.offset = slot * mSpotShadowDepthMatrixStride;
                depth_matrix_buffer_info.range = sizeof ( GpuShadowParams );
                VkWriteDescriptorSet depth_matrix_write{};
                depth_matrix_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                depth_matrix_write.dstSet = mSpotShadowDepthMatricesDescriptorSets[frame][slot];
                depth_matrix_write.dstBinding = 0;
                depth_matrix_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                depth_matrix_write.descriptorCount = 1;
                depth_matrix_write.pBufferInfo = &depth_matrix_buffer_info;
                vkUpdateDescriptorSets ( device, 1, &depth_matrix_write, 0, nullptr );
            }
        }

        // Transition every depth layer to the sampled layout once, so frames
        // with fewer (or no) casters still bind the array in a valid layout.
        VkCommandBuffer command_buffer = mVulkanRenderer.BeginSingleTimeCommands();
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = mVkSpotShadowDepthImage[frame];
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = MAX_SPOT_SHADOW_CASTERS;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier ( command_buffer,
                                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                   0, 0, nullptr, 0, nullptr, 1, &barrier );
        }
        mVulkanRenderer.EndSingleTimeCommands ( command_buffer );
    }

    void VulkanWindow::FinalizeSpotShadowMap()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        DestroyDescriptorPool ( device, mSpotShadowDepthMatricesDescriptorPool );
        DestroyDescriptorPool ( device, mSpotShadowMapDescriptorPool );
        DestroyDescriptorPool ( device, mSpotShadowParamsDescriptorPool );
        for ( VulkanBuffer& buffer : mSpotShadowDepthMatrices )
        {
            buffer.Finalize();
        }
        for ( VulkanBuffer& buffer : mSpotShadowParams )
        {
            buffer.Finalize();
        }
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            for ( uint32_t slot = 0; slot < MAX_SPOT_SHADOW_CASTERS; ++slot )
            {
                if ( mVkSpotShadowFramebuffers[frame][slot] != VK_NULL_HANDLE )
                {
                    vkDestroyFramebuffer ( device, mVkSpotShadowFramebuffers[frame][slot], nullptr );
                }
                if ( mVkSpotShadowDepthLayerViews[frame][slot] != VK_NULL_HANDLE )
                {
                    vkDestroyImageView ( device, mVkSpotShadowDepthLayerViews[frame][slot], nullptr );
                }
            }
            if ( mVkSpotShadowColorImageView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( device, mVkSpotShadowColorImageView[frame], nullptr );
            }
            if ( mVkSpotShadowColorImage[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImage ( device, mVkSpotShadowColorImage[frame], nullptr );
            }
            if ( mVkSpotShadowColorImageMemory[frame] != VK_NULL_HANDLE )
            {
                vkFreeMemory ( device, mVkSpotShadowColorImageMemory[frame], nullptr );
            }
            if ( mVkSpotShadowDepthArrayView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( device, mVkSpotShadowDepthArrayView[frame], nullptr );
            }
            if ( mVkSpotShadowDepthImage[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImage ( device, mVkSpotShadowDepthImage[frame], nullptr );
            }
            if ( mVkSpotShadowDepthImageMemory[frame] != VK_NULL_HANDLE )
            {
                vkFreeMemory ( device, mVkSpotShadowDepthImageMemory[frame], nullptr );
            }
        }
    }

    void VulkanWindow::InitializePointShadowMap()
    {
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        const VkDevice device = mVulkanRenderer.GetDevice();
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );

        auto create_image = [&] ( VkFormat format, VkImageUsageFlags usage,
                                  uint32_t array_layers, VkImageCreateFlags flags,
                                  VkImage & image, VkDeviceMemory & memory )
        {
            VkImageCreateInfo image_create_info{};
            image_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            image_create_info.flags = flags;
            image_create_info.format = format;
            image_create_info.imageType = VK_IMAGE_TYPE_2D;
            image_create_info.extent.width = settings.mPointShadowMapResolution;
            image_create_info.extent.height = settings.mPointShadowMapResolution;
            image_create_info.extent.depth = 1;
            image_create_info.mipLevels = 1;
            image_create_info.arrayLayers = array_layers;
            image_create_info.samples = VK_SAMPLE_COUNT_1_BIT;
            image_create_info.tiling = VK_IMAGE_TILING_OPTIMAL;
            image_create_info.usage = usage;
            image_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            image_create_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if ( VkResult result = vkCreateImage ( device, &image_create_info, nullptr, &image ) )
            {
                std::ostringstream stream;
                stream << "Point shadow vkCreateImage failed: ( " << GetVulkanResultString ( result ) << " )";
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }
            VkMemoryRequirements memory_requirements;
            vkGetImageMemoryRequirements ( device, image, &memory_requirements );
            VkMemoryAllocateInfo memory_allocate_info{};
            memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memory_allocate_info.allocationSize = memory_requirements.size;
            memory_allocate_info.memoryTypeIndex =
                mVulkanRenderer.FindMemoryTypeIndex ( memory_requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
            vkAllocateMemory ( device, &memory_allocate_info, nullptr, &memory );
            vkBindImageMemory ( device, image, memory, 0 );
        };

        // The depth image is CUBE-COMPATIBLE so it can be sampled as a cube map
        // array (six faces per caster); the throwaway colour image is six-layered
        // to match the multiview view mask.
        create_image ( mVkDepthStencilFormat,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       POINT_SHADOW_LAYERS, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT,
                       mVkPointShadowDepthImage, mVkPointShadowDepthImageMemory );
        create_image ( mVkSurfaceFormatKHR.format,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                       POINT_SHADOW_FACES, 0,
                       mVkPointShadowColorImage, mVkPointShadowColorImageMemory );

        VkImageViewCreateInfo array_view_create_info{};
        array_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        array_view_create_info.image = mVkPointShadowDepthImage;
        array_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
        array_view_create_info.format = mVkDepthStencilFormat;
        array_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        array_view_create_info.subresourceRange.levelCount = 1;
        array_view_create_info.subresourceRange.layerCount = POINT_SHADOW_LAYERS;
        vkCreateImageView ( device, &array_view_create_info, nullptr, &mVkPointShadowDepthArrayView );

        VkImageViewCreateInfo color_view_create_info{};
        color_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        color_view_create_info.image = mVkPointShadowColorImage;
        color_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        color_view_create_info.format = mVkSurfaceFormatKHR.format;
        color_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        color_view_create_info.subresourceRange.levelCount = 1;
        color_view_create_info.subresourceRange.layerCount = POINT_SHADOW_FACES;
        vkCreateImageView ( device, &color_view_create_info, nullptr, &mVkPointShadowColorImageView );

        // Multiview render pass: one view per cube face (a six-bit view mask), so
        // a single draw renders all six faces and the multiview vertex shader
        // selects each face's projection by gl_ViewIndex. The point depth
        // pipeline is created against THIS pass because the view mask is baked
        // into the pipeline. Attachments mirror the directional shadow pass.
        {
            std::array<VkAttachmentDescription, 2> attachments{ {} };
            attachments[0].format = mVkSurfaceFormatKHR.format;
            attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
            attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachments[1].format = mVkDepthStencilFormat;
            attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
            attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachments[1].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkAttachmentReference color_ref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
            VkAttachmentReference depth_ref{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &color_ref;
            subpass.pDepthStencilAttachment = &depth_ref;
            const uint32_t view_mask = ( 1u << POINT_SHADOW_FACES ) - 1u; // 0b111111
            VkRenderPassMultiviewCreateInfo multiview_create_info{};
            multiview_create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
            multiview_create_info.subpassCount = 1;
            multiview_create_info.pViewMasks = &view_mask;
            // Order this pass's depth layout transition + loadOp clear
            // (EARLY/LATE_FRAGMENT_TESTS, DEPTH_STENCIL_ATTACHMENT_WRITE) after
            // any prior depth writes so the write-after-write is synchronized
            // whenever a point caster is (re-)rendered. The point depth target is
            // shared (not ring-buffered); its cross-frame read/write ordering is
            // handled separately by the cache-miss barrier.
            VkSubpassDependency point_dependency{};
            point_dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
            point_dependency.dstSubpass = 0;
            point_dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            point_dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            point_dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
            point_dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            VkRenderPassCreateInfo render_pass_create_info{};
            render_pass_create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
            render_pass_create_info.pNext = &multiview_create_info;
            render_pass_create_info.attachmentCount = static_cast<uint32_t> ( attachments.size() );
            render_pass_create_info.pAttachments = attachments.data();
            render_pass_create_info.subpassCount = 1;
            render_pass_create_info.pSubpasses = &subpass;
            render_pass_create_info.dependencyCount = 1;
            render_pass_create_info.pDependencies = &point_dependency;
            vkCreateRenderPass ( device, &render_pass_create_info, nullptr, &mVkPointShadowRenderPass );
        }

        // One six-layer depth view + framebuffer per caster. Multiview renders to
        // all six of the caster's layers (baseArrayLayer = caster*6) in one pass;
        // the framebuffer layer count is 1, the views supply the six array layers.
        for ( uint32_t caster = 0; caster < MAX_POINT_SHADOW_CASTERS; ++caster )
        {
            VkImageViewCreateInfo caster_view_create_info{};
            caster_view_create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            caster_view_create_info.image = mVkPointShadowDepthImage;
            caster_view_create_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            caster_view_create_info.format = mVkDepthStencilFormat;
            caster_view_create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            caster_view_create_info.subresourceRange.levelCount = 1;
            caster_view_create_info.subresourceRange.baseArrayLayer = caster * POINT_SHADOW_FACES;
            caster_view_create_info.subresourceRange.layerCount = POINT_SHADOW_FACES;
            vkCreateImageView ( device, &caster_view_create_info, nullptr, &mVkPointShadowDepthCasterViews[caster] );

            std::array<VkImageView, 2> framebuffer_attachments{ { mVkPointShadowColorImageView, mVkPointShadowDepthCasterViews[caster] } };
            VkFramebufferCreateInfo framebuffer_create_info{};
            framebuffer_create_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebuffer_create_info.renderPass = mVkPointShadowRenderPass;
            framebuffer_create_info.attachmentCount = static_cast<uint32_t> ( framebuffer_attachments.size() );
            framebuffer_create_info.pAttachments = framebuffer_attachments.data();
            framebuffer_create_info.width = settings.mPointShadowMapResolution;
            framebuffer_create_info.height = settings.mPointShadowMapResolution;
            framebuffer_create_info.layers = 1;
            vkCreateFramebuffer ( device, &framebuffer_create_info, nullptr, &mVkPointShadowFramebuffers[caster] );
        }

        // Point ShadowParams UBO (all caster matrices + positions), sampled by
        // the shading fragment shader (set 12). One per frame in flight.
        const GpuPointShadowParams empty_point_params{};
        VkDescriptorSetLayoutCreateInfo point_params_layout_create_info{};
        point_params_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        point_params_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding point_params_layout_binding{};
        point_params_layout_binding.binding = 0;
        point_params_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        point_params_layout_binding.descriptorCount = 1;
        point_params_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        point_params_layout_create_info.pBindings = &point_params_layout_binding;

        mPointShadowParamsDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} ) );
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            mPointShadowParams[i].Initialize (
                sizeof ( GpuPointShadowParams ),
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &empty_point_params );
            mPointShadowParamsDescriptorSets[i] = CreateDescriptorSet ( device, mPointShadowParamsDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( point_params_layout_create_info ) );
            VkDescriptorBufferInfo point_params_buffer_info{};
            point_params_buffer_info.buffer = mPointShadowParams[i].GetBuffer();
            point_params_buffer_info.offset = 0;
            point_params_buffer_info.range = mPointShadowParams[i].GetSize();
            VkWriteDescriptorSet point_params_write{};
            point_params_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            point_params_write.dstSet = mPointShadowParamsDescriptorSets[i];
            point_params_write.dstBinding = 0;
            point_params_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            point_params_write.descriptorCount = 1;
            point_params_write.pBufferInfo = &point_params_buffer_info;
            vkUpdateDescriptorSets ( device, 1, &point_params_write, 0, nullptr );
        }
        mPointShadowParamsDescriptorSet = mPointShadowParamsDescriptorSets[0];

        // PointShadowMap combined image sampler (set 13).
        VkDescriptorSetLayoutCreateInfo point_map_layout_create_info{};
        point_map_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        point_map_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding point_map_layout_binding{};
        point_map_layout_binding.binding = 0;
        point_map_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        point_map_layout_binding.descriptorCount = 1;
        point_map_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        point_map_layout_binding.pImmutableSamplers = mVulkanRenderer.GetShadowSamplerPtr();
        point_map_layout_create_info.pBindings = &point_map_layout_binding;

        mPointShadowMapDescriptorPool = CreateDescriptorPool ( device, {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}} );
        mPointShadowMapDescriptorSet = CreateDescriptorSet ( device, mPointShadowMapDescriptorPool, mVulkanRenderer.GetDescriptorSetLayout ( point_map_layout_create_info ) );
        VkDescriptorImageInfo point_map_image_info{};
        // The layout's immutable sampler is used; this field is ignored.
        point_map_image_info.sampler = VK_NULL_HANDLE;
        point_map_image_info.imageView = mVkPointShadowDepthArrayView;
        point_map_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet point_map_write{};
        point_map_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        point_map_write.dstSet = mPointShadowMapDescriptorSet;
        point_map_write.dstBinding = 0;
        point_map_write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        point_map_write.descriptorCount = 1;
        point_map_write.pImageInfo = &point_map_image_info;
        vkUpdateDescriptorSets ( device, 1, &point_map_write, 0, nullptr );

        // Per-caster depth params: one descriptor set per caster bound to its
        // aligned region of a shared UBO. Each holds all six face projections;
        // the multiview vertex shader indexes them by gl_ViewIndex.
        const VkDeviceSize alignment =
            mVulkanRenderer.GetPhysicalDeviceProperties().limits.minUniformBufferOffsetAlignment;
        mPointShadowDepthMatrixStride =
            ( ( sizeof ( GpuPointDepthParams ) - 1 ) | ( ( alignment > 0 ? alignment : 1 ) - 1 ) ) + 1;

        VkDescriptorSetLayoutCreateInfo depth_matrix_layout_create_info{};
        depth_matrix_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        depth_matrix_layout_create_info.bindingCount = 1;
        VkDescriptorSetLayoutBinding depth_matrix_layout_binding{};
        depth_matrix_layout_binding.binding = 0;
        depth_matrix_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        depth_matrix_layout_binding.descriptorCount = 1;
        depth_matrix_layout_binding.stageFlags = VK_SHADER_STAGE_ALL;
        depth_matrix_layout_create_info.pBindings = &depth_matrix_layout_binding;
        const VkDescriptorSetLayout depth_matrix_layout = mVulkanRenderer.GetDescriptorSetLayout ( depth_matrix_layout_create_info );

        // One buffer (MAX_POINT_SHADOW_CASTERS aligned slots) plus its caster
        // descriptor sets per frame in flight; the pool covers all of them.
        std::vector<VkDescriptorPoolSize> depth_matrix_pool_sizes ( kFramesInFlight * MAX_POINT_SHADOW_CASTERS, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1} );
        mPointShadowDepthMatricesDescriptorPool = CreateDescriptorPool ( device, depth_matrix_pool_sizes );
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mPointShadowDepthMatrices[frame].Initialize (
                mPointShadowDepthMatrixStride * MAX_POINT_SHADOW_CASTERS,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                nullptr );
            for ( uint32_t caster = 0; caster < MAX_POINT_SHADOW_CASTERS; ++caster )
            {
                mPointShadowDepthMatricesDescriptorSets[frame][caster] =
                    CreateDescriptorSet ( device, mPointShadowDepthMatricesDescriptorPool, depth_matrix_layout );
                VkDescriptorBufferInfo depth_matrix_buffer_info{};
                depth_matrix_buffer_info.buffer = mPointShadowDepthMatrices[frame].GetBuffer();
                depth_matrix_buffer_info.offset = caster * mPointShadowDepthMatrixStride;
                depth_matrix_buffer_info.range = sizeof ( GpuPointDepthParams );
                VkWriteDescriptorSet depth_matrix_write{};
                depth_matrix_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                depth_matrix_write.dstSet = mPointShadowDepthMatricesDescriptorSets[frame][caster];
                depth_matrix_write.dstBinding = 0;
                depth_matrix_write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                depth_matrix_write.descriptorCount = 1;
                depth_matrix_write.pBufferInfo = &depth_matrix_buffer_info;
                vkUpdateDescriptorSets ( device, 1, &depth_matrix_write, 0, nullptr );
            }
        }

        // Transition every depth layer to the sampled layout once.
        VkCommandBuffer command_buffer = mVulkanRenderer.BeginSingleTimeCommands();
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = mVkPointShadowDepthImage;
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = POINT_SHADOW_LAYERS;
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( command_buffer,
                               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &barrier );
        mVulkanRenderer.EndSingleTimeCommands ( command_buffer );
    }

    void VulkanWindow::FinalizePointShadowMap()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        DestroyDescriptorPool ( device, mPointShadowDepthMatricesDescriptorPool );
        DestroyDescriptorPool ( device, mPointShadowMapDescriptorPool );
        DestroyDescriptorPool ( device, mPointShadowParamsDescriptorPool );
        for ( VulkanBuffer& buffer : mPointShadowDepthMatrices )
        {
            buffer.Finalize();
        }
        for ( VulkanBuffer& buffer : mPointShadowParams )
        {
            buffer.Finalize();
        }
        for ( uint32_t caster = 0; caster < MAX_POINT_SHADOW_CASTERS; ++caster )
        {
            if ( mVkPointShadowFramebuffers[caster] != VK_NULL_HANDLE )
            {
                vkDestroyFramebuffer ( device, mVkPointShadowFramebuffers[caster], nullptr );
            }
            if ( mVkPointShadowDepthCasterViews[caster] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( device, mVkPointShadowDepthCasterViews[caster], nullptr );
            }
        }
        if ( mVkPointShadowRenderPass != VK_NULL_HANDLE )
        {
            vkDestroyRenderPass ( device, mVkPointShadowRenderPass, nullptr );
        }
        if ( mVkPointShadowColorImageView != VK_NULL_HANDLE )
        {
            vkDestroyImageView ( device, mVkPointShadowColorImageView, nullptr );
        }
        if ( mVkPointShadowColorImage != VK_NULL_HANDLE )
        {
            vkDestroyImage ( device, mVkPointShadowColorImage, nullptr );
        }
        if ( mVkPointShadowColorImageMemory != VK_NULL_HANDLE )
        {
            vkFreeMemory ( device, mVkPointShadowColorImageMemory, nullptr );
        }
        if ( mVkPointShadowDepthArrayView != VK_NULL_HANDLE )
        {
            vkDestroyImageView ( device, mVkPointShadowDepthArrayView, nullptr );
        }
        if ( mVkPointShadowDepthImage != VK_NULL_HANDLE )
        {
            vkDestroyImage ( device, mVkPointShadowDepthImage, nullptr );
        }
        if ( mVkPointShadowDepthImageMemory != VK_NULL_HANDLE )
        {
            vkFreeMemory ( device, mVkPointShadowDepthImageMemory, nullptr );
        }
    }

    void VulkanWindow::FinalizeShadowMap()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        DestroyDescriptorPool ( device, mShadowMapDescriptorPool );
        DestroyDescriptorPool ( device, mShadowParamsDescriptorPool );
        for ( VulkanBuffer& buffer : mShadowParams )
        {
            buffer.Finalize();
        }
        if ( mVkShadowRenderPass != VK_NULL_HANDLE )
        {
            vkDestroyRenderPass ( device, mVkShadowRenderPass, nullptr );
        }
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            if ( mVkShadowFramebuffer[frame] != VK_NULL_HANDLE )
            {
                vkDestroyFramebuffer ( device, mVkShadowFramebuffer[frame], nullptr );
            }
            if ( mVkShadowColorImageView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( device, mVkShadowColorImageView[frame], nullptr );
            }
            if ( mVkShadowColorImage[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImage ( device, mVkShadowColorImage[frame], nullptr );
            }
            if ( mVkShadowColorImageMemory[frame] != VK_NULL_HANDLE )
            {
                vkFreeMemory ( device, mVkShadowColorImageMemory[frame], nullptr );
            }
            if ( mVkShadowDepthImageView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( device, mVkShadowDepthImageView[frame], nullptr );
            }
            if ( mVkShadowDepthImage[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImage ( device, mVkShadowDepthImage[frame], nullptr );
            }
            if ( mVkShadowDepthImageMemory[frame] != VK_NULL_HANDLE )
            {
                vkFreeMemory ( device, mVkShadowDepthImageMemory[frame], nullptr );
            }
        }
    }

    void VulkanWindow::BeginShadowPass ( const Matrix4x4& aLightViewProjection )
    {
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        // Lazily load the renderer-owned shadow depth pipeline, substituted for
        // the scene's draw pipelines during the shadow pass.
        if ( !mShadowDepthLoaded )
        {
            mShadowDepthPipeline.LoadBuiltin ( BuiltinProgram::SHADOW );
            mShadowDepthLoaded = true;
        }
        // Upload this frame's light view-projection and shadow parameters.
        GpuShadowParams shadow_params{};
        shadow_params.light_view_projection = aLightViewProjection;
        shadow_params.params[0] = 1.0f / static_cast<float> ( settings.mDirectionalShadowMapResolution );
        shadow_params.params[1] = 0.0015f;
        shadow_params.params[2] = 1.0f;
        shadow_params.params[3] = 1.0f; // enabled
        mShadowParams[mFrameIndex].WriteMemory ( 0, sizeof ( GpuShadowParams ), &shadow_params );

        // The main render pass was opened by BeginRender for the depth
        // pre-pass; close it so the fixed-size shadow pass can run.
        vkCmdEndRenderPass ( mVkCommandBuffer );

        // Two clear values to satisfy the render pass's two attachments. The
        // throwaway color attachment (index 0) is DONT_CARE so its value is
        // ignored, but the array must still be large enough to index the depth
        // attachment (index 1), which is cleared to the far plane.
        std::array<VkClearValue, 2> clear_values{};
        clear_values[1].depthStencil.depth = 1.0f;
        clear_values[1].depthStencil.stencil = 0;
        VkRenderPassBeginInfo render_pass_begin_info{};
        render_pass_begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render_pass_begin_info.renderPass = mVkShadowRenderPass;
        render_pass_begin_info.framebuffer = mVkShadowFramebuffer[mFrameIndex];
        render_pass_begin_info.renderArea.offset = { 0, 0 };
        render_pass_begin_info.renderArea.extent = { settings.mDirectionalShadowMapResolution, settings.mDirectionalShadowMapResolution };
        render_pass_begin_info.clearValueCount = static_cast<uint32_t> ( clear_values.size() );
        render_pass_begin_info.pClearValues = clear_values.data();
        vkCmdBeginRenderPass ( mVkCommandBuffer, &render_pass_begin_info, VK_SUBPASS_CONTENTS_INLINE );

        VkViewport shadow_viewport{ 0.0f, 0.0f, static_cast<float> ( settings.mDirectionalShadowMapResolution ), static_cast<float> ( settings.mDirectionalShadowMapResolution ), 0.0f, 1.0f };
        VkRect2D shadow_scissor{ { 0, 0 }, { settings.mDirectionalShadowMapResolution, settings.mDirectionalShadowMapResolution } };
        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &shadow_viewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &shadow_scissor );
        // Slope-scaled depth bias pushes caster depths away from the light so
        // surfaces do not shadow themselves (the single whole-scene shadow map
        // has coarse texels, producing large blocky acne otherwise). Mirrors the
        // OpenGL glPolygonOffset(2.5, 4.0): slope factor 2.5, constant 4.0.
        vkCmdSetDepthBias ( mVkCommandBuffer, 4.0f, 0.0f, 2.5f );
    }

    void VulkanWindow::EndShadowPass()
    {
        // Close the shadow pass; its final layout leaves the depth image
        // sampleable by the shading fragment shader.
        vkCmdEndRenderPass ( mVkCommandBuffer );
        // The shadow render pass mirrors the main pass's single colour-output
        // dependency for render-pass compatibility, so it does not synchronise
        // the depth write -> shader read hazard. Do it explicitly here, while no
        // render pass is active. The render pass already transitioned the image
        // to SHADER_READ_ONLY_OPTIMAL, so this is a pure execution/memory
        // barrier (old == new layout).
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );
        VkImageMemoryBarrier shadow_depth_barrier{};
        shadow_depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        shadow_depth_barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        shadow_depth_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        shadow_depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        shadow_depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        shadow_depth_barrier.image = mVkShadowDepthImage[mFrameIndex];
        shadow_depth_barrier.subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        shadow_depth_barrier.subresourceRange.levelCount = 1;
        shadow_depth_barrier.subresourceRange.layerCount = 1;
        shadow_depth_barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        shadow_depth_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &shadow_depth_barrier );
        // Restore the window viewport/scissor for the rest of the frame.
        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &mVkViewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &mVkScissor );
        // Clear the shadow-pass depth bias so the depth pre-pass and shading
        // draws that follow are not biased.
        vkCmdSetDepthBias ( mVkCommandBuffer, 0.0f, 0.0f, 0.0f );
        // Reopen the main render pass so the depth pre-pass can continue. No
        // geometry has been recorded into it yet, so the re-clear is harmless.
        BeginRenderPass();
    }

    void VulkanWindow::SetSpotShadowParams ( const GpuSpotShadowParams& aSpotShadowParams )
    {
        mSpotShadowParams[mFrameIndex].WriteMemory ( 0, sizeof ( GpuSpotShadowParams ), &aSpotShadowParams );
    }

    void VulkanWindow::BeginSpotShadowPass ( uint32_t aSlot, const Matrix4x4& aLightViewProjection )
    {
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        if ( aSlot >= MAX_SPOT_SHADOW_CASTERS )
        {
            return;
        }
        // Lazily load the renderer-owned shadow depth pipeline (shared with the
        // directional pass).
        if ( !mShadowDepthLoaded )
        {
            mShadowDepthPipeline.LoadBuiltin ( BuiltinProgram::SHADOW );
            mShadowDepthLoaded = true;
        }
        // Write this caster's matrix into its own slot region of the depth
        // matrices UBO; the matching descriptor set binds that region at the
        // depth pipeline's ShadowParams slot.
        GpuShadowParams depth_matrix{};
        depth_matrix.light_view_projection = aLightViewProjection;
        depth_matrix.params[3] = 1.0f; // enabled (unused by the depth vertex shader)
        mSpotShadowDepthMatrices[mFrameIndex].WriteMemory ( aSlot * mSpotShadowDepthMatrixStride,
                sizeof ( GpuShadowParams ), &depth_matrix );
        mInSpotShadowPass = true;
        mCurrentSpotShadowSlot = aSlot;

        // Close the main render pass opened by BeginRender so this fixed-size
        // spot shadow pass can run.
        vkCmdEndRenderPass ( mVkCommandBuffer );

        std::array<VkClearValue, 2> clear_values{};
        clear_values[1].depthStencil.depth = 1.0f;
        clear_values[1].depthStencil.stencil = 0;
        VkRenderPassBeginInfo render_pass_begin_info{};
        render_pass_begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render_pass_begin_info.renderPass = mVkShadowRenderPass;
        render_pass_begin_info.framebuffer = mVkSpotShadowFramebuffers[mFrameIndex][aSlot];
        render_pass_begin_info.renderArea.offset = { 0, 0 };
        render_pass_begin_info.renderArea.extent = { settings.mSpotShadowMapResolution, settings.mSpotShadowMapResolution };
        render_pass_begin_info.clearValueCount = static_cast<uint32_t> ( clear_values.size() );
        render_pass_begin_info.pClearValues = clear_values.data();
        vkCmdBeginRenderPass ( mVkCommandBuffer, &render_pass_begin_info, VK_SUBPASS_CONTENTS_INLINE );

        VkViewport shadow_viewport{ 0.0f, 0.0f, static_cast<float> ( settings.mSpotShadowMapResolution ), static_cast<float> ( settings.mSpotShadowMapResolution ), 0.0f, 1.0f };
        VkRect2D shadow_scissor{ { 0, 0 }, { settings.mSpotShadowMapResolution, settings.mSpotShadowMapResolution } };
        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &shadow_viewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &shadow_scissor );
        vkCmdSetDepthBias ( mVkCommandBuffer, 4.0f, 0.0f, 2.5f );
    }

    void VulkanWindow::EndSpotShadowPass()
    {
        mInSpotShadowPass = false;
        // Close the spot shadow pass; its final layout leaves the rendered layer
        // sampleable by the shading fragment shader.
        vkCmdEndRenderPass ( mVkCommandBuffer );
        // Explicit depth-write -> shader-read barrier for the layer just
        // rendered (the shared render pass omits this dependency for
        // compatibility, as in EndShadowPass).
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );
        VkImageMemoryBarrier spot_depth_barrier{};
        spot_depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        spot_depth_barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        spot_depth_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        spot_depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        spot_depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        spot_depth_barrier.image = mVkSpotShadowDepthImage[mFrameIndex];
        spot_depth_barrier.subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        spot_depth_barrier.subresourceRange.levelCount = 1;
        spot_depth_barrier.subresourceRange.baseArrayLayer = mCurrentSpotShadowSlot;
        spot_depth_barrier.subresourceRange.layerCount = 1;
        spot_depth_barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        spot_depth_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &spot_depth_barrier );
        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &mVkViewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &mVkScissor );
        vkCmdSetDepthBias ( mVkCommandBuffer, 0.0f, 0.0f, 0.0f );
        // Reopen the main render pass so the next pass (another spot, the
        // directional pass, or the depth pre-pass) can continue.
        BeginRenderPass();
    }

    void VulkanWindow::SetPointShadowParams ( const GpuPointShadowParams& aPointShadowParams )
    {
        mPointShadowParamsCpu = aPointShadowParams;
        mPointShadowParams[mFrameIndex].WriteMemory ( 0, sizeof ( GpuPointShadowParams ), &aPointShadowParams );
    }

    void VulkanWindow::BeginPointShadowPass ( uint32_t aCaster )
    {
        const RendererSettings& settings = mVulkanRenderer.GetSettings();
        if ( aCaster >= MAX_POINT_SHADOW_CASTERS )
        {
            return;
        }
        if ( !mPointShadowDepthLoaded )
        {
            mPointShadowDepthPipeline.LoadBuiltin ( BuiltinProgram::POINT_SHADOW );
            mPointShadowDepthLoaded = true;
        }
        // Pack this caster's six face projections + light position/radius into
        // the caster's slot of the depth-params UBO. The multiview vertex shader
        // indexes the matrices by gl_ViewIndex (one view per cube face); the
        // fragment shader writes normalized radial distance from the light.
        // face_params stays zero: on Vulkan the framebuffer is a per-caster
        // six-layer view, so no gl_Layer base offset is needed.
        GpuPointDepthParams depth_params{};
        for ( uint32_t face = 0; face < POINT_SHADOW_FACES; ++face )
        {
            depth_params.face_view_projection[face] =
                mPointShadowParamsCpu.point_light_view_projection[aCaster * POINT_SHADOW_FACES + face];
        }
        depth_params.light_position_radius = mPointShadowParamsCpu.caster_position_radius[aCaster];
        mPointShadowDepthMatrices[mFrameIndex].WriteMemory ( aCaster * mPointShadowDepthMatrixStride,
                sizeof ( GpuPointDepthParams ), &depth_params );
        mInPointShadowPass = true;
        mCurrentPointShadowCaster = aCaster;

        // Close the main render pass opened by BeginRender so the multiview cube
        // pass can run, then open the caster's six-layer multiview framebuffer.
        vkCmdEndRenderPass ( mVkCommandBuffer );

        // Option A (point shadow targets are shared, not ring-buffered): this
        // caster's six cube-face layers may still be sampled by an earlier,
        // still-in-flight frame's shading pass. BeginPointShadowPass is only
        // reached on a cache miss, so guard the re-render's depth writes behind
        // any prior frames' reads (write-after-read; the single-queue barrier's
        // src scope covers every previously-submitted frame's sample). The image
        // stays in SHADER_READ_ONLY here (the render pass discards it via an
        // UNDEFINED initial layout), so this is a pure execution barrier.
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );
        VkImageMemoryBarrier pre_render_barrier{};
        pre_render_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        pre_render_barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        pre_render_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        pre_render_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        pre_render_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        pre_render_barrier.image = mVkPointShadowDepthImage;
        pre_render_barrier.subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        pre_render_barrier.subresourceRange.levelCount = 1;
        pre_render_barrier.subresourceRange.baseArrayLayer = aCaster * POINT_SHADOW_FACES;
        pre_render_barrier.subresourceRange.layerCount = POINT_SHADOW_FACES;
        pre_render_barrier.srcAccessMask = 0; // write-after-read needs execution ordering only
        pre_render_barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &pre_render_barrier );

        std::array<VkClearValue, 2> clear_values{};
        clear_values[1].depthStencil.depth = 1.0f;
        clear_values[1].depthStencil.stencil = 0;
        VkRenderPassBeginInfo render_pass_begin_info{};
        render_pass_begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render_pass_begin_info.renderPass = mVkPointShadowRenderPass;
        render_pass_begin_info.framebuffer = mVkPointShadowFramebuffers[aCaster];
        render_pass_begin_info.renderArea.offset = { 0, 0 };
        render_pass_begin_info.renderArea.extent = { settings.mPointShadowMapResolution, settings.mPointShadowMapResolution };
        render_pass_begin_info.clearValueCount = static_cast<uint32_t> ( clear_values.size() );
        render_pass_begin_info.pClearValues = clear_values.data();
        vkCmdBeginRenderPass ( mVkCommandBuffer, &render_pass_begin_info, VK_SUBPASS_CONTENTS_INLINE );

        VkViewport shadow_viewport{ 0.0f, 0.0f, static_cast<float> ( settings.mPointShadowMapResolution ), static_cast<float> ( settings.mPointShadowMapResolution ), 0.0f, 1.0f };
        VkRect2D shadow_scissor{ { 0, 0 }, { settings.mPointShadowMapResolution, settings.mPointShadowMapResolution } };
        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &shadow_viewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &shadow_scissor );
        vkCmdSetDepthBias ( mVkCommandBuffer, 4.0f, 0.0f, 2.5f );
    }

    void VulkanWindow::EndPointShadowPass()
    {
        mInPointShadowPass = false;
        vkCmdEndRenderPass ( mVkCommandBuffer );
        const bool has_stencil =
            ( mVkDepthStencilFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
              mVkDepthStencilFormat == VK_FORMAT_D16_UNORM_S8_UINT );
        VkImageMemoryBarrier point_depth_barrier{};
        point_depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        point_depth_barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        point_depth_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        point_depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        point_depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        point_depth_barrier.image = mVkPointShadowDepthImage;
        point_depth_barrier.subresourceRange.aspectMask =
            VK_IMAGE_ASPECT_DEPTH_BIT | ( has_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        point_depth_barrier.subresourceRange.levelCount = 1;
        // The multiview pass wrote all six of this caster's cube-face layers.
        point_depth_barrier.subresourceRange.baseArrayLayer = mCurrentPointShadowCaster * POINT_SHADOW_FACES;
        point_depth_barrier.subresourceRange.layerCount = POINT_SHADOW_FACES;
        point_depth_barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        point_depth_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &point_depth_barrier );
        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &mVkViewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &mVkScissor );
        vkCmdSetDepthBias ( mVkCommandBuffer, 0.0f, 0.0f, 0.0f );
        BeginRenderPass();
    }

    void VulkanWindow::UpdateClusterParams()
    {
        GpuClusterParams params{};
        params.inverse_projection = Matrix4x4 ( mProjectionMatrix ).GetInvertedMatrix4x4();
        params.screen[0] = mVkViewport.width;
        params.screen[1] = mVkViewport.height;
        // Debug cluster heatmap toggle, read once from the environment.
        static const bool heatmap = []
        {
            const char* value = std::getenv ( "AEON_CLUSTER_HEATMAP" );
            return value != nullptr && value[0] != '\0' && value[0] != '0';
        } ();
        params.screen[2] = heatmap ? 1.0f : 0.0f;
        // screen.w gates the light-cull stage's empty-cluster skip. Vulkan no
        // longer marks active clusters (the per-fragment scatter was the pre-pass
        // bottleneck; the compute mark is OpenGL-only for now), so it must
        // light-cull every cluster: screen.w = 0. This is the AEON_CLUSTER_MARK_ALL
        // path -- correct lighting, just without the empty-cluster optimisation.
        params.screen[3] = 0.0f;
        // Hi-Z occlusion culling toggle for the GPU cull compute (data-driven;
        // AEON_HIZ_OCCLUSION=0 disables it for A/B comparison, default on).
        static const bool occlusion_enabled = []
        {
            const char* value = std::getenv ( "AEON_HIZ_OCCLUSION" );
            return ! ( value != nullptr && value[0] == '0' );
        } ();
        params.occlusion[0] = occlusion_enabled ? 1.0f : 0.0f;
        // Compaction only pays off when the draw count itself is GPU-sourced.
        params.occlusion[1] = mVulkanRenderer.HasDrawIndirectCount() ? 1.0f : 0.0f;
        mClusterParams[mFrameIndex].WriteMemory ( 0, sizeof ( GpuClusterParams ), &params );
    }

    void VulkanWindow::InitializePackedShadingSets()
    {
        // MoltenVK caps a pipeline layout at 8 descriptor sets, far below the
        // one-set-per-resource layout the shading shaders would otherwise need.
        // clustered_phong therefore packs the window's per-frame blocks into a
        // single set and the three shadow maps into another. Both alias the very
        // same buffers and image views as the individual sets created above, so
        // pipelines that still declare the resources one per set keep working
        // unchanged; the engine picks whichever shape the shader reflected.
        const VkDevice device = mVulkanRenderer.GetDevice();

        // Layout must match clustered_phong.frag set 0 exactly, or the reflected
        // pipeline layout and this set are not compatible.
        std::array<VkDescriptorSetLayoutBinding, 7> frame_params_bindings{};
        for ( uint32_t i = 0; i < frame_params_bindings.size(); ++i )
        {
            frame_params_bindings[i].binding = i;
            frame_params_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            frame_params_bindings[i].descriptorCount = 1;
            frame_params_bindings[i].stageFlags = VK_SHADER_STAGE_ALL;
            frame_params_bindings[i].pImmutableSamplers = nullptr;
        }
        // Lights is a storage buffer; it outgrew the uniform buffer size cap.
        frame_params_bindings[kFrameParamsLightsBinding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        VkDescriptorSetLayoutCreateInfo frame_params_layout_create_info{};
        frame_params_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        frame_params_layout_create_info.bindingCount = static_cast<uint32_t> ( frame_params_bindings.size() );
        frame_params_layout_create_info.pBindings = frame_params_bindings.data();

        std::vector<VkDescriptorPoolSize> frame_params_pool_sizes ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 6} );
        frame_params_pool_sizes.resize ( kFramesInFlight * 2, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1} );
        mFrameParamsDescriptorPool = CreateDescriptorPool ( device, frame_params_pool_sizes );

        std::array<VkDescriptorSetLayoutBinding, 3> shadow_maps_bindings{};
        for ( uint32_t i = 0; i < shadow_maps_bindings.size(); ++i )
        {
            shadow_maps_bindings[i].binding = i;
            shadow_maps_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            shadow_maps_bindings[i].descriptorCount = 1;
            shadow_maps_bindings[i].stageFlags = VK_SHADER_STAGE_ALL;
            shadow_maps_bindings[i].pImmutableSamplers = mVulkanRenderer.GetShadowSamplerPtr();
        }
        VkDescriptorSetLayoutCreateInfo shadow_maps_layout_create_info{};
        shadow_maps_layout_create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        shadow_maps_layout_create_info.bindingCount = static_cast<uint32_t> ( shadow_maps_bindings.size() );
        shadow_maps_layout_create_info.pBindings = shadow_maps_bindings.data();
        mShadowMapsDescriptorPool = CreateDescriptorPool ( device, std::vector<VkDescriptorPoolSize> ( kFramesInFlight, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3} ) );

        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mFrameParamsDescriptorSets[frame] = CreateDescriptorSet ( device, mFrameParamsDescriptorPool,
                                                mVulkanRenderer.GetDescriptorSetLayout ( frame_params_layout_create_info ) );
            const std::array<const VulkanBuffer*, 7> frame_params_buffers
            {
                &mMatrices[frame], &mGlobals[frame], &mClusterParams[frame], &mLights[frame],
                &mShadowParams[frame], &mSpotShadowParams[frame], &mPointShadowParams[frame]
            };
            std::array<VkDescriptorBufferInfo, 7> frame_params_buffer_infos{};
            std::array<VkWriteDescriptorSet, 7> frame_params_writes{};
            for ( uint32_t i = 0; i < frame_params_buffers.size(); ++i )
            {
                frame_params_buffer_infos[i].buffer = frame_params_buffers[i]->GetBuffer();
                frame_params_buffer_infos[i].offset = 0;
                frame_params_buffer_infos[i].range = frame_params_buffers[i]->GetSize();
                frame_params_writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                frame_params_writes[i].dstSet = mFrameParamsDescriptorSets[frame];
                frame_params_writes[i].dstBinding = i;
                frame_params_writes[i].descriptorType = frame_params_bindings[i].descriptorType;
                frame_params_writes[i].descriptorCount = 1;
                frame_params_writes[i].pBufferInfo = &frame_params_buffer_infos[i];
            }
            vkUpdateDescriptorSets ( device, static_cast<uint32_t> ( frame_params_writes.size() ), frame_params_writes.data(), 0, nullptr );

            mShadowMapsDescriptorSets[frame] = CreateDescriptorSet ( device, mShadowMapsDescriptorPool,
                                               mVulkanRenderer.GetDescriptorSetLayout ( shadow_maps_layout_create_info ) );
            // The point shadow array is a single (not per-frame) resource, so
            // every frame's set points at the same view.
            const std::array<VkImageView, 3> shadow_map_views
            {
                mVkShadowDepthImageView[frame], mVkSpotShadowDepthArrayView[frame], mVkPointShadowDepthArrayView
            };
            std::array<VkDescriptorImageInfo, 3> shadow_map_image_infos{};
            std::array<VkWriteDescriptorSet, 3> shadow_map_writes{};
            for ( uint32_t i = 0; i < shadow_map_views.size(); ++i )
            {
                shadow_map_image_infos[i].sampler = VK_NULL_HANDLE;
                shadow_map_image_infos[i].imageView = shadow_map_views[i];
                shadow_map_image_infos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                shadow_map_writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                shadow_map_writes[i].dstSet = mShadowMapsDescriptorSets[frame];
                shadow_map_writes[i].dstBinding = i;
                shadow_map_writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                shadow_map_writes[i].descriptorCount = 1;
                shadow_map_writes[i].pImageInfo = &shadow_map_image_infos[i];
            }
            vkUpdateDescriptorSets ( device, static_cast<uint32_t> ( shadow_map_writes.size() ), shadow_map_writes.data(), 0, nullptr );
        }
    }

    void VulkanWindow::FinalizePackedShadingSets()
    {
        DestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mShadowMapsDescriptorPool );
        mShadowMapsDescriptorPool = VK_NULL_HANDLE;
        DestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mFrameParamsDescriptorPool );
        mFrameParamsDescriptorPool = VK_NULL_HANDLE;
    }

    void VulkanWindow::Initialize()
    {
        InitializeMatrices();
        InitializeLights();
        InitializeClusterParams();
        InitializeGlobals();
        InitializeSurface();
        InitializeRenderPass();
        InitializeSwapchain();
        InitializeImageViews();
        InitializeDepthStencil();
        InitializeHiZ();
        InitializeFrameBuffers();
        InitializeShadowMap();
        InitializeSpotShadowMap();
        InitializePointShadowMap();
        InitializePrefilteredEnvironment();
        // Needs every buffer and shadow image view above.
        InitializePackedShadingSets();
        InitializeCommandBuffer();
    }

    void VulkanWindow::Finalize()
    {
        if ( VkResult result = vkQueueWaitIdle ( mVulkanRenderer.GetQueue() ) )
        {
            std::cerr << LogLevel::Error << "vkQueueWaitIdle failed: " << GetVulkanResultString ( result );
        }
        if ( VkResult result = vkDeviceWaitIdle ( mVulkanRenderer.GetDevice() ) )
        {
            std::cerr << LogLevel::Error << "vkDeviceWaitIdle failed: " << GetVulkanResultString ( result );
        }
        FinalizeCommandBuffer();
        FinalizePackedShadingSets();
        FinalizeFrameBuffers();
        FinalizeEnvironmentMap();
        FinalizePrefilteredEnvironment();
        FinalizeHiZ();
        FinalizeDepthStencil();
        FinalizeImageViews();
        FinalizeSwapchain();
        FinalizeRenderPass();
        FinalizeSurface();
        FinalizePointShadowMap();
        FinalizeSpotShadowMap();
        FinalizeShadowMap();
        FinalizeGlobals();
        FinalizeClusterParams();
        FinalizeLights();
        FinalizeMatrices();
    }

    void VulkanWindow::ResizeViewport ( int32_t aX, int32_t aY, uint32_t aWidth, uint32_t aHeight )
    {
        VkSurfaceCapabilitiesKHR surface_capabilities{};
        VkResult result {vkGetPhysicalDeviceSurfaceCapabilitiesKHR ( mVulkanRenderer.GetPhysicalDevice(), mVkSurfaceKHR, &surface_capabilities ) };
        if ( result == VK_SUCCESS && std::memcmp ( &surface_capabilities, &mVkSurfaceCapabilitiesKHR, sizeof ( VkSurfaceCapabilitiesKHR ) ) != 0 )
        {
            if ( VK_SUCCESS != ( result = vkQueueWaitIdle ( mVulkanRenderer.GetQueue() ) ) )
            {
                std::ostringstream stream;
                stream << "vkQueueWaitIdle failed: " << GetVulkanResultString ( result );
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }

            if ( VK_SUCCESS != ( result = vkDeviceWaitIdle ( mVulkanRenderer.GetDevice() ) ) )
            {
                std::ostringstream stream;
                stream << "vkDeviceWaitIdle failed: " << GetVulkanResultString ( result );
                std::cout << LogLevel::Error << stream.str() << std::endl;
                throw std::runtime_error ( stream.str().c_str() );
            }
            FinalizeFrameBuffers();
            FinalizeHiZ();
            FinalizeDepthStencil();
            FinalizeImageViews();
            FinalizeSwapchain();
            InitializeSwapchain();
            InitializeImageViews();
            InitializeDepthStencil();
            InitializeHiZ();
            InitializeFrameBuffers();
        }
        mVkViewport.x = static_cast<float> ( aX );
        mVkViewport.y = static_cast<float> ( aY );
        mVkViewport.width = static_cast<float> ( aWidth );
        mVkViewport.height = static_cast<float> ( aHeight );
        // Clip Scissors to surface extents
        mVkScissor.offset.x = ( aX < 0 ) ? 0 : aX;
        mVkScissor.offset.y = ( aY < 0 ) ? 0 : aY;
        mVkScissor.extent.width = ( aX + aWidth > mVkSurfaceCapabilitiesKHR.currentExtent.width ) ? mVkSurfaceCapabilitiesKHR.currentExtent.width : aX + aWidth;
        mVkScissor.extent.height = ( aY + aHeight > mVkSurfaceCapabilitiesKHR.currentExtent.height ) ? mVkSurfaceCapabilitiesKHR.currentExtent.height : aY + aHeight;
        UpdateClusterParams();
    }

    void VulkanWindow::SetProjectionMatrix ( const Matrix4x4& aMatrix )
    {
        mProjectionMatrix = aMatrix;
        mFrustum = mProjectionMatrix * mViewMatrix;
        mMatrices[mFrameIndex].WriteMemory ( 0, sizeof ( float ) * 16, aMatrix.GetMatrix4x4() );
        UpdateClusterParams();
    }

    void VulkanWindow::SetViewMatrix ( const Matrix4x4& aMatrix )
    {
        mViewMatrix = aMatrix;
        mFrustum = mProjectionMatrix * mViewMatrix;
        mMatrices[mFrameIndex].WriteMemory ( sizeof ( float ) * 16, sizeof ( float ) * 16, aMatrix.GetMatrix4x4() );
    }

    void VulkanWindow::SetLights ( std::span<const GpuLight> aLights )
    {
        // Frustum-cull the lights before uploading: any point/spot light whose
        // bounding sphere lies entirely outside the view frustum cannot affect
        // a visible pixel, so dropping it here shrinks the set the per-cluster
        // light cull has to iterate. Directional lights are always kept.
        mVisibleLights.clear();
        for ( const GpuLight& light : aLights )
        {
            if ( mVisibleLights.size() >= MAX_LIGHTS_PER_FRAME )
            {
                break;
            }
            if ( mFrustum.Intersects ( light ) )
            {
                mVisibleLights.push_back ( light );
            }
        }
        // Stream the light records into the SSBO: write the 16-byte header
        // (count) then the tightly packed array.
        const size_t count = mVisibleLights.size();
        const GpuLightsHeader header{ static_cast<uint32_t> ( count ), { 0, 0, 0 } };
        mLights[mFrameIndex].WriteMemory ( 0, sizeof ( header ), &header );
        if ( count > 0 )
        {
            mLights[mFrameIndex].WriteMemory ( sizeof ( GpuLightsHeader ), count * sizeof ( GpuLight ), mVisibleLights.data() );
        }
    }

    const Matrix4x4 & VulkanWindow::GetProjectionMatrix() const
    {
        return mProjectionMatrix;
    }

    const Matrix4x4 & VulkanWindow::GetViewMatrix() const
    {
        return mViewMatrix;
    }

    const Frustum & VulkanWindow::GetFrustum() const
    {
        return mFrustum;
    }

    const BufferAccessor & VulkanWindow::GetFrameLightGrid() const
    {
        return mFrameLightGrid;
    }

    const BufferAccessor & VulkanWindow::GetFrameClusterActive() const
    {
        return mFrameClusterActive;
    }

    void VulkanWindow::InitializeCommandBuffer()
    {
        VkCommandPoolCreateInfo command_pool_create_info{};
        command_pool_create_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        /** @note Flags should be set to VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
         * but we get an annoying from the validation layers to reset the pool rather than
         * each command buffer, since we're allocating a single buffer from this pool,
         * lets indulge the layer.
         */
        command_pool_create_info.flags = /*VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT*/ 0;
        command_pool_create_info.queueFamilyIndex = mVulkanRenderer.GetQueueFamilyIndex();
        // One pool + primary buffer per frame in flight so recording a new frame
        // does not have to wait for a previous frame's buffer to be idle.
        for ( uint32_t i = 0; i < kFramesInFlight; ++i )
        {
            vkCreateCommandPool ( mVulkanRenderer.GetDevice(), &command_pool_create_info, nullptr, &mVkCommandPools[i] );

            VkCommandBufferAllocateInfo command_buffer_allocate_info{};
            command_buffer_allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            command_buffer_allocate_info.commandPool = mVkCommandPools[i];
            command_buffer_allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            command_buffer_allocate_info.commandBufferCount = 1;
            vkAllocateCommandBuffers ( mVulkanRenderer.GetDevice(), &command_buffer_allocate_info, &mVkCommandBuffers[i] );
        }
        // Alias the first frame's buffer until BeginFrame selects per frame.
        mVkCommandBuffer = mVkCommandBuffers[0];
    }

    void VulkanWindow::FinalizeCommandBuffer()
    {
        for ( VkCommandPool& command_pool : mVkCommandPools )
        {
            if ( command_pool != VK_NULL_HANDLE )
            {
                vkDestroyCommandPool ( mVulkanRenderer.GetDevice(), command_pool, nullptr );
                command_pool = VK_NULL_HANDLE;
            }
        }
        mVkCommandBuffer = VK_NULL_HANDLE;
    }

    void VulkanWindow::BeginFrame()
    {
        // Idempotent within a frame: the application may call BeginFrame()
        // explicitly to run a pre-render-pass compute phase (e.g. skinning)
        // before BeginRender(), which also calls BeginFrame().
        if ( mFrameBegun )
        {
            return;
        }
        // Never begin recording on a lost device; VulkanRenderer::BeginFrame
        // rebuilds it at the top of the next frame before this is reached again.
        if ( mVulkanRenderer.IsDeviceLost() )
        {
            return;
        }
        mFrameBegun = true;
        // Wait only on THIS frame slot's previous submission (per-frame fence),
        // so the CPU can get up to kFramesInFlight frames ahead of the GPU
        // rather than stalling on a single global fence every frame.
        if ( VkResult result = vkWaitForFences ( mVulkanRenderer.GetDevice(), 1,
                               &mVkFences[mFrameIndex],
                               VK_TRUE, UINT64_MAX ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  " << __func__ << " " << __LINE__ << " " << std::endl;
            if ( result == VK_ERROR_DEVICE_LOST )
            {
                // Abort the frame and hand off to the renderer's recovery path;
                // leave mFrameBegun false so nothing treats this as a live frame.
                mVulkanRenderer.NotifyDeviceLost();
                mFrameBegun = false;
                return;
            }
        }
        // Acquire the next swapchain image, signalling this frame's acquire
        // semaphore. The image index is not known until this returns, which is
        // why acquire semaphores are per frame in flight, not per image.
        if ( VkResult result = vkAcquireNextImageKHR (
                                   mVulkanRenderer.GetDevice(),
                                   mVkSwapchainKHR,
                                   UINT64_MAX,
                                   mVkAcquireSemaphores[mFrameIndex],
                                   VK_NULL_HANDLE,
                                   const_cast<uint32_t * > ( &mActiveImageIndex ) ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  " << __func__ << " " << __LINE__ << " " << std::endl;
            if ( result == VK_ERROR_DEVICE_LOST )
            {
                mVulkanRenderer.NotifyDeviceLost();
                mFrameBegun = false;
                return;
            }
        }
        // If a previous, still-in-flight frame is rendering into the image we
        // just acquired, wait on its fence before reusing the image, then record
        // that this image is now guarded by this frame's fence. Swapchain image
        // count and frames in flight need not match, so this guard is required.
        if ( mImagesInFlight[mActiveImageIndex] != VK_NULL_HANDLE )
        {
            vkWaitForFences ( mVulkanRenderer.GetDevice(), 1, &mImagesInFlight[mActiveImageIndex], VK_TRUE, UINT64_MAX );
        }
        mImagesInFlight[mActiveImageIndex] = mVkFences[mFrameIndex];
        VkCommandBufferBeginInfo command_buffer_begin_info{};
        command_buffer_begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        command_buffer_begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        // Record this frame into its own ring slot. The frame fence waited on
        // above guarantees this slot's previous submission has completed, so
        // resetting its pool is safe.
        mVkCommandBuffer = mVkCommandBuffers[mFrameIndex];
        // Point the current-frame descriptor-set aliases at this frame's ring
        // slot so the pass binders stay index-agnostic.
        mMatricesDescriptorSet = mMatricesDescriptorSets[mFrameIndex];
        mLightsDescriptorSet = mLightsDescriptorSets[mFrameIndex];
        mClusterParamsDescriptorSet = mClusterParamsDescriptorSets[mFrameIndex];
        mGlobalsDescriptorSet = mGlobalsDescriptorSets[mFrameIndex];
        mShadowParamsDescriptorSet = mShadowParamsDescriptorSets[mFrameIndex];
        mSpotShadowParamsDescriptorSet = mSpotShadowParamsDescriptorSets[mFrameIndex];
        mPointShadowParamsDescriptorSet = mPointShadowParamsDescriptorSets[mFrameIndex];
        vkResetCommandPool ( mVulkanRenderer.GetDevice(), mVkCommandPools[mFrameIndex], 0 );
        if ( VkResult result = vkBeginCommandBuffer ( mVkCommandBuffer, &command_buffer_begin_info ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  Error Code: " << result << " at " << __func__ << " line " << __LINE__ << " " << std::endl;
        }

        vkCmdSetViewport ( mVkCommandBuffer, 0, 1, &mVkViewport );
        vkCmdSetScissor ( mVkCommandBuffer, 0, 1, &mVkScissor );
        // Depth bias is dynamic and enabled on every pipeline; default it to
        // zero for the frame so normal geometry is unbiased. Only the shadow
        // depth pass overrides this with a non-zero slope/constant bias.
        vkCmdSetDepthBias ( mVkCommandBuffer, 0.0f, 0.0f, 0.0f );
    }

    void VulkanWindow::BeginRenderPass()
    {
        // [0] scene colour, [1] G-buffer normal+roughness, [2] G-buffer specular
        // weight, [3] depth/stencil.
        /**@todo Allow for changing the clear values.*/
        std::array<VkClearValue, 4> clear_values{};
        clear_values[0].color.float32[0] = 0.5f;
        clear_values[0].color.float32[1] = 0.5f;
        clear_values[0].color.float32[2] = 0.5f;
        clear_values[0].color.float32[3] = 0.0f;
        // Zeroed G-buffer: an untouched pixel has zero specular weight, so the
        // composite adds no reflection there.
        clear_values[1].color.float32[0] = 0.0f;
        clear_values[1].color.float32[1] = 0.0f;
        clear_values[1].color.float32[2] = 0.0f;
        clear_values[1].color.float32[3] = 0.0f;
        clear_values[2].color.float32[0] = 0.0f;
        clear_values[2].color.float32[1] = 0.0f;
        clear_values[2].color.float32[2] = 0.0f;
        clear_values[2].color.float32[3] = 0.0f;
        clear_values[3].depthStencil.depth = 1.0f;
        clear_values[3].depthStencil.stencil = 0;

        VkRenderPassBeginInfo render_pass_begin_info{};
        render_pass_begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render_pass_begin_info.renderPass = mVkRenderPass;
        render_pass_begin_info.framebuffer = mVkHdrFramebuffer[mFrameIndex];
        render_pass_begin_info.renderArea = mVkScissor;
        render_pass_begin_info.clearValueCount = static_cast<uint32_t> ( clear_values.size() );
        render_pass_begin_info.pClearValues = clear_values.data();
        vkCmdBeginRenderPass ( mVkCommandBuffer, &render_pass_begin_info, VK_SUBPASS_CONTENTS_INLINE );
    }

    void VulkanWindow::BeginShadingRenderPass()
    {
        // Without a depth pre-pass (no lighting pipeline) there is no stored
        // depth to reuse, so clear as usual. mActiveCullEnabled marks that the
        // depth pre-pass + Hi-Z ran this frame and left depth in ATTACHMENT.
        if ( !mActiveCullEnabled )
        {
            BeginRenderPass();
            return;
        }
        // Colour clears (throwaway pre-pass sentinels); depth LOADs the pre-pass
        // result for early-Z. The depth clear value is ignored under loadOp LOAD.
        std::array<VkClearValue, 4> clear_values{};
        clear_values[0].color.float32[0] = 0.5f;
        clear_values[0].color.float32[1] = 0.5f;
        clear_values[0].color.float32[2] = 0.5f;
        clear_values[0].color.float32[3] = 0.0f;
        clear_values[3].depthStencil.depth = 1.0f;
        VkRenderPassBeginInfo render_pass_begin_info{};
        render_pass_begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render_pass_begin_info.renderPass = mVkShadingRenderPass;
        render_pass_begin_info.framebuffer = mVkHdrFramebuffer[mFrameIndex];
        render_pass_begin_info.renderArea = mVkScissor;
        render_pass_begin_info.clearValueCount = static_cast<uint32_t> ( clear_values.size() );
        render_pass_begin_info.pClearValues = clear_values.data();
        vkCmdBeginRenderPass ( mVkCommandBuffer, &render_pass_begin_info, VK_SUBPASS_CONTENTS_INLINE );
    }

    void VulkanWindow::BeginRender ( const Pipeline* aComputePipeline )
    {
        BeginFrame();
        if ( aComputePipeline != nullptr )
        {
            // Enable active-cluster culling for this frame and refresh the
            // ClusterParams UBO so the light-cull stage sees screen.w = 1.
            mActiveCullEnabled = true;
            UpdateClusterParams();
            // Lazily load the renderer-owned marking pipeline that substitutes
            // the scene's draw pipelines during the depth pre-pass.
            if ( !mClusterMarkLoaded )
            {
                mClusterMarkPipeline.LoadBuiltin ( BuiltinProgram::DEPTH_PREPASS );
                mClusterMarkLoaded = true;
            }
            // Stage 0: build the cluster AABBs, reset the index allocator and
            // clear the per-cluster active flags before the mark pass runs.
            DispatchClusterBuild ( *aComputePipeline );
            Barrier();
            // Begin the depth pre-pass; the application's first geometry
            // traversal records into it with the marking pipeline substituted.
            BeginRenderPass();
        }
        else
        {
            mActiveCullEnabled = false;
            UpdateClusterParams();
            // No clustering this frame: still hand the clustered fragment
            // shader valid, empty light buffers so it reads zero lights per
            // cluster instead of sampling an unbound buffer.
            mFrameLightGrid = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( CLUSTER_COUNT * sizeof ( GpuLightGridCell ) );
            mFrameLightIndexList = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( LIGHT_INDEX_LIST_CAPACITY * sizeof ( uint32_t ) );
            if ( void * grid = mFrameLightGrid.Map() )
            {
                std::memset ( grid, 0, CLUSTER_COUNT * sizeof ( GpuLightGridCell ) );
                mFrameLightGrid.Unmap();
            }
        }
    }

    void VulkanWindow::EndDepthPrePass ( const Pipeline* aComputePipeline )
    {
        // End the depth pre-pass render pass so light culling can run outside
        // any render pass.
        vkCmdEndRenderPass ( mVkCommandBuffer );
        // The mark pass wrote the per-cluster active flags from the fragment
        // shader; make those writes visible to the light-cull compute stage.
        Barrier();
        // Reduce the stored pre-pass depth into the Hi-Z pyramid before light
        // culling, so the shading GPU cull can reject occluded instances. Runs
        // outside any render pass, which EndDepthPrePass guarantees.
        BuildHiZPyramid();
        if ( aComputePipeline != nullptr )
        {
            DispatchLightCull ( *aComputePipeline );
        }
        // The shading render pass is begun later by SubmitRenderQueue(Shading),
        // so a GPU cull-compute can run here (outside any render pass) first.
    }

    void VulkanWindow::DispatchClusterBuild ( const Pipeline& aComputePipeline )
    {
        // One workgroup per 64 clusters (clustering compute stages use local_size_x=64).
        constexpr uint32_t group_count = ( CLUSTER_COUNT + 63u ) / 64u;

        // Allocate the per-frame clustering buffers. They persist as members so
        // both this build dispatch and the post-mark light-cull dispatch bind
        // the same storage; reflection silently drops the blocks a given stage
        // does not declare.
        mFrameClusterAABBs = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( CLUSTER_COUNT * sizeof ( GpuClusterAABB ) );
        mFrameLightGrid = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( CLUSTER_COUNT * sizeof ( GpuLightGridCell ) );
        mFrameLightIndexList = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( LIGHT_INDEX_LIST_CAPACITY * sizeof ( uint32_t ) );
        // Global atomic allocator for the flat LightIndexList (R1). cluster_build
        // zeroes it from invocation 0, so no host-side initialisation is needed.
        mFrameLightIndexCounter = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( sizeof ( uint32_t ) );
        // Per-cluster active flags (R2): cluster_build clears them, the mark
        // pass sets them, the light-cull stage reads them.
        mFrameClusterActive = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( CLUSTER_COUNT * sizeof ( uint32_t ) );

        const StorageBufferBinding bindings[]
        {
            { Mesh::BindingLocations::CLUSTER_AABBS, &mFrameClusterAABBs },
            { Mesh::BindingLocations::LIGHT_GRID, &mFrameLightGrid },
            { Mesh::BindingLocations::LIGHT_INDEX_LIST, &mFrameLightIndexList },
            { Mesh::BindingLocations::LIGHT_INDEX_COUNTER, &mFrameLightIndexCounter },
            { Mesh::BindingLocations::CLUSTER_ACTIVE, &mFrameClusterActive },
        };

        // Stage 0 only: build AABBs, reset the allocator and clear active flags.
        Dispatch ( aComputePipeline, group_count, 1, 1, bindings, 0 );
    }

    void VulkanWindow::DispatchLightCull ( const Pipeline& aComputePipeline )
    {
        constexpr uint32_t group_count = ( CLUSTER_COUNT + 63u ) / 64u;

        const StorageBufferBinding bindings[]
        {
            { Mesh::BindingLocations::CLUSTER_AABBS, &mFrameClusterAABBs },
            { Mesh::BindingLocations::LIGHT_GRID, &mFrameLightGrid },
            { Mesh::BindingLocations::LIGHT_INDEX_LIST, &mFrameLightIndexList },
            { Mesh::BindingLocations::LIGHT_INDEX_COUNTER, &mFrameLightIndexCounter },
            { Mesh::BindingLocations::CLUSTER_ACTIVE, &mFrameClusterActive },
        };

        // Stages 1..N: cull lights against the AABBs, skipping the clusters the
        // depth pre-pass left inactive. A barrier between stages keeps each
        // stage's writes visible to the next and, after the last stage, to the
        // fragment shader of the main color pass.
        const uint32_t stage_count = aComputePipeline.GetComputeStageCount ( mVulkanRenderer.GetName() );
        for ( uint32_t stage = 1; stage < stage_count; ++stage )
        {
            Dispatch ( aComputePipeline, group_count, 1, 1, bindings, stage );
            Barrier();
        }
    }

    void VulkanWindow::BuildHiZPyramid()
    {
        if ( mVkHiZImage[mFrameIndex] == VK_NULL_HANDLE || mHiZMipCount == 0 )
        {
            return;
        }
        if ( !mHiZBuildLoaded )
        {
            mHiZBuildPipeline.LoadBuiltin ( BuiltinProgram::HIZ );
            mHiZBuildLoaded = true;
        }
        const VulkanPipeline* pipeline = mVulkanRenderer.GetVulkanPipeline ( mHiZBuildPipeline );
        if ( pipeline == nullptr )
        {
            return;
        }

        // 1. Make the depth pre-pass's stored depth (storeOp = STORE) sampleable
        //    by the reducer. After the pre-pass render pass ends the depth is in
        //    the render pass's depth finalLayout (DEPTH_STENCIL_ATTACHMENT_OPTIMAL).
        VkImageMemoryBarrier depth_barrier{};
        depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depth_barrier.image = mVkDepthStencilImage[mFrameIndex];
        depth_barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( mHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        depth_barrier.subresourceRange.levelCount = 1;
        depth_barrier.subresourceRange.layerCount = 1;
        depth_barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth_barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        depth_barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        depth_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &depth_barrier );

        // 2. Move the whole Hi-Z image to GENERAL (imageStore writes AND sampled
        //    reads are both valid there), discarding last frame's contents -- the
        //    per-frame fence already ordered the previous use of this slot.
        VkImageMemoryBarrier hiz_barrier{};
        hiz_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        hiz_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        hiz_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        hiz_barrier.image = mVkHiZImage[mFrameIndex];
        hiz_barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        hiz_barrier.subresourceRange.levelCount = mHiZMipCount;
        hiz_barrier.subresourceRange.layerCount = 1;
        hiz_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        hiz_barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        hiz_barrier.srcAccessMask = 0;
        hiz_barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &hiz_barrier );

        // 3. Reduce level by level. hiz_build reflects both its sets to the
        //    "Samplers" bucket (indistinguishable by name), so bind them by fixed
        //    index: set 0 = source sampler, set 1 = dest storage image.
        vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->GetVkComputePipeline ( 0 ) );
        for ( uint32_t level = 0; level < mHiZMipCount; ++level )
        {
            const VkDescriptorSet sets[]
            {
                mHiZSourceSets[mFrameIndex][level],
                mHiZDestSets[mFrameIndex][level],
            };
            vkCmdBindDescriptorSets ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(), 0, 2, sets, 0, nullptr );
            uint32_t level_w = mHiZBaseExtent.width >> level;
            uint32_t level_h = mHiZBaseExtent.height >> level;
            if ( level_w == 0u )
            {
                level_w = 1u;
            }
            if ( level_h == 0u )
            {
                level_h = 1u;
            }
            vkCmdDispatch ( mVkCommandBuffer, ( level_w + 7u ) / 8u, ( level_h + 7u ) / 8u, 1u );
            // Make this mip's writes visible as the next mip's sampled source and,
            // after the last mip, to the shading cull that samples the pyramid.
            Barrier();
        }

        // Return the scene depth to the attachment layout so the shading pass can
        // LOAD it for early-Z (mVkShadingRenderPass declares the depth attachment
        // initial layout as ATTACHMENT_OPTIMAL). Orders after the level-0 sample.
        VkImageMemoryBarrier depth_restore{};
        depth_restore.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        depth_restore.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depth_restore.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depth_restore.image = mVkDepthStencilImage[mFrameIndex];
        depth_restore.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( mHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        depth_restore.subresourceRange.levelCount = 1;
        depth_restore.subresourceRange.layerCount = 1;
        depth_restore.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        depth_restore.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth_restore.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        depth_restore.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &depth_restore );
    }

    void VulkanWindow::EndRender()
    {
        // Draw the skybox into the still-open scene pass (HDR colour + depth):
        // depth-tested at (just inside) the far plane so geometry occludes it,
        // shaded in linear space so the tonemap pass exposes it with the rest of
        // the frame. Only when the scene provided an environment map.
        if ( mSkyboxLoaded && mEnvDescriptorSet != VK_NULL_HANDLE )
        {
            const VulkanPipeline* skybox_pipeline = mVulkanRenderer.GetVulkanPipeline ( mSkyboxPipeline, mVkRenderPass );
            vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, skybox_pipeline->GetVkPipeline() );
            vkCmdSetPrimitiveTopology ( mVkCommandBuffer, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST );
            vkCmdSetDepthBias ( mVkCommandBuffer, 0.0f, 0.0f, 0.0f );
            if ( uint32_t matrices_set = skybox_pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::MATRICES );
                 matrices_set != std::numeric_limits<uint32_t>::max() )
            {
                vkCmdBindDescriptorSets ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          skybox_pipeline->GetPipelineLayout(), matrices_set, 1, &mMatricesDescriptorSet, 0, nullptr );
            }
            if ( uint32_t sampler_set = skybox_pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::SAMPLERS );
                 sampler_set != std::numeric_limits<uint32_t>::max() )
            {
                vkCmdBindDescriptorSets ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          skybox_pipeline->GetPipelineLayout(), sampler_set, 1, &mEnvDescriptorSet, 0, nullptr );
            }
            vkCmdDraw ( mVkCommandBuffer, 3, 1, 0, 0 );
        }
        vkCmdEndRenderPass ( mVkCommandBuffer );

        // Transition the scene depth to a read-only layout so the composite pass
        // can sample it (SSR reconstructs view-space positions from it and marches
        // reflection rays against it).
        VkImageMemoryBarrier depth_barrier{};
        depth_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        depth_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depth_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depth_barrier.image = mVkDepthStencilImage[mFrameIndex];
        depth_barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | ( mHasStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0 );
        depth_barrier.subresourceRange.levelCount = 1;
        depth_barrier.subresourceRange.layerCount = 1;
        depth_barrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth_barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        depth_barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        depth_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &depth_barrier );

        // Resolve the linear HDR scene target to the swapchain: a second render
        // pass runs the fullscreen tonemap pipeline (exposure + ACES tone map +
        // sRGB encode), sampling the HDR colour image the scene pass left in
        // SHADER_READ_ONLY. The fullscreen triangle needs no vertex buffer.
        if ( !mTonemapLoaded )
        {
            mTonemapPipeline.LoadBuiltin ( BuiltinProgram::TONEMAP );
            mTonemapLoaded = true;
        }
        const VulkanPipeline* tonemap_pipeline = mVulkanRenderer.GetVulkanPipeline ( mTonemapPipeline, mVkTonemapRenderPass );
        VkRenderPassBeginInfo tonemap_begin_info{};
        tonemap_begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        tonemap_begin_info.renderPass = mVkTonemapRenderPass;
        tonemap_begin_info.framebuffer = mVkFramebuffers[mActiveImageIndex];
        tonemap_begin_info.renderArea = mVkScissor;
        tonemap_begin_info.clearValueCount = 0;
        tonemap_begin_info.pClearValues = nullptr;
        vkCmdBeginRenderPass ( mVkCommandBuffer, &tonemap_begin_info, VK_SUBPASS_CONTENTS_INLINE );
        vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemap_pipeline->GetVkPipeline() );
        vkCmdSetPrimitiveTopology ( mVkCommandBuffer, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST );
        // The tonemap pipeline inherits the engine-wide dynamic depth-bias
        // state; it draws no depth, so keep it at zero for this pass.
        vkCmdSetDepthBias ( mVkCommandBuffer, 0.0f, 0.0f, 0.0f );
        vkCmdBindDescriptorSets ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  tonemap_pipeline->GetPipelineLayout(), 0, 1, &mTonemapDescriptorSet[mFrameIndex], 0, nullptr );
        // The deferred-specular composite also needs the camera matrices (to
        // build the per-pixel view ray), the scene globals (flat-ambient
        // fallback) and the prefiltered environment cube. Bind the engine-owned
        // sets at the indices the tonemap pipeline reflected them to.
        auto bind_composite_set = [&] ( uint32_t aBinding, VkDescriptorSet aSet )
        {
            if ( uint32_t set_index = tonemap_pipeline->GetDescriptorSetIndex ( aBinding ); set_index != std::numeric_limits<uint32_t>::max() )
            {
                vkCmdBindDescriptorSets ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          tonemap_pipeline->GetPipelineLayout(), set_index, 1, &aSet, 0, nullptr );
            }
        };
        bind_composite_set ( Mesh::BindingLocations::MATRICES, mMatricesDescriptorSet );
        bind_composite_set ( Mesh::BindingLocations::GLOBALS, mGlobalsDescriptorSet );
        bind_composite_set ( Mesh::BindingLocations::PREFILTERED_ENVIRONMENT, mPrefilteredEnvDescriptorSet );
        vkCmdDraw ( mVkCommandBuffer, 3, 1, 0, 0 );
        vkCmdEndRenderPass ( mVkCommandBuffer );

        if ( mCaptureRequested )
        {
            RecordCaptureCopy();
        }

        if ( VkResult result = vkEndCommandBuffer ( mVkCommandBuffer ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  " << __func__ << " " << __LINE__ << " " << std::endl;
        }
        VkSubmitInfo submit_info{};
        VkPipelineStageFlags wait_stages{ VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.waitSemaphoreCount = 1;
        submit_info.pWaitSemaphores = &mVkAcquireSemaphores[mFrameIndex];
        submit_info.pWaitDstStageMask = &wait_stages;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &mVkCommandBuffer;
        submit_info.signalSemaphoreCount = 1;
        submit_info.pSignalSemaphores = &mVkSubmitSemaphores[mActiveImageIndex];
        // Reset this frame's fence immediately before the submit that signals
        // it. It stayed signalled through BeginFrame's waits (including the
        // images-in-flight guard, which may reference this same fence), so no
        // wait could have deadlocked on it.
        if ( VkResult result = vkResetFences ( mVulkanRenderer.GetDevice(), 1, &mVkFences[mFrameIndex] ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  " << __func__ << " " << __LINE__ << " " << std::endl;
        }
        if ( VkResult result = vkQueueSubmit ( mVulkanRenderer.GetQueue(), 1, &submit_info, mVkFences[mFrameIndex] ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  " << __func__ << " " << __LINE__ << " " << std::endl;
            if ( result == VK_ERROR_DEVICE_LOST )
            {
                mVulkanRenderer.NotifyDeviceLost();
            }
        }
        std::array<VkResult, 1> result_array{ { VkResult::VK_SUCCESS } };
        VkPresentInfoKHR present_info{};
        present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present_info.waitSemaphoreCount = 1;
        present_info.pWaitSemaphores = &mVkSubmitSemaphores[mActiveImageIndex];
        present_info.swapchainCount = 1;
        present_info.pSwapchains = &mVkSwapchainKHR;
        present_info.pImageIndices = &mActiveImageIndex;
        present_info.pResults = result_array.data();
        if ( VkResult result = vkQueuePresentKHR ( mVulkanRenderer.GetQueue(), &present_info ) )
        {
            std::cout << LogLevel::Error << GetVulkanResultString ( result ) << "  " << __func__ << " " << __LINE__ << " " << std::endl;
            if ( result == VK_ERROR_DEVICE_LOST )
            {
                mVulkanRenderer.NotifyDeviceLost();
            }
        }
        // A per-swapchain present result can also surface the device loss even
        // when the aggregate return did not; recover on that too.
        if ( result_array[0] == VK_ERROR_DEVICE_LOST )
        {
            mVulkanRenderer.NotifyDeviceLost();
        }
        mMemoryPoolBuffers[mFrameIndex].Reset();
        mStorageMemoryPoolBuffers[mFrameIndex].Reset();
        mFrameBegun = false;
        // Advance to the next ring slot for command buffers and transient
        // pools (and, in later steps, per-frame buffers/targets). Independent of
        // the swapchain image index resolved by vkAcquireNextImageKHR.
        mFrameIndex = ( mFrameIndex + 1 ) % kFramesInFlight;
    }

    // Dense lookup table indexed by Topology (a contiguous enum), replacing a
    // per-draw std::unordered_map::at hash lookup with a direct array index.
    static constexpr std::array < VkPrimitiveTopology, PATCH_LIST + 1 > TopologyMap
    {
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,                 // UNDEFINED (unused; safe default)
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST,                    // POINT_LIST
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,                    // LINE_STRIP
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST,                     // LINE_LIST
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,                // TRIANGLE_STRIP
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN,                  // TRIANGLE_FAN
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,                 // TRIANGLE_LIST
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,      // LINE_LIST_WITH_ADJACENCY
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY,     // LINE_STRIP_WITH_ADJACENCY
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,  // TRIANGLE_LIST_WITH_ADJACENCY
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY, // TRIANGLE_STRIP_WITH_ADJACENCY
        VK_PRIMITIVE_TOPOLOGY_PATCH_LIST,                    // PATCH_LIST
    };

    void VulkanWindow::Render ( const Matrix4x4& aModelMatrix,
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
        // A single object: hardware-instanced aInstanceCount times (e.g. the
        // editor grid draws one line matrix repeated across gl_InstanceIndex).
        RenderCommon ( { &aModelMatrix, 1 }, aMesh, aPipeline, aMaterial, aTopology,
                       aVertexStart, aVertexCount, aInstanceCount, aFirstInstance,
                       aSkinnedVertices, aRenderPass );
    }

#ifndef NDEBUG
    namespace
    {
        // Debug-only regression guard for the per-pass binding helpers below.
        // Every descriptor set a pipeline reflects must be one that some binder in
        // the active render pass handles. If a shader gains a new descriptor set
        // but the matching Bind*PassSets/caller sequence is not updated, that set
        // would silently go unbound and the GPU would fault at draw time (device
        // lost) -- exactly the class of bug that unifying the draw paths is meant
        // to prevent. Assert at the bind site so the omission is caught loudly.
        void AssertDescriptorSetsHandled ( const VulkanPipeline* aPipeline,
                                           std::initializer_list<uint32_t> aHandledHashes )
        {
            for ( const VulkanDescriptorSetInfo& descriptor_set : aPipeline->GetDescriptorSetInfos() )
            {
                assert ( std::find ( aHandledHashes.begin(), aHandledHashes.end(), descriptor_set.hash ) != aHandledHashes.end() &&
                         "Pipeline reflects a descriptor set that no binder handles for this render pass; "
                         "wire it into the matching Bind*PassSets helper (and this handled-set list)." );
            }
        }
    }
#endif

    void VulkanWindow::BindShadingPassSets ( const VulkanPipeline* aPipeline ) const
    {
#ifndef NDEBUG
        // Engine sets bound here, plus MATERIAL/SAMPLERS (VulkanMaterial::Bind),
        // INSTANCE_MATRICES (BindObjectMatrices) and INSTANCE_MATERIALS
        // (BindInstanceMaterials) bound by the caller after us.
        AssertDescriptorSetsHandled ( aPipeline,
        {
            Mesh::BindingLocations::MATRICES, Mesh::BindingLocations::LIGHTS,
            Mesh::BindingLocations::CLUSTER_PARAMS, Mesh::BindingLocations::GLOBALS,
            Mesh::BindingLocations::LIGHT_GRID, Mesh::BindingLocations::LIGHT_INDEX_LIST,
            Mesh::BindingLocations::SHADOW_PARAMS, Mesh::BindingLocations::SHADOW_MAP,
            Mesh::BindingLocations::SPOT_SHADOW_PARAMS, Mesh::BindingLocations::SPOT_SHADOW_MAP,
            Mesh::BindingLocations::POINT_SHADOW_PARAMS, Mesh::BindingLocations::POINT_SHADOW_MAP,
            Mesh::BindingLocations::PREFILTERED_ENVIRONMENT,
            Mesh::BindingLocations::BINDLESS,
            Mesh::BindingLocations::MATERIAL, Mesh::BindingLocations::SAMPLERS,
            Mesh::BindingLocations::INSTANCE_MATRICES, Mesh::BindingLocations::INSTANCE_MATERIALS,
        } );
#endif
        // Bind an engine-owned descriptor set at its reflected set index, if the
        // pipeline declares it.
        auto bind = [&] ( uint32_t aBinding, VkDescriptorSet aSet )
        {
            if ( uint32_t set_index = aPipeline->GetDescriptorSetIndex ( aBinding ); set_index != std::numeric_limits<uint32_t>::max() )
            {
                vkCmdBindDescriptorSets ( GetCommandBuffer(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          aPipeline->GetPipelineLayout(), set_index, 1, &aSet, 0, nullptr );
            }
        };
        // Clustered Forward+ light lists live in single-frame pool buffers bound
        // with a dynamic offset; skip when the light-cull stage produced none.
        auto bind_cluster_storage = [&] ( uint32_t aBinding, const BufferAccessor & aAccessor )
        {
            if ( aAccessor.GetMemoryPoolBuffer() == nullptr )
            {
                return;
            }
            if ( uint32_t set_index = aPipeline->GetDescriptorSetIndex ( aBinding ); set_index != std::numeric_limits<uint32_t>::max() )
            {
                const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
                    reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( aAccessor.GetMemoryPoolBuffer() );
                uint32_t dynamic_offset = 0;
                vkCmdBindDescriptorSets ( GetCommandBuffer(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          aPipeline->GetPipelineLayout(), set_index, 1,
                                          &memory_pool_buffer->GetDescriptorSet ( aAccessor.GetOffset() ), 1, &dynamic_offset );
            }
        };
        // A shader may either declare each engine resource as its own descriptor
        // set, or pack several into one set (MoltenVK allows at most 8 sets per
        // pipeline layout). A packed set is named after its binding 0, so a
        // binding count above one means the packed set is bound whole and the
        // members must not be bound individually.
        const bool packed_frame_params =
            aPipeline->GetDescriptorSetBindingCount ( Mesh::BindingLocations::MATRICES ) > 1;
        const bool packed_shadow_maps =
            aPipeline->GetDescriptorSetBindingCount ( Mesh::BindingLocations::SHADOW_MAP ) > 1;
        if ( packed_frame_params )
        {
            bind ( Mesh::BindingLocations::MATRICES, mFrameParamsDescriptorSets[mFrameIndex] );
        }
        else
        {
            bind ( Mesh::BindingLocations::MATRICES, mMatricesDescriptorSet );
            bind ( Mesh::BindingLocations::LIGHTS, mLightsDescriptorSet );
            bind ( Mesh::BindingLocations::CLUSTER_PARAMS, mClusterParamsDescriptorSet );
            bind ( Mesh::BindingLocations::GLOBALS, mGlobalsDescriptorSet );
            bind ( Mesh::BindingLocations::SHADOW_PARAMS, mShadowParamsDescriptorSet );
            bind ( Mesh::BindingLocations::SPOT_SHADOW_PARAMS, mSpotShadowParamsDescriptorSet );
            bind ( Mesh::BindingLocations::POINT_SHADOW_PARAMS, mPointShadowParamsDescriptorSet );
        }
        if ( packed_shadow_maps )
        {
            bind ( Mesh::BindingLocations::SHADOW_MAP, mShadowMapsDescriptorSets[mFrameIndex] );
        }
        else
        {
            bind ( Mesh::BindingLocations::SHADOW_MAP, mShadowMapDescriptorSet[mFrameIndex] );
            bind ( Mesh::BindingLocations::SPOT_SHADOW_MAP, mSpotShadowMapDescriptorSet[mFrameIndex] );
            bind ( Mesh::BindingLocations::POINT_SHADOW_MAP, mPointShadowMapDescriptorSet );
        }
        // The light lists stay in their own sets: they live in single-frame pool
        // buffers whose descriptor sets are owned by the pool, one per binding.
        bind_cluster_storage ( Mesh::BindingLocations::LIGHT_GRID, mFrameLightGrid );
        bind_cluster_storage ( Mesh::BindingLocations::LIGHT_INDEX_LIST, mFrameLightIndexList );
        bind ( Mesh::BindingLocations::PREFILTERED_ENVIRONMENT, mPrefilteredEnvDescriptorSet );
        // The renderer-owned global bindless set (texture array + material
        // storage buffer); bound at its reflected index when the pipeline is a
        // bindless shading pipeline.
        bind ( Mesh::BindingLocations::BINDLESS, mVulkanRenderer.GetBindlessDescriptorSet() );
    }

    void VulkanWindow::BindDepthPrePassSets ( const VulkanPipeline* aPipeline ) const
    {
#ifndef NDEBUG
        // Plus INSTANCE_MATRICES bound by the caller (BindObjectMatrices).
        AssertDescriptorSetsHandled ( aPipeline,
        {
            Mesh::BindingLocations::MATRICES, Mesh::BindingLocations::CLUSTER_PARAMS,
            Mesh::BindingLocations::CLUSTER_ACTIVE, Mesh::BindingLocations::INSTANCE_MATRICES,
        } );
#endif
        auto bind = [&] ( uint32_t aBinding, VkDescriptorSet aSet )
        {
            if ( uint32_t set_index = aPipeline->GetDescriptorSetIndex ( aBinding ); set_index != std::numeric_limits<uint32_t>::max() )
            {
                vkCmdBindDescriptorSets ( GetCommandBuffer(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          aPipeline->GetPipelineLayout(), set_index, 1, &aSet, 0, nullptr );
            }
        };
        bind ( Mesh::BindingLocations::MATRICES, mMatricesDescriptorSet );
        bind ( Mesh::BindingLocations::CLUSTER_PARAMS, mClusterParamsDescriptorSet );
        if ( mFrameClusterActive.GetMemoryPoolBuffer() != nullptr )
        {
            if ( uint32_t active_set_index = aPipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::CLUSTER_ACTIVE ); active_set_index != std::numeric_limits<uint32_t>::max() )
            {
                const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
                    reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( mFrameClusterActive.GetMemoryPoolBuffer() );
                uint32_t dynamic_offset = 0;
                vkCmdBindDescriptorSets ( GetCommandBuffer(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                                          aPipeline->GetPipelineLayout(), active_set_index, 1,
                                          &memory_pool_buffer->GetDescriptorSet ( mFrameClusterActive.GetOffset() ), 1, &dynamic_offset );
            }
        }
    }

    void VulkanWindow::BindShadowPassSets ( const VulkanPipeline* aPipeline ) const
    {
#ifndef NDEBUG
        // Plus INSTANCE_MATRICES bound by the caller (BindObjectMatrices).
        AssertDescriptorSetsHandled ( aPipeline,
        {
            Mesh::BindingLocations::SHADOW_PARAMS, Mesh::BindingLocations::INSTANCE_MATRICES,
        } );
#endif
        if ( uint32_t shadow_params_set_index = aPipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::SHADOW_PARAMS ); shadow_params_set_index != std::numeric_limits<uint32_t>::max() )
        {
            // Point passes bind their caster's six-face matrix set, spot passes
            // their slot's set, the directional pass the directional set.
            const VkDescriptorSet shadow_depth_set = mInPointShadowPass
                ? mPointShadowDepthMatricesDescriptorSets[mFrameIndex][mCurrentPointShadowCaster]
                : mInSpotShadowPass
                ? mSpotShadowDepthMatricesDescriptorSets[mFrameIndex][mCurrentSpotShadowSlot]
                : mShadowParamsDescriptorSet;
            vkCmdBindDescriptorSets ( GetCommandBuffer(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                                      aPipeline->GetPipelineLayout(), shadow_params_set_index, 1, &shadow_depth_set, 0, nullptr );
        }
    }

    void VulkanWindow::BindObjectMatrices ( const VulkanPipeline* aPipeline, std::span<const Matrix4x4> aMatrices ) const
    {
        uint32_t set_index = aPipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::INSTANCE_MATRICES );
        if ( set_index == std::numeric_limits<uint32_t>::max() )
        {
            return;
        }
        const size_t size = aMatrices.size() * sizeof ( float ) * 16;
        // High-frequency per-draw allocation. Each allocation gets its own
        // descriptor set whose buffer range is exactly this allocation, bound
        // with a zero dynamic offset: a dynamic offset combined with a
        // VK_WHOLE_SIZE range is illegal (VUID-vkCmdBindDescriptorSets-
        // pDescriptorSets-06715). The descriptor pool grows on demand, so the
        // number of batched draws is not bounded by a fixed pool capacity.
        BufferAccessor object_matrices = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( size );
        object_matrices.WriteMemory ( 0, size, aMatrices.data() );
        const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
            reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( object_matrices.GetMemoryPoolBuffer() );
        size_t offset = object_matrices.GetOffset();
        uint32_t dynamic_offset = 0;
        vkCmdBindDescriptorSets ( GetCommandBuffer(),
                                  VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  aPipeline->GetPipelineLayout(),
                                  set_index,
                                  1,
                                  &memory_pool_buffer->GetDescriptorSet ( offset ), 1, &dynamic_offset );
    }

    void VulkanWindow::BindInstanceMaterials ( const VulkanPipeline* aPipeline, std::span<const uint32_t> aMaterialIndices ) const
    {
        uint32_t set_index = aPipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::INSTANCE_MATERIALS );
        if ( set_index == std::numeric_limits<uint32_t>::max() || aMaterialIndices.empty() )
        {
            return;
        }
        // One bindless material index per instance, uploaded to a transient
        // per-draw storage allocation with its own descriptor set and a zero
        // dynamic offset, like BindObjectMatrices.
        const size_t size = aMaterialIndices.size() * sizeof ( uint32_t );
        BufferAccessor instance_materials = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( size );
        instance_materials.WriteMemory ( 0, size, aMaterialIndices.data() );
        const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
            reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( instance_materials.GetMemoryPoolBuffer() );
        size_t offset = instance_materials.GetOffset();
        uint32_t dynamic_offset = 0;
        vkCmdBindDescriptorSets ( GetCommandBuffer(),
                                  VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  aPipeline->GetPipelineLayout(),
                                  set_index,
                                  1,
                                  &memory_pool_buffer->GetDescriptorSet ( offset ), 1, &dynamic_offset );
    }

    void VulkanWindow::RenderMultiBatch ( const Pipeline& aPipeline, std::span<const Matrix4x4> aTransforms,
                                          std::span<const Mesh* const> aMeshes, std::span<const Material* const> aMaterials,
                                          RenderPass aRenderPass ) const
    {
        if ( aMeshes.empty() )
        {
            return;
        }
        // Same pass-pipeline selection as RenderCommon: the shadow / depth-pre
        // passes substitute the renderer's shadow-depth / cluster-mark pipeline.
        const VulkanPipeline* pipeline = nullptr;
        switch ( aRenderPass )
        {
        case RenderPass::ShadowPass:
            pipeline = mVulkanRenderer.GetVulkanPipeline ( mInPointShadowPass ? mPointShadowDepthPipeline : mShadowDepthPipeline,
                       *aMeshes.front(),
                       mInPointShadowPass ? mVkPointShadowRenderPass : mVkShadowRenderPass );
            break;
        case RenderPass::DepthPrePass:
            pipeline = mVulkanRenderer.GetVulkanPipeline ( mClusterMarkPipeline, *aMeshes.front() );
            break;
        default:
            pipeline = mVulkanRenderer.GetVulkanPipeline ( aPipeline, *aMeshes.front() );
            break;
        }
        vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->GetVkPipeline() );
        vkCmdSetPrimitiveTopology ( mVkCommandBuffer, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST );
        switch ( aRenderPass )
        {
        case RenderPass::ShadowPass:
            BindShadowPassSets ( pipeline );
            break;
        case RenderPass::DepthPrePass:
            BindDepthPrePassSets ( pipeline );
            break;
        default:
            BindShadingPassSets ( pipeline );
            break;
        }
        // Every instance's model matrix goes into one shared InstanceMatrices
        // allocation; each command's firstInstance selects its slice.
        BindObjectMatrices ( pipeline, aTransforms );
        // Shading pass: push the (constant) material storage buffer address once,
        // then upload the per-instance bindless material indices the fragment
        // shader reads through the flat varying.
        if ( aRenderPass != RenderPass::ShadowPass && aRenderPass != RenderPass::DepthPrePass )
        {
            if ( const VkPushConstantRange& material_buffer = pipeline->GetPushConstantMaterialBuffer(); material_buffer.size != 0 )
            {
                VkDeviceAddress material_buffer_address = mVulkanRenderer.GetMaterialStorageBufferDeviceAddress();
                vkCmdPushConstants ( mVkCommandBuffer, pipeline->GetPipelineLayout(),
                                     material_buffer.stageFlags, material_buffer.offset, material_buffer.size,
                                     &material_buffer_address );
            }
            mInstanceMaterialIndices.clear();
            mInstanceMaterialIndices.reserve ( aMaterials.size() );
            for ( const Material * material : aMaterials )
            {
                mInstanceMaterialIndices.push_back ( material != nullptr ? mVulkanRenderer.GetVulkanMaterial ( *material )->GetBindlessMaterialIndex() : 0u );
            }
            BindInstanceMaterials ( pipeline, mInstanceMaterialIndices );
        }
        // Every mesh here is pooled and shares the pipeline's vertex stride, so
        // binding one pooled mesh binds the shared vertex + index pool buffers for
        // all of them; each command's base vertex / first index picks its mesh.
        mVulkanRenderer.GetVulkanMesh ( *aMeshes.front() )->Bind ( mVkCommandBuffer, VK_NULL_HANDLE, 0 );
        // One indirect command per distinct mesh; consecutive equal meshes (the
        // queue keeps them adjacent) share a command with instanceCount = run.
        mIndirectCommands.clear();
        uint32_t instance_base = 0;
        size_t i = 0;
        while ( i < aMeshes.size() )
        {
            const Mesh* mesh = aMeshes[i];
            uint32_t run = 1;
            while ( i + run < aMeshes.size() && aMeshes[i + run] == mesh )
            {
                ++run;
            }
            const VulkanMesh* vulkan_mesh = mVulkanRenderer.GetVulkanMesh ( *mesh );
            VkDrawIndexedIndirectCommand command{};
            command.indexCount = mesh->GetIndexCount();
            command.instanceCount = run;
            command.firstIndex = vulkan_mesh->GetFirstIndex();
            command.vertexOffset = static_cast<int32_t> ( vulkan_mesh->GetBaseVertex() );
            command.firstInstance = instance_base;
            mIndirectCommands.push_back ( command );
            instance_base += run;
            i += run;
        }
        const size_t commands_size = mIndirectCommands.size() * sizeof ( VkDrawIndexedIndirectCommand );
        BufferAccessor indirect = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( commands_size );
        indirect.WriteMemory ( 0, commands_size, mIndirectCommands.data() );
        const VulkanStorageMemoryPoolBuffer* indirect_pool =
            reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( indirect.GetMemoryPoolBuffer() );
        VkBuffer indirect_buffer = reinterpret_cast<const VulkanBuffer&> ( indirect_pool->GetBuffer() ).GetBuffer();
        vkCmdDrawIndexedIndirect ( mVkCommandBuffer, indirect_buffer, indirect.GetOffset(),
                                   static_cast<uint32_t> ( mIndirectCommands.size() ), sizeof ( VkDrawIndexedIndirectCommand ) );
    }

    static_assert ( sizeof ( GpuCullInstance ) == 112, "GpuCullInstance must match the std430 cull.comp layout" );

    void VulkanWindow::BindStoragePoolDescriptor ( const VulkanPipeline* aPipeline, uint32_t aBindingLocation, const BufferAccessor& aBuffer ) const
    {
        uint32_t set_index = aPipeline->GetDescriptorSetIndex ( aBindingLocation );
        if ( set_index == std::numeric_limits<uint32_t>::max() )
        {
            return;
        }
        const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
            reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( aBuffer.GetMemoryPoolBuffer() );
        size_t offset = aBuffer.GetOffset();
        uint32_t dynamic_offset = 0;
        vkCmdBindDescriptorSets ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  aPipeline->GetPipelineLayout(), set_index, 1,
                                  &memory_pool_buffer->GetDescriptorSet ( offset ), 1, &dynamic_offset );
    }

    void VulkanWindow::CullShadingBatch ( const Pipeline& aShadingPipeline, const Mesh& aRepresentativeMesh, std::span<const GpuCullInstance> aInstances )
    {
        if ( aInstances.empty() )
        {
            return;
        }
        if ( !mCullLoaded )
        {
            mCullPipeline.LoadBuiltin ( BuiltinProgram::VISIBILITY_CULL );
            mCullLoaded = true;
        }
        const uint32_t count = static_cast<uint32_t> ( aInstances.size() );
        // The dispatch launches one thread per candidate, rounded UP to the
        // compute workgroup size (64). Those tail threads (count..padded-1) still
        // execute, and cull.comp cannot reliably reject them: its `index >=
        // cull_instances.length()` guard is broken on this suballocated dynamic
        // SSBO because GLSL .length() (OpArrayLength) returns the whole 8 MB pool
        // length on amdvlk, not the bound per-allocation range. So size every
        // cull buffer to the padded thread count and zero the input tail: a
        // zeroed candidate has indexCount 0, so any tail thread that survives the
        // frustum test only emits an inert (no-op) indirect draw, and every read
        // and compacted write stays in bounds. (Confirmed the OOB with GPU-AV:
        // VUID-vkCmdDispatch-storageBuffers-06936 on set=1 / cull_instances.)
        const uint32_t padded = ( ( count + 63u ) / 64u ) * 64u;
        // Candidate instances (input) plus the four compacted outputs. The output
        // model / material arrays are the shading pass's InstanceMatrices /
        // InstanceMaterials, indexed by gl_InstanceIndex = a command's firstInstance.
        BufferAccessor cull_instances = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( padded * sizeof ( GpuCullInstance ) );
        cull_instances.WriteMemory ( 0, count * sizeof ( GpuCullInstance ), aInstances.data() );
        if ( padded > count )
        {
            // All-zero bytes: a zeroed GpuCullInstance has indexCount 0 (inert).
            static const std::array<uint8_t, 64 * sizeof ( GpuCullInstance ) > zero_pad{};
            cull_instances.WriteMemory ( count * sizeof ( GpuCullInstance ),
                                         ( padded - count ) * sizeof ( GpuCullInstance ), zero_pad.data() );
        }
        BufferAccessor commands = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( padded * sizeof ( VkDrawIndexedIndirectCommand ) );
        if ( !mVulkanRenderer.HasDrawIndirectCount() )
        {
            // Without drawIndirectCount the whole padded command list is drawn,
            // so every slot the compaction leaves untouched (culled instances,
            // plus the tail) must read back as an inert command rather than
            // stale pool memory. A zeroed VkDrawIndexedIndirectCommand has
            // indexCount / instanceCount 0, which draws nothing.
            commands.WriteMemory ( 0, padded * sizeof ( VkDrawIndexedIndirectCommand ) );
        }
        BufferAccessor draw_count = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( sizeof ( uint32_t ) );
        BufferAccessor models = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( static_cast<size_t> ( padded ) * sizeof ( float ) * 16 );
        BufferAccessor materials = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( padded * sizeof ( uint32_t ) );
        const uint32_t zero = 0;
        draw_count.WriteMemory ( 0, sizeof ( uint32_t ), &zero );
        const StorageBufferBinding bindings[]
        {
            { Mesh::BindingLocations::CULL_INSTANCES, &cull_instances },
            { Mesh::BindingLocations::DRAW_COMMANDS, &commands },
            { Mesh::BindingLocations::DRAW_COUNT, &draw_count },
            { Mesh::BindingLocations::INSTANCE_MATRICES, &models },
            { Mesh::BindingLocations::INSTANCE_MATERIALS, &materials },
        };
        Dispatch ( mCullPipeline, ( count + 63u ) / 64u, 1, 1, bindings, 0 );
        mCulledShadingBatches.push_back ( CulledShadingBatch
        {
            mVulkanRenderer.GetVulkanPipeline ( aShadingPipeline, aRepresentativeMesh ),
                           &aRepresentativeMesh, commands, draw_count, models, materials, padded
        } );
    }

    void VulkanWindow::BarrierComputeToIndirect() const
    {
        // The cull compute wrote the draw-command list + count (read by the
        // indirect-draw stage) and the compacted model / material arrays (read by
        // the vertex stage). Make all of it visible before the shading pass.
        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                               0, 1, &barrier, 0, nullptr, 0, nullptr );
    }

    void VulkanWindow::DrawCulledShadingBatches()
    {
        for ( const CulledShadingBatch& batch : mCulledShadingBatches )
        {
            vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, batch.mPipeline->GetVkPipeline() );
            vkCmdSetPrimitiveTopology ( mVkCommandBuffer, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST );
            BindShadingPassSets ( batch.mPipeline );
            // The cull compaction wrote these as the shading InstanceMatrices /
            // InstanceMaterials arrays, indexed by gl_InstanceIndex.
            BindStoragePoolDescriptor ( batch.mPipeline, Mesh::BindingLocations::INSTANCE_MATRICES, batch.mModels );
            BindStoragePoolDescriptor ( batch.mPipeline, Mesh::BindingLocations::INSTANCE_MATERIALS, batch.mMaterials );
            if ( const VkPushConstantRange& material_buffer = batch.mPipeline->GetPushConstantMaterialBuffer(); material_buffer.size != 0 )
            {
                VkDeviceAddress material_buffer_address = mVulkanRenderer.GetMaterialStorageBufferDeviceAddress();
                vkCmdPushConstants ( mVkCommandBuffer, batch.mPipeline->GetPipelineLayout(),
                                     material_buffer.stageFlags, material_buffer.offset, material_buffer.size,
                                     &material_buffer_address );
            }
            // All meshes in the batch are pooled and share the stride, so binding
            // one binds the shared vertex + index pool buffers for all.
            mVulkanRenderer.GetVulkanMesh ( *batch.mRepresentativeMesh )->Bind ( mVkCommandBuffer, VK_NULL_HANDLE, 0 );
            const VulkanStorageMemoryPoolBuffer* commands_pool =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( batch.mCommands.GetMemoryPoolBuffer() );
            VkBuffer commands_buffer = reinterpret_cast<const VulkanBuffer&> ( commands_pool->GetBuffer() ).GetBuffer();
            if ( mVulkanRenderer.HasDrawIndirectCount() )
            {
                const VulkanStorageMemoryPoolBuffer* count_pool =
                    reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( batch.mCount.GetMemoryPoolBuffer() );
                VkBuffer count_buffer = reinterpret_cast<const VulkanBuffer&> ( count_pool->GetBuffer() ).GetBuffer();
                vkCmdDrawIndexedIndirectCount ( mVkCommandBuffer, commands_buffer, batch.mCommands.GetOffset(),
                                                count_buffer, batch.mCount.GetOffset(), batch.mMaxDraws,
                                                sizeof ( VkDrawIndexedIndirectCommand ) );
            }
            else
            {
                // No GPU-sourced draw count (MoltenVK): walk the whole padded
                // command list. The slots the compaction did not fill were
                // zeroed in CullShadingBatch, so the surplus commands are inert.
                vkCmdDrawIndexedIndirect ( mVkCommandBuffer, commands_buffer, batch.mCommands.GetOffset(),
                                           batch.mMaxDraws, sizeof ( VkDrawIndexedIndirectCommand ) );
            }
        }
        mCulledShadingBatches.clear();
    }

    void VulkanWindow::RenderCommon ( std::span<const Matrix4x4> aModelMatrices,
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
        if ( aModelMatrices.empty() )
        {
            return;
        }
        // Resolve the optional pre-skinned vertex buffer produced by the compute
        // skinning pre-pass. When present it is bound as the vertex input in
        // place of the mesh's rest-pose vertices (the index buffer still comes
        // from the mesh), using its compact 56-byte stride (weight data dropped)
        // instead of the mesh's own 64-byte stride. Batched instancing is never
        // skinned, so those callers pass a null accessor.
        VkBuffer skinned_vertex_buffer = VK_NULL_HANDLE;
        VkDeviceSize skinned_vertex_offset = 0;
        VkDeviceSize skinned_vertex_stride = 0;
        if ( aSkinnedVertices != nullptr && aSkinnedVertices->GetMemoryPoolBuffer() != nullptr )
        {
            const VulkanStorageMemoryPoolBuffer* storage_pool_buffer =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( aSkinnedVertices->GetMemoryPoolBuffer() );
            skinned_vertex_buffer =
                reinterpret_cast<const VulkanBuffer&> ( storage_pool_buffer->GetBuffer() ).GetBuffer();
            skinned_vertex_offset = aSkinnedVertices->GetOffset();
            skinned_vertex_stride = Mesh::kSkinnedVertexStride;
        }
        // Select the pipeline for this pass. The shadow and depth-pre passes
        // substitute renderer-owned pipelines (shadow-depth / cluster-mark) that
        // transform geometry by the light view-projection or record cluster
        // occupancy and ignore the item's own pipeline/material; the shading
        // pass uses the item's pipeline. Point shadow passes are drawn against
        // the multiview render pass the pipeline must be created against.
        const VulkanPipeline* pipeline = nullptr;
        switch ( aRenderPass )
        {
        case RenderPass::ShadowPass:
            pipeline = mVulkanRenderer.GetVulkanPipeline ( mInPointShadowPass ? mPointShadowDepthPipeline : mShadowDepthPipeline,
                       aMesh,
                       mInPointShadowPass ? mVkPointShadowRenderPass : mVkShadowRenderPass );
            break;
        case RenderPass::DepthPrePass:
            pipeline = mVulkanRenderer.GetVulkanPipeline ( mClusterMarkPipeline, aMesh );
            break;
        default:
            pipeline = mVulkanRenderer.GetVulkanPipeline ( aPipeline, aMesh );
            break;
        }
        vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->GetVkPipeline() );
        vkCmdSetPrimitiveTopology ( mVkCommandBuffer, TopologyMap[aTopology] );
        // Bind the engine-owned descriptor sets this pass needs. Shared with the
        // sibling draw path so the set list has a single definition.
        switch ( aRenderPass )
        {
        case RenderPass::ShadowPass:
            BindShadowPassSets ( pipeline );
            break;
        case RenderPass::DepthPrePass:
            BindDepthPrePassSets ( pipeline );
            break;
        default:
            BindShadingPassSets ( pipeline );
            break;
        }
        // Object transform: a single matrix can take the pipeline's push-constant
        // fast path; otherwise (multiple instances, or a pipeline without a model
        // push constant) every instance is driven from the per-object matrix
        // buffer (InstanceMatrices), indexed by gl_InstanceIndex.
        if ( const VkPushConstantRange& push_constant_model_matrix = pipeline->GetPushConstantModelMatrix() ; push_constant_model_matrix.size != 0 && aModelMatrices.size() == 1 )
        {
            vkCmdPushConstants ( mVkCommandBuffer,
                                 pipeline->GetPipelineLayout(),
                                 push_constant_model_matrix.stageFlags,
                                 push_constant_model_matrix.offset, push_constant_model_matrix.size,
                                 aModelMatrices[0].GetMatrix4x4() );
        }
        else
        {
            BindObjectMatrices ( pipeline, aModelMatrices );
        }
        // Material state applies only to the shading pass; the substituted
        // shadow/depth pipelines ignore it.
        if ( aRenderPass != RenderPass::ShadowPass && aRenderPass != RenderPass::DepthPrePass && aMaterial != nullptr )
        {
            const VulkanMaterial* vulkan_material = mVulkanRenderer.GetVulkanMaterial ( *aMaterial );
            vulkan_material->Bind ( mVkCommandBuffer, *pipeline );
            // Per-instance bindless material index (replaces the removed
            // material-index push constant): one entry per instance so the
            // shading vertex shader can forward it by gl_InstanceIndex, matching
            // the object-matrix buffer's instance count.
            mInstanceMaterialIndices.assign ( aModelMatrices.size(), vulkan_material->GetBindlessMaterialIndex() );
            BindInstanceMaterials ( pipeline, mInstanceMaterialIndices );
        }
        const VulkanMesh* vulkan_mesh = mVulkanRenderer.GetVulkanMesh ( aMesh );
        vulkan_mesh->Bind ( mVkCommandBuffer, skinned_vertex_buffer, skinned_vertex_offset, skinned_vertex_stride );
        // The draw is issued indirectly: its command is written into the per-frame
        // storage pool (which now carries INDIRECT usage) and submitted with
        // vkCmdDraw*Indirect. Behaviour-neutral -- one command per draw -- but it
        // establishes the indirect submission path that GPU-driven culling (which
        // writes these commands on the GPU) builds on. Pooled static meshes offset
        // the fetch by their base vertex / first index; skinned and private meshes
        // report zero.
        if ( aMesh.GetIndexCount() )
        {
            VkDrawIndexedIndirectCommand command{};
            command.indexCount = ( aVertexCount != 0xffffffff ) ? aVertexCount : aMesh.GetIndexCount();
            command.instanceCount = aInstanceCount;
            command.firstIndex = vulkan_mesh->GetFirstIndex() + aVertexStart;
            command.vertexOffset = static_cast<int32_t> ( vulkan_mesh->GetBaseVertex() );
            command.firstInstance = aFirstInstance;
            BufferAccessor indirect = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( sizeof ( command ) );
            indirect.WriteMemory ( 0, sizeof ( command ), &command );
            const VulkanStorageMemoryPoolBuffer* indirect_pool =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( indirect.GetMemoryPoolBuffer() );
            VkBuffer indirect_buffer = reinterpret_cast<const VulkanBuffer&> ( indirect_pool->GetBuffer() ).GetBuffer();
            vkCmdDrawIndexedIndirect ( mVkCommandBuffer, indirect_buffer, indirect.GetOffset(), 1, sizeof ( command ) );
        }
        else
        {
            VkDrawIndirectCommand command{};
            command.vertexCount = ( aVertexCount != 0xffffffff ) ? aVertexCount : aMesh.GetVertexCount();
            command.instanceCount = aInstanceCount;
            command.firstVertex = vulkan_mesh->GetBaseVertex() + aVertexStart;
            command.firstInstance = aFirstInstance;
            BufferAccessor indirect = mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( sizeof ( command ) );
            indirect.WriteMemory ( 0, sizeof ( command ), &command );
            const VulkanStorageMemoryPoolBuffer* indirect_pool =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( indirect.GetMemoryPoolBuffer() );
            VkBuffer indirect_buffer = reinterpret_cast<const VulkanBuffer&> ( indirect_pool->GetBuffer() ).GetBuffer();
            vkCmdDrawIndirect ( mVkCommandBuffer, indirect_buffer, indirect.GetOffset(), 1, sizeof ( command ) );
        }
    }

    void VulkanWindow::RenderInstanced ( std::span<const Matrix4x4> aModelMatrices,
                                         const Mesh& aMesh,
                                         const Pipeline& aPipeline,
                                         const Material* aMaterial,
                                         Topology aTopology,
                                         uint32_t aVertexStart,
                                         uint32_t aVertexCount,
                                         RenderPass aRenderPass ) const
    {
        // One draw per matrix in the span: instance count is the span size and
        // each instance reads its own transform from InstanceMatrices. Batches
        // are never skinned, so no pre-skinned vertex buffer is forwarded.
        RenderCommon ( aModelMatrices, aMesh, aPipeline, aMaterial, aTopology,
                       aVertexStart, aVertexCount,
                       static_cast<uint32_t> ( aModelMatrices.size() ), 0, nullptr, aRenderPass );
    }

    void VulkanWindow::Dispatch ( const Pipeline& aPipeline,
                                  uint32_t aGroupCountX,
                                  uint32_t aGroupCountY,
                                  uint32_t aGroupCountZ,
                                  std::span<const StorageBufferBinding> aStorageBuffers,
                                  uint32_t aComputeStageIndex ) const
    {
        const VulkanPipeline* pipeline = mVulkanRenderer.GetVulkanPipeline ( aPipeline );
        vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->GetVkComputePipeline ( aComputeStageIndex ) );

        if ( uint32_t matrix_set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::MATRICES ); matrix_set_index != std::numeric_limits<uint32_t>::max() )
        {
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      matrix_set_index,
                                      1,
                                      &mMatricesDescriptorSet, 0, nullptr );
        }

        if ( uint32_t lights_set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::LIGHTS ); lights_set_index != std::numeric_limits<uint32_t>::max() )
        {
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      lights_set_index,
                                      1,
                                      &mLightsDescriptorSet, 0, nullptr );
        }

        if ( uint32_t cluster_params_set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::CLUSTER_PARAMS ); cluster_params_set_index != std::numeric_limits<uint32_t>::max() )
        {
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      cluster_params_set_index,
                                      1,
                                      &mClusterParamsDescriptorSet, 0, nullptr );
        }

        if ( uint32_t hiz_set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::HI_Z ); hiz_set_index != std::numeric_limits<uint32_t>::max() )
        {
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      hiz_set_index,
                                      1,
                                      &mHiZCullSets[mFrameIndex], 0, nullptr );
        }

        for ( const StorageBufferBinding& storage_buffer : aStorageBuffers )
        {
            if ( storage_buffer.mBuffer == nullptr )
            {
                continue;
            }
            uint32_t storage_set_index = pipeline->GetDescriptorSetIndex ( storage_buffer.mBinding );
            if ( storage_set_index == std::numeric_limits<uint32_t>::max() )
            {
                continue;
            }
            const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( storage_buffer.mBuffer->GetMemoryPoolBuffer() );
            size_t offset = storage_buffer.mBuffer->GetOffset();
            // The allocation's descriptor already covers exactly [offset, offset+size];
            // bind it with a zero dynamic offset.
            uint32_t dynamic_offset = 0;
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      storage_set_index,
                                      1,
                                      &memory_pool_buffer->GetDescriptorSet ( offset ), 1, &dynamic_offset );
        }

        vkCmdDispatch ( mVkCommandBuffer, aGroupCountX, aGroupCountY, aGroupCountZ );
    }

    void VulkanWindow::Skin ( const Pipeline& aSkinningPipeline,
                              const Mesh& aMesh,
                              const BufferAccessor& aSkinningMatrices,
                              const BufferAccessor& aSkinnedVertices ) const
    {
        if ( aMesh.GetVertexCount() == 0 )
        {
            return;
        }
        const VulkanPipeline* pipeline = mVulkanRenderer.GetVulkanPipeline ( aSkinningPipeline );
        if ( pipeline == nullptr )
        {
            return;
        }
        vkCmdBindPipeline ( mVkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->GetVkComputePipeline ( 0 ) );

        // SkinningMatrices: per-joint pose*inverse-bind matrices (storage pool allocation).
        if ( uint32_t set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::SKINNING_MATRICES ); set_index != std::numeric_limits<uint32_t>::max() )
        {
            const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( aSkinningMatrices.GetMemoryPoolBuffer() );
            uint32_t dynamic_offset = 0;
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      set_index,
                                      1,
                                      &memory_pool_buffer->GetDescriptorSet ( aSkinningMatrices.GetOffset() ), 1, &dynamic_offset );
        }

        // SourceVertices: the mesh's own rest-pose vertex buffer, exposed as an SSBO.
        if ( uint32_t set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::SOURCE_VERTICES ); set_index != std::numeric_limits<uint32_t>::max() )
        {
            const VulkanMesh* vulkan_mesh = mVulkanRenderer.GetVulkanMesh ( aMesh );
            if ( vulkan_mesh != nullptr )
            {
                VkDescriptorSet source_set = vulkan_mesh->GetSourceVerticesDescriptorSet();
                if ( source_set != VK_NULL_HANDLE )
                {
                    uint32_t dynamic_offset = 0;
                    vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                              VK_PIPELINE_BIND_POINT_COMPUTE,
                                              pipeline->GetPipelineLayout(),
                                              set_index,
                                              1,
                                              &source_set, 1, &dynamic_offset );
                }
            }
        }

        // SkinnedVertices: output buffer receiving the skinned vertices (storage pool allocation).
        if ( uint32_t set_index = pipeline->GetDescriptorSetIndex ( Mesh::BindingLocations::SKINNED_VERTICES ); set_index != std::numeric_limits<uint32_t>::max() )
        {
            const VulkanStorageMemoryPoolBuffer* memory_pool_buffer =
                reinterpret_cast<const VulkanStorageMemoryPoolBuffer*> ( aSkinnedVertices.GetMemoryPoolBuffer() );
            uint32_t dynamic_offset = 0;
            vkCmdBindDescriptorSets ( mVkCommandBuffer,
                                      VK_PIPELINE_BIND_POINT_COMPUTE,
                                      pipeline->GetPipelineLayout(),
                                      set_index,
                                      1,
                                      &memory_pool_buffer->GetDescriptorSet ( aSkinnedVertices.GetOffset() ), 1, &dynamic_offset );
        }

        uint32_t group_count = ( aMesh.GetVertexCount() + 63u ) / 64u;
        vkCmdDispatch ( mVkCommandBuffer, group_count, 1, 1 );

        // The skinned vertices are consumed by the subsequent draw as a vertex
        // attribute buffer (vertex-input stage), not via a shader read, so the
        // generic shader-read Barrier() does not cover this hazard. Without this
        // barrier the draw can race the compute write and fetch stale/partial
        // data, manifesting as exploded vertices.
        VkMemoryBarrier vertex_barrier{};
        vertex_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        vertex_barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        vertex_barrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                               0,
                               1, &vertex_barrier,
                               0, nullptr,
                               0, nullptr );
    }

    void VulkanWindow::RequestCapture()
    {
        mCaptureRequested = true;
    }

    void VulkanWindow::RecordCaptureCopy()
    {
        mCaptureRequested = false;
        if ( !mSwapchainReadable || mActiveImageIndex >= mVkSwapchainImages.size() )
        {
            return;
        }
        const uint32_t width = mVkSurfaceCapabilitiesKHR.currentExtent.width;
        const uint32_t height = mVkSurfaceCapabilitiesKHR.currentExtent.height;
        if ( width == 0 || height == 0 )
        {
            return;
        }
        const VkDeviceSize buffer_size = static_cast<VkDeviceSize> ( width ) * height * 4;
        if ( mCaptureBuffer.empty() || mCaptureWidth != width || mCaptureHeight != height )
        {
            // Only reallocated when the surface changes size, which always
            // follows a swapchain recreation and its device drain.
            mCaptureBuffer.clear();
            mCaptureBuffer.emplace_back ( mVulkanRenderer, buffer_size,
                                          VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
        }
        mCaptureWidth = width;
        mCaptureHeight = height;

        // The render pass left the image in PRESENT_SRC. It is still acquired
        // here, which is the only window in which it may legally be read; after
        // vkQueuePresentKHR the image is released and touching it is invalid.
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = mVkSwapchainImages[mActiveImageIndex];
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = 1;
        barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &barrier );

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = { width, height, 1 };
        vkCmdCopyImageToBuffer ( mVkCommandBuffer, mVkSwapchainImages[mActiveImageIndex],
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 mCaptureBuffer.front().GetBuffer(), 1, &region );

        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = 0;
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &barrier );
    }

    bool VulkanWindow::ReadPixels ( Texture& aTexture ) const
    {
        if ( mCaptureBuffer.empty() || mCaptureWidth == 0 || mCaptureHeight == 0 )
        {
            return false;
        }
        const VkDeviceSize buffer_size = static_cast<VkDeviceSize> ( mCaptureWidth ) * mCaptureHeight * 4;
        const uint8_t* mapped = static_cast<const uint8_t*> ( mCaptureBuffer.front().Map ( 0, buffer_size ) );
        if ( mapped == nullptr )
        {
            return false;
        }
        std::vector<uint8_t> pixels ( static_cast<size_t> ( buffer_size ) );
        std::memcpy ( pixels.data(), mapped, pixels.size() );
        mCaptureBuffer.front().Unmap();

        // Swapchains are commonly BGRA; the API contract is RGBA so callers do
        // not have to branch on the surface format. Rows already arrive top-down.
        if ( mVkSurfaceFormatKHR.format == VK_FORMAT_B8G8R8A8_UNORM ||
             mVkSurfaceFormatKHR.format == VK_FORMAT_B8G8R8A8_SRGB )
        {
            for ( size_t i = 0; i < pixels.size(); i += 4 )
            {
                std::swap ( pixels[i], pixels[i + 2] );
            }
        }
        aTexture.Resize ( mCaptureWidth, mCaptureHeight, pixels.data(),
                          Texture::Format::RGBA, Texture::Type::UNSIGNED_BYTE );
        return true;
    }

    void VulkanWindow::Barrier() const
    {
        VkMemoryBarrier memory_barrier{};
        memory_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        memory_barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        memory_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        // Source covers both compute (clustering stages) and the graphics
        // stages of the depth pre-pass mark, whose fragment shader writes the
        // per-cluster active flags read by the following light-cull dispatch.
        vkCmdPipelineBarrier ( mVkCommandBuffer,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               0,
                               1, &memory_barrier,
                               0, nullptr,
                               0, nullptr );
    }

    void VulkanWindow::FinalizeSurface()
    {
        if ( mVkSurfaceKHR != VK_NULL_HANDLE )
        {
            vkDestroySurfaceKHR ( mVulkanRenderer.GetInstance(), mVkSurfaceKHR, nullptr );
            mVkSurfaceKHR = VK_NULL_HANDLE;
        }
    }

    void VulkanWindow::FinalizeSwapchain()
    {
        if ( mVkSwapchainKHR != VK_NULL_HANDLE )
        {
            vkDestroySwapchainKHR ( mVulkanRenderer.GetDevice(), mVkSwapchainKHR, nullptr );
            mVkSwapchainKHR = VK_NULL_HANDLE;
        }
        for ( VkSemaphore& acquire_semaphore : mVkAcquireSemaphores )
        {
            if ( acquire_semaphore != VK_NULL_HANDLE )
            {
                vkDestroySemaphore ( mVulkanRenderer.GetDevice(), acquire_semaphore, nullptr );
                acquire_semaphore = VK_NULL_HANDLE;
            }
        }
        for ( auto& i : mVkSubmitSemaphores )
        {
            if ( i != VK_NULL_HANDLE )
            {
                vkDestroySemaphore ( mVulkanRenderer.GetDevice(), i, nullptr );
                std::cout << LogLevel::Debug << "Destroyed Submit Semaphore " << std::hex << i << std::endl;
            }
        }
        mVkSubmitSemaphores.clear();
        for ( VkFence& fence : mVkFences )
        {
            if ( fence != VK_NULL_HANDLE )
            {
                vkDestroyFence ( mVulkanRenderer.GetDevice(), fence, nullptr );
                fence = VK_NULL_HANDLE;
            }
        }
        // Guard slots only reference the frame fences destroyed above; clear.
        mImagesInFlight.clear();
    }

    void VulkanWindow::FinalizeImageViews()
    {
        for ( auto& i : mVkSwapchainImageViews )
        {
            if ( i != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( mVulkanRenderer.GetDevice(), i, nullptr );
                i = VK_NULL_HANDLE;
            }
        }
    }

    void VulkanWindow::FinalizeDepthStencil()
    {
        if ( mVkDepthSampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( mVulkanRenderer.GetDevice(), mVkDepthSampler, nullptr );
            mVkDepthSampler = VK_NULL_HANDLE;
        }
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            if ( mVkDepthSampleImageView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( mVulkanRenderer.GetDevice(), mVkDepthSampleImageView[frame], nullptr );
                mVkDepthSampleImageView[frame] = VK_NULL_HANDLE;
            }
            if ( mVkDepthStencilImageView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( mVulkanRenderer.GetDevice(), mVkDepthStencilImageView[frame], nullptr );
                mVkDepthStencilImageView[frame] = VK_NULL_HANDLE;
            }
            if ( mVkDepthStencilImage[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImage ( mVulkanRenderer.GetDevice(), mVkDepthStencilImage[frame], nullptr );
                mVkDepthStencilImage[frame] = VK_NULL_HANDLE;
            }
            if ( mVkDepthStencilImageMemory[frame] != VK_NULL_HANDLE )
            {
                vkFreeMemory ( mVulkanRenderer.GetDevice(), mVkDepthStencilImageMemory[frame], nullptr );
                mVkDepthStencilImageMemory[frame] = VK_NULL_HANDLE;
            }
        }
    }

    void VulkanWindow::FinalizeHiZ()
    {
        if ( mVkHiZSampler != VK_NULL_HANDLE )
        {
            vkDestroySampler ( mVulkanRenderer.GetDevice(), mVkHiZSampler, nullptr );
            mVkHiZSampler = VK_NULL_HANDLE;
        }
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            for ( VkImageView& view : mVkHiZMipStorageViews[frame] )
            {
                if ( view != VK_NULL_HANDLE )
                {
                    vkDestroyImageView ( mVulkanRenderer.GetDevice(), view, nullptr );
                    view = VK_NULL_HANDLE;
                }
            }
            mVkHiZMipStorageViews[frame].clear();
            for ( VkImageView& view : mVkHiZMipSampleViews[frame] )
            {
                if ( view != VK_NULL_HANDLE )
                {
                    vkDestroyImageView ( mVulkanRenderer.GetDevice(), view, nullptr );
                    view = VK_NULL_HANDLE;
                }
            }
            mVkHiZMipSampleViews[frame].clear();
            if ( mVkHiZSampleView[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( mVulkanRenderer.GetDevice(), mVkHiZSampleView[frame], nullptr );
                mVkHiZSampleView[frame] = VK_NULL_HANDLE;
            }
            if ( mVkHiZImage[frame] != VK_NULL_HANDLE )
            {
                vkDestroyImage ( mVulkanRenderer.GetDevice(), mVkHiZImage[frame], nullptr );
                mVkHiZImage[frame] = VK_NULL_HANDLE;
            }
            if ( mVkHiZImageMemory[frame] != VK_NULL_HANDLE )
            {
                vkFreeMemory ( mVulkanRenderer.GetDevice(), mVkHiZImageMemory[frame], nullptr );
                mVkHiZImageMemory[frame] = VK_NULL_HANDLE;
            }
        }
        mHiZMipCount = 0;
        mHiZBaseExtent = { 0, 0 };
        if ( mHiZDescriptorPool != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorPool ( mVulkanRenderer.GetDevice(), mHiZDescriptorPool, nullptr );
            mHiZDescriptorPool = VK_NULL_HANDLE;
        }
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            mHiZSourceSets[frame].clear();
            mHiZDestSets[frame].clear();
            mHiZCullSets[frame] = VK_NULL_HANDLE;
        }
    }

    void VulkanWindow::FinalizeFrameBuffers()
    {
        const VkDevice device = mVulkanRenderer.GetDevice();
        for ( auto& i : mVkFramebuffers )
        {
            if ( i != VK_NULL_HANDLE )
            {
                vkDestroyFramebuffer ( device, i, nullptr );
                i = VK_NULL_HANDLE;
            }
        }
        if ( mTonemapDescriptorPool != VK_NULL_HANDLE )
        {
            vkDestroyDescriptorPool ( device, mTonemapDescriptorPool, nullptr );
            mTonemapDescriptorPool = VK_NULL_HANDLE;
            mTonemapDescriptorSet.fill ( VK_NULL_HANDLE );
        }
        // Per-frame-in-flight HDR colour, deferred-specular G-buffer and the
        // scene framebuffer that references them.
        auto destroy_target = [&] ( VkImageView & aView, VkImage & aImage, VkDeviceMemory & aMemory )
        {
            if ( aView != VK_NULL_HANDLE )
            {
                vkDestroyImageView ( device, aView, nullptr );
                aView = VK_NULL_HANDLE;
            }
            if ( aImage != VK_NULL_HANDLE )
            {
                vkDestroyImage ( device, aImage, nullptr );
                aImage = VK_NULL_HANDLE;
            }
            if ( aMemory != VK_NULL_HANDLE )
            {
                vkFreeMemory ( device, aMemory, nullptr );
                aMemory = VK_NULL_HANDLE;
            }
        };
        for ( uint32_t frame = 0; frame < kFramesInFlight; ++frame )
        {
            if ( mVkHdrFramebuffer[frame] != VK_NULL_HANDLE )
            {
                vkDestroyFramebuffer ( device, mVkHdrFramebuffer[frame], nullptr );
                mVkHdrFramebuffer[frame] = VK_NULL_HANDLE;
            }
            destroy_target ( mVkHdrColorImageView[frame], mVkHdrColorImage[frame], mVkHdrColorImageMemory[frame] );
            destroy_target ( mVkGNormalRoughImageView[frame], mVkGNormalRoughImage[frame], mVkGNormalRoughImageMemory[frame] );
            destroy_target ( mVkGSpecWeightImageView[frame], mVkGSpecWeightImage[frame], mVkGSpecWeightImageMemory[frame] );
        }
    }

    BufferAccessor VulkanWindow::AllocateSingleFrameUniformMemory ( size_t aSize )
    {
        return mMemoryPoolBuffers[mFrameIndex].Allocate ( aSize );
    }

    BufferAccessor VulkanWindow::AllocateSingleFrameStorageMemory ( size_t aSize )
    {
        return mStorageMemoryPoolBuffers[mFrameIndex].Allocate ( aSize );
    }

    VkRenderPass VulkanWindow::GetRenderPass() const
    {
        return mVkRenderPass;
    }

    VkCommandBuffer VulkanWindow::GetCommandBuffer() const
    {
        return mVkCommandBuffer;
    }
}
