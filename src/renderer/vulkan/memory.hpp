#ifndef MIMIKIT_RENDERER_VULKAN_MEMORY_HPP_
#define MIMIKIT_RENDERER_VULKAN_MEMORY_HPP_

#include <cstddef>
#include <expected>
#include <span>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"

namespace mimikit {

// A buffer in host-visible memory. Like `UniqueHandle`, it destroys at once.
class GpuBuffer {
 public:
  // `host_access` is one of VMA's HOST_ACCESS flags.
  static std::expected<GpuBuffer, Error> Create(VmaAllocator allocator, VkDeviceSize size,
                                                VkBufferUsageFlags usage,
                                                VmaAllocationCreateFlags host_access);
  GpuBuffer() = default;
  GpuBuffer(const GpuBuffer&) = delete;
  GpuBuffer& operator=(const GpuBuffer&) = delete;
  GpuBuffer(GpuBuffer&& other) noexcept;
  GpuBuffer& operator=(GpuBuffer&& other) noexcept;
  ~GpuBuffer();

  VkBuffer handle() const { return buffer_; }
  VkDeviceSize size() const { return size_; }

  // Copies to and from the start of the buffer, making the memory coherent.
  std::expected<void, Error> Write(std::span<const std::byte> bytes);
  std::expected<void, Error> Read(std::span<std::byte> bytes) const;

 private:
  VmaAllocator allocator_ = VK_NULL_HANDLE;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VmaAllocation allocation_ = VK_NULL_HANDLE;
  VkDeviceSize size_ = 0;
};

// Writes `bytes` to the start of `buffer`, first replacing it with a larger one for `usage` if they
// do not fit. The GPU must be done with the buffer.
std::expected<void, Error> WriteGrowing(GpuBuffer& buffer, VmaAllocator allocator,
                                        std::span<const std::byte> bytes, VkBufferUsageFlags usage);

// A 2D image in device memory. Like `UniqueHandle`, it destroys at once.
class GpuImage {
 public:
  static std::expected<GpuImage, Error> Create(VmaAllocator allocator, VkFormat format,
                                               VkExtent2D extent, VkImageUsageFlags usage);
  GpuImage() = default;
  GpuImage(const GpuImage&) = delete;
  GpuImage& operator=(const GpuImage&) = delete;
  GpuImage(GpuImage&& other) noexcept;
  GpuImage& operator=(GpuImage&& other) noexcept;
  ~GpuImage();

  VkImage handle() const { return image_; }

 private:
  VmaAllocator allocator_ = VK_NULL_HANDLE;
  VkImage image_ = VK_NULL_HANDLE;
  VmaAllocation allocation_ = VK_NULL_HANDLE;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_MEMORY_HPP_
