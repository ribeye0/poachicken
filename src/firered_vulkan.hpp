#pragma once
// Vulkan backend for the eight offline DFSMN blocks. Offsets are counted in half elements.
#include <vulkan/vulkan.h>
#include <QFile>
#include <QString>
#include <QtCore/qfloat16.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace firered_vk {
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
static void require(bool ok, const char *why) {
    if (!ok)
        throw Error(why);
}
static void check(VkResult r, const char *what) {
    if (r != VK_SUCCESS)
        throw Error(std::string(what) + " VkResult " + std::to_string(r));
}
struct Layer {
    uint32_t weight, bias, k, n;
};
struct Block {
    Layer hidden, proj;
    uint32_t past, future;
};
struct Push {
    uint32_t src, weights, bias, dst, k, n, frames, flags, residual, future;
};
struct Device {
    VkInstance instance{};
    VkDevice dev{};
    VkPhysicalDevice physical{};
    VkQueue queue{};
    VkBuffer buffer{}, stagingBuffer{};
    VkDeviceMemory allocation{}, stagingAllocation{};
    bool initialized = false;
    VkDescriptorPool pool{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorSet set{};
    VkPipelineLayout layout{};
    VkPipeline dense{}, memory{};
    VkCommandPool commands{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    qfloat16 *mapped{};
    uint32_t used = 0;
    // Enough for all weights and a 2,048-frame tile including both DFSMN halos.
    static constexpr uint32_t capacity = 4 * 1024 * 1024, rows = 2400;
    Block blocks[8];
    Layer hidden, output;
    uint32_t activationA{}, activationB{}, hiddenOutput{}, projectionOutput{}, zeroBias{};
    // Dense kernels use one 32-lane subgroup per 16×16 tile.
    VkPipeline pipeline(QString path, bool cooperative) {
        QFile f(":/firered/" + path);
        require(f.open(QIODevice::ReadOnly), "missing VAD shader");
        auto code = f.readAll();
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = code.size();
        info.pCode = reinterpret_cast<const uint32_t *>(code.constData());
        VkShaderModule shader;
        check(vkCreateShaderModule(dev, &info, nullptr, &shader), "shader module");
        VkPipelineShaderStageRequiredSubgroupSizeCreateInfo subgroup{
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO};
        subgroup.requiredSubgroupSize = 32;
        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        stage.module = shader;
        stage.pName = "main";
        stage.pNext = cooperative ? &subgroup : nullptr;
        VkComputePipelineCreateInfo c{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        c.stage = stage;
        c.layout = layout;
        VkPipeline result{};
        auto status = vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &c, nullptr, &result);
        vkDestroyShaderModule(dev, shader, nullptr);
        check(status, "pipeline");
        return result;
    }
    static bool hasMatrixExtension(VkPhysicalDevice gpu) {
        uint32_t n = 0;
        check(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr), "enumerate device extensions");
        std::vector<VkExtensionProperties> extensions(n);
        check(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, extensions.data()),
              "enumerate device extensions");
        return std::any_of(extensions.begin(), extensions.end(), [](const auto &ext) {
            return std::strcmp(ext.extensionName, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME) == 0;
        });
    }
    Device() = default;
    Device(const Device &) = delete;
    Device &operator=(const Device &) = delete;
    void open(const QString &target) {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ic.pApplicationInfo = &app;
        check(vkCreateInstance(&ic, nullptr, &instance), "instance");
        uint32_t num = 0;
        check(vkEnumeratePhysicalDevices(instance, &num, nullptr), "enumerate devices");
        std::vector<VkPhysicalDevice> devices(num);
        check(vkEnumeratePhysicalDevices(instance, &num, devices.data()), "enumerate devices");
        for (auto d : devices) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(d, &props);
            if (target != QString::fromUtf8(props.deviceName))
                continue;
            require(!physical, "ambiguous VAD device name");
            require(props.apiVersion >= VK_API_VERSION_1_3, "VAD requires Vulkan 1.3");
            physical = d;
        }
        require(physical, "selected Vulkan device unavailable");
        require(hasMatrixExtension(physical), "cooperative matrix extension unavailable");
        checkMatrixSupport();
        const auto family = createComputeDevice();
        createBuffers();
        createPipelines();
        createCommands(family);
    }
    void checkMatrixSupport() {
        auto getMatrices = reinterpret_cast<PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR>(
            vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR"));
        require(getMatrices, "cooperative matrices unavailable");
        uint32_t count = 0;
        check(getMatrices(physical, &count, nullptr), "query cooperative matrices");
        std::vector<VkCooperativeMatrixPropertiesKHR> matrices(
            count, {VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR});
        check(getMatrices(physical, &count, matrices.data()), "query cooperative matrices");
        require(std::any_of(matrices.begin(), matrices.end(),
                            [](const auto &m) {
                                return m.MSize == 16 && m.NSize == 16 && m.KSize == 16 &&
                                       !m.saturatingAccumulation && m.scope == VK_SCOPE_SUBGROUP_KHR &&
                                       m.AType == VK_COMPONENT_TYPE_FLOAT16_KHR && m.BType == m.AType &&
                                       m.CType == VK_COMPONENT_TYPE_FLOAT32_KHR && m.ResultType == m.CType;
                            }),
                "FP16 cooperative matrix shape unavailable");
        VkPhysicalDeviceCooperativeMatrixPropertiesKHR coopProps{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_PROPERTIES_KHR};
        VkPhysicalDeviceSubgroupSizeControlProperties subgroupProps{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES, &coopProps};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &subgroupProps};
        vkGetPhysicalDeviceProperties2(physical, &props);
        require(subgroupProps.minSubgroupSize <= 32 && subgroupProps.maxSubgroupSize >= 32 &&
                    (subgroupProps.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) &&
                    (coopProps.cooperativeMatrixSupportedStages & VK_SHADER_STAGE_COMPUTE_BIT),
                "32-lane compute subgroup unavailable");
    }
    uint32_t createComputeDevice() {
        uint32_t nf = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &nf, nullptr);
        std::vector<VkQueueFamilyProperties> fs(nf);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &nf, fs.data());
        uint32_t family = 0;
        while (family < nf && !(fs[family].queueFlags & VK_QUEUE_COMPUTE_BIT))
            family++;
        require(family < nf, "compute queue");
        float priority = 1;
        VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qc.queueFamilyIndex = family;
        qc.queueCount = 1;
        qc.pQueuePriorities = &priority;
        VkPhysicalDeviceCooperativeMatrixFeaturesKHR coop{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
        coop.cooperativeMatrix = VK_TRUE;
        VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &coop};
        v13.subgroupSizeControl = VK_TRUE;
        v13.maintenance4 = VK_TRUE;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
        v12.shaderFloat16 = VK_TRUE;
        v12.vulkanMemoryModel = VK_TRUE;
        VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &v12};
        v11.storageBuffer16BitAccess = VK_TRUE;
        VkPhysicalDeviceVulkan11Features supported11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        VkPhysicalDeviceVulkan12Features supported12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                                     &supported11};
        VkPhysicalDeviceVulkan13Features supported13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                                     &supported12};
        VkPhysicalDeviceCooperativeMatrixFeaturesKHR supportedMatrix{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR, &supported13};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &supportedMatrix};
        vkGetPhysicalDeviceFeatures2(physical, &features);
        require(supported11.storageBuffer16BitAccess && supported12.shaderFloat16 &&
                    supported12.vulkanMemoryModel && supported13.subgroupSizeControl &&
                    supported13.maintenance4 && supportedMatrix.cooperativeMatrix,
                "FP16 VAD compute features unavailable");
        const char *extension = VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &v11};
        dc.pQueueCreateInfos = &qc;
        dc.queueCreateInfoCount = 1;
        dc.ppEnabledExtensionNames = &extension;
        dc.enabledExtensionCount = 1;
        check(vkCreateDevice(physical, &dc, nullptr, &dev), "create device");
        vkGetDeviceQueue(dev, family, 0, &queue);
        return family;
    }
    void createBuffers() {
        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryProperties(physical, &mp);
        // The staging allocation lives in system RAM. Mapping VRAM directly can exhaust
        // the small host-visible heap when four Whisper processes share the card.
        auto allocateBuffer = [&](VkBuffer &buf, VkDeviceMemory &mem, VkBufferUsageFlags usage,
                         VkMemoryPropertyFlags required, VkMemoryPropertyFlags avoid) {
            VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bc.size = capacity * sizeof(qfloat16);
            bc.usage = usage;
            check(vkCreateBuffer(dev, &bc, nullptr, &buf), "create buffer");
            VkMemoryRequirements mr;
            vkGetBufferMemoryRequirements(dev, buf, &mr);
            uint32_t idx = mp.memoryTypeCount;
            for (uint32_t t = 0; t < mp.memoryTypeCount; t++) {
                auto flags = mp.memoryTypes[t].propertyFlags;
                if ((mr.memoryTypeBits & (1u << t)) && (flags & required) == required) {
                    idx = t;
                    if (!(flags & avoid))
                        break;
                }
            }
            require(idx < mp.memoryTypeCount, "no compatible memory type");
            VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ma.allocationSize = mr.size;
            ma.memoryTypeIndex = idx;
            check(vkAllocateMemory(dev, &ma, nullptr, &mem), "alloc");
            check(vkBindBufferMemory(dev, buf, mem, 0), "bind");
        };
        allocateBuffer(buffer, allocation,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                           VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
        allocateBuffer(stagingBuffer, stagingAllocation,
                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        void *ptr;
        check(vkMapMemory(dev, stagingAllocation, 0, VK_WHOLE_SIZE, 0, &ptr), "map");
        mapped = static_cast<qfloat16 *>(ptr);
    }
    void createPipelines() {
        VkDescriptorSetLayoutBinding slot{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                                          VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo bl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        bl.bindingCount = 1;
        bl.pBindings = &slot;
        check(vkCreateDescriptorSetLayout(dev, &bl, nullptr, &bindings), "set layout");
        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &bindings;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &push;
        check(vkCreatePipelineLayout(dev, &pl, nullptr, &layout), "layout");
        VkDescriptorPoolSize sz{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.maxSets = 1;
        pc.poolSizeCount = 1;
        pc.pPoolSizes = &sz;
        check(vkCreateDescriptorPool(dev, &pc, nullptr, &pool), "descriptor pool");
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sa.descriptorPool = pool;
        sa.descriptorSetCount = 1;
        sa.pSetLayouts = &bindings;
        check(vkAllocateDescriptorSets(dev, &sa, &set), "descriptor set");
        VkDescriptorBufferInfo buf{buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.descriptorCount = 1;
        write.pBufferInfo = &buf;
        vkUpdateDescriptorSets(dev, 1, &write, 0, nullptr);
        dense = pipeline("dense.spv", true);
        memory = pipeline("memory.spv", false);
    }
    void createCommands(uint32_t family) {
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cp.queueFamilyIndex = family;
        check(vkCreateCommandPool(dev, &cp, nullptr, &commands), "command pool");
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = commands;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ca.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(dev, &ca, &cmd), "command buffer");
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(dev, &fc, nullptr, &fence), "fence");
    }
    ~Device() {
        if (dev) {
            vkDeviceWaitIdle(dev);
            vkDestroyFence(dev, fence, nullptr);
            vkDestroyCommandPool(dev, commands, nullptr);
            vkDestroyPipeline(dev, dense, nullptr);
            vkDestroyPipeline(dev, memory, nullptr);
            vkDestroyPipelineLayout(dev, layout, nullptr);
            vkDestroyDescriptorPool(dev, pool, nullptr);
            vkDestroyDescriptorSetLayout(dev, bindings, nullptr);
            if (mapped)
                vkUnmapMemory(dev, stagingAllocation);
            vkDestroyBuffer(dev, stagingBuffer, nullptr);
            vkFreeMemory(dev, stagingAllocation, nullptr);
            vkDestroyBuffer(dev, buffer, nullptr);
            vkFreeMemory(dev, allocation, nullptr);
            vkDestroyDevice(dev, nullptr);
        }
        if (instance)
            vkDestroyInstance(instance, nullptr);
    }
    uint32_t reserve(uint32_t count) {
        uint32_t off = used;
        used += (count + 15) & ~15u;
        require(used <= capacity, "pool overflow");
        return off;
    }
    uint32_t upload(const float *v, uint32_t n) {
        auto off = reserve(n);
        qFloatToFloat16(mapped + off, v, n);
        return off;
    }
    template <class Linear> Layer load(const Linear &l) {
        uint32_t k = l.weights.rows(), n = l.weights.cols();
        if (n == 1) {
            // The output projection has one logit per frame; pad its stride to one tile.
            std::vector<float> padded(k * 16);
            for (uint32_t i = 0; i < k; i++)
                padded[i * 16] = l.weights(i, 0);
            float bias[16]{};
            bias[0] = l.bias[0];
            return {upload(padded.data(), padded.size()), upload(bias, 16), k, 16};
        }
        return {upload(l.weights.data(), k * n), l.bias.size() ? upload(l.bias.data(), n) : zeroBias, k, n};
    }
    template <class Model> void prepare(const Model &model) {
        float zeros[256]{};
        zeroBias = upload(zeros, 256);
        for (int i = 0; i < 8; i++) {
            auto &g = blocks[i];
            auto &m = model.blocks[i];
            g.hidden = load(m.hidden);
            g.proj = load(m.projection);
            g.past = upload(m.past.data(), m.past.size());
            g.future = upload(m.future.data(), m.future.size());
        }
        hidden = load(model.hidden);
        output = load(model.output);
        activationA = reserve(rows * 128);
        activationB = reserve(rows * 128);
        hiddenOutput = reserve(rows * 256);
        projectionOutput = reserve(rows * 128);
    }
    void dispatch(VkPipeline pipeline, const Push &p, uint32_t x, uint32_t y) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(p), &p);
        vkCmdDispatch(cmd, x, y, 1);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &barrier, 0, nullptr, 0, nullptr);
    }
    void linear(const Layer &l, uint32_t in, uint32_t out, uint32_t frames, bool relu) {
        dispatch(dense, {in, l.weight, l.bias, out, l.k, l.n, frames, uint32_t(relu), 0, 0}, l.n / 16,
                 (frames + 15) / 16);
    }
    void predict(const float *features, int frames, float *logits) {
        uint32_t f = frames;
        require(((f + 15) & ~15u) <= rows, "too many frames");
        const uint32_t paddedElements = ((f + 15) & ~15u) * 80;
        qFloatToFloat16(mapped + activationA, features, f * 80);
        std::fill(mapped + activationA + f * 80, mapped + activationA + paddedElements, qfloat16(0.f));
        check(vkResetCommandBuffer(cmd, 0), "reset");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check(vkBeginCommandBuffer(cmd, &begin), "begin");
        // First upload includes all model parameters, subsequently only feature rows.
        VkDeviceSize first = initialized ? activationA * 2 : 0;
        VkBufferCopy inputCopy{first, first, (activationA + paddedElements) * sizeof(qfloat16) - first};
        vkCmdCopyBuffer(cmd, stagingBuffer, buffer, 1, &inputCopy);
        initialized = true;
        VkMemoryBarrier uploaded{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        uploaded.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        uploaded.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                             &uploaded, 0, nullptr, 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
        auto src = activationA, dst = activationB;
        for (int i = 0; i < 8; i++) {
            auto &g = blocks[i];
            linear(g.hidden, src, hiddenOutput, f, true);
            linear(g.proj, hiddenOutput, projectionOutput, f, i == 0);
            dispatch(memory,
                     {projectionOutput, g.past, zeroBias, dst, 0, 128, f, uint32_t(i > 0), src, g.future}, f,
                     1);
            std::swap(src, dst);
        }
        linear(hidden, src, hiddenOutput, f, true);
        linear(output, hiddenOutput, projectionOutput, f, false);
        VkMemoryBarrier downloads{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        downloads.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        downloads.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
                             &downloads, 0, nullptr, 0, nullptr);
        VkBufferCopy outputCopy{projectionOutput * 2, projectionOutput * 2, f * 16 * 2};
        vkCmdCopyBuffer(cmd, buffer, stagingBuffer, 1, &outputCopy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0,
                             nullptr, 0, nullptr);
        check(vkEndCommandBuffer(cmd), "end");
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        check(vkResetFences(dev, 1, &fence), "reset fence");
        check(vkQueueSubmit(queue, 1, &sub, fence), "submit");
        check(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX), "wait");
        for (uint32_t i = 0; i < f; i++)
            logits[i] = float(mapped[projectionOutput + i * 16]);
    }
};
} // namespace firered_vk
