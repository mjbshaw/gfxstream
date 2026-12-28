// Copyright 2026 The Android Open Source Project
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "vk_decoder_internal_structs.h"

#include <gtest/gtest.h>

#include "gfxstream/host/external_object_manager.h"

namespace gfxstream {
namespace host {
namespace vk {
namespace {

TEST(VirtioMappingTest, ResourceOutlivesDecoderAndImportedHeapOutlivesFree) {
    std::string order;
    ExternalObjectManager manager;
    auto instance = std::make_shared<VirtioInstance>();
    instance->destroy = [&] { order += 'I'; };
    auto device = std::make_shared<VirtioDevice>();
    device->instance = instance;
    device->destroy = [&] { order += 'D'; };
    auto allocation = std::make_shared<VirtioAllocation>();
    allocation->device = device;
    allocation->heap = std::make_unique<base::HeapMemory>(4096, 4096);
    auto* ptr = static_cast<uint8_t*>(allocation->heap->getAddr());
    ASSERT_NE(nullptr, ptr);
    *ptr = 42;
    allocation->release = [&] {
        EXPECT_EQ(42, *ptr);
        order += 'F';
    };

    ASSERT_TRUE(manager.addMapping(1, 2, ptr, 0, 4096, allocation));
    auto resource = manager.removeMapping(1, 2);
    ASSERT_TRUE(resource);
    EXPECT_TRUE(resource->canMap(4096));
    EXPECT_FALSE(resource->canMap(0));
    EXPECT_FALSE(resource->canMap(8192));
#ifdef _WIN32
    EXPECT_FALSE(resource->canMap(256));
    resource->addr = ptr + 1;
    EXPECT_FALSE(resource->canMap(4096));
#endif
    allocation.reset();
    device.reset();
    instance.reset();
    EXPECT_TRUE(order.empty());
    resource.reset();
    EXPECT_EQ("FDI", order);
}

TEST(VirtioMappingTest, FailedIdleAbandonsBothPendingAndConsumedMappings) {
    for (bool consumed : {false, true}) {
        ExternalObjectManager manager;
        auto device = std::make_shared<VirtioDevice>();
        device->instance = std::make_shared<VirtioInstance>();
        device->instance->destroy = [] { ADD_FAILURE() << "destroyed instance"; };
        device->destroy = [] { ADD_FAILURE() << "destroyed device"; };
        auto allocation = std::make_shared<VirtioAllocation>();
        allocation->device = device;
        allocation->release = [] { ADD_FAILURE() << "freed memory"; };
        alignas(4096) char page[4096] = {};
        ASSERT_TRUE(manager.addMapping(1, 2, page, 0, sizeof(page), allocation));
        std::optional<HostMemInfo> resource;
        if (consumed) resource = manager.removeMapping(1, 2);
        device->abandon();
        manager.cancelMapping(1, 2, allocation);
        EXPECT_FALSE(manager.removeMapping(1, 2));
        allocation.reset();
        device.reset();
        resource.reset();
    }
}

TEST(VirtioMappingTest, DuplicateAndLateCancellationPreserveCurrentOwner) {
    ExternalObjectManager manager;
    auto first = std::make_shared<int>();
    auto second = std::make_shared<int>();
    ASSERT_TRUE(manager.addMapping(1, 2, first.get(), 0, sizeof(int), first));
    EXPECT_FALSE(manager.addMapping(1, 2, second.get(), 0, sizeof(int), second));
    ASSERT_EQ(first, manager.removeMapping(1, 2).value().backing);
    ASSERT_TRUE(manager.addMapping(1, 2, second.get(), 0, sizeof(int), second));
    manager.cancelMapping(1, 2, first);
    ASSERT_EQ(second, manager.removeMapping(1, 2).value().backing);
}

}  // namespace
}  // namespace vk
}  // namespace host
}  // namespace gfxstream
