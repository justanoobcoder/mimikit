#include "renderer/vulkan/memory.hpp"

#include <algorithm>
#include <utility>

#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

// Room for the instances of a small window; a buffer at least doubles when it is too small.
constexpr VkDeviceSize kSmallestBuffer = 4096;

}  // namespace

std::expected<GpuBuffer, Error> GpuBuffer::Create(VmaAllocator allocator, VkDeviceSize size,
                                                  VkBufferUsageFlags usage,
                                                  VmaAllocationCreateFlags host_access) {
  const VkBufferCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
    .size = size,
    .usage = usage,
  };
  const VmaAllocationCreateInfo allocation_info{
    .flags = host_access | VMA_ALLOCATION_CREATE_MAPPED_BIT,
    .usage = VMA_MEMORY_USAGE_AUTO,
  };
  GpuBuffer buffer;
  buffer.allocator_ = allocator;
  buffer.size_ = size;
  if (const VkResult result = vmaCreateBuffer(allocator, &info, &allocation_info, &buffer.buffer_,
                                              &buffer.allocation_, nullptr);
      result != VK_SUCCESS) {
    return Fail("vmaCreateBuffer", result);
  }
  return buffer;
}

GpuBuffer::GpuBuffer(GpuBuffer&& other) noexcept
    : allocator_(other.allocator_),
      buffer_(std::exchange(other.buffer_, VK_NULL_HANDLE)),
      allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)),
      size_(std::exchange(other.size_, 0)) {}

GpuBuffer& GpuBuffer::operator=(GpuBuffer&& other) noexcept {
  std::swap(allocator_, other.allocator_);
  std::swap(buffer_, other.buffer_);
  std::swap(allocation_, other.allocation_);
  std::swap(size_, other.size_);
  return *this;
}

GpuBuffer::~GpuBuffer() {
  if (buffer_ != VK_NULL_HANDLE) {
    vmaDestroyBuffer(allocator_, buffer_, allocation_);
  }
}

std::expected<void, Error> GpuBuffer::Write(std::span<const std::byte> bytes) {
  if (const VkResult result =
        vmaCopyMemoryToAllocation(allocator_, bytes.data(), allocation_, 0, bytes.size());
      result != VK_SUCCESS) {
    return Fail("vmaCopyMemoryToAllocation", result);
  }
  return {};
}

std::expected<void, Error> GpuBuffer::Read(std::span<std::byte> bytes) const {
  if (const VkResult result =
        vmaCopyAllocationToMemory(allocator_, allocation_, 0, bytes.data(), bytes.size());
      result != VK_SUCCESS) {
    return Fail("vmaCopyAllocationToMemory", result);
  }
  return {};
}

std::expected<void, Error> WriteGrowing(GpuBuffer& buffer, VmaAllocator allocator,
                                        std::span<const std::byte> bytes,
                                        VkBufferUsageFlags usage) {
  if (bytes.empty()) {
    return {};
  }
  if (bytes.size() > buffer.size()) {
    const auto size = std::max<VkDeviceSize>({bytes.size(), 2 * buffer.size(), kSmallestBuffer});
    auto larger = GpuBuffer::Create(allocator, size, usage,
                                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    if (!larger) {
      return std::unexpected(larger.error());
    }
    buffer = std::move(*larger);
  }
  return buffer.Write(bytes);
}

std::expected<GpuImage, Error> GpuImage::Create(VmaAllocator allocator, VkFormat format,
                                                VkExtent2D extent, VkImageUsageFlags usage) {
  const VkImageCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
    .imageType = VK_IMAGE_TYPE_2D,
    .format = format,
    .extent = {extent.width, extent.height, 1},
    .mipLevels = 1,
    .arrayLayers = 1,
    .samples = VK_SAMPLE_COUNT_1_BIT,
    .usage = usage,
  };
  const VmaAllocationCreateInfo allocation_info{.usage = VMA_MEMORY_USAGE_AUTO};
  GpuImage image;
  image.allocator_ = allocator;
  if (const VkResult result = vmaCreateImage(allocator, &info, &allocation_info, &image.image_,
                                             &image.allocation_, nullptr);
      result != VK_SUCCESS) {
    return Fail("vmaCreateImage", result);
  }
  return image;
}

GpuImage::GpuImage(GpuImage&& other) noexcept
    : allocator_(other.allocator_),
      image_(std::exchange(other.image_, VK_NULL_HANDLE)),
      allocation_(std::exchange(other.allocation_, VK_NULL_HANDLE)) {}

GpuImage& GpuImage::operator=(GpuImage&& other) noexcept {
  std::swap(allocator_, other.allocator_);
  std::swap(image_, other.image_);
  std::swap(allocation_, other.allocation_);
  return *this;
}

GpuImage::~GpuImage() {
  if (image_ != VK_NULL_HANDLE) {
    vmaDestroyImage(allocator_, image_, allocation_);
  }
}

}  // namespace mimikit
