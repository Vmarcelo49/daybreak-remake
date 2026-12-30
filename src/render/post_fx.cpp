#include "render/post_fx.h"

#include <algorithm>

#include "gpu/gpu.h"
#include "shaders/post_wgsl.h"

namespace render {

namespace {

WGPUStringView sv(const char* s) { return WGPUStringView{s, WGPU_STRLEN}; }

// The shader's Post uniform, field for field.
struct PostUniform {
    glm::vec4 glow, outline, dof, grade, shadowTint, highTint, ink, haze, focus;
};

WGPUTextureView makeTexture(WGPUDevice device, uint32_t w, uint32_t h, WGPUTextureFormat format,
                            WGPUTexture& tex) {
    WGPUTextureDescriptor td = {};
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    td.dimension = WGPUTextureDimension_2D;
    td.size = WGPUExtent3D{w, h, 1};
    td.format = format;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    tex = wgpuDeviceCreateTexture(device, &td);
    return tex ? wgpuTextureCreateView(tex, nullptr) : nullptr;
}

void fullScreenPass(WGPUCommandEncoder encoder, WGPUTextureView view, bool load,
                    WGPURenderPipeline pipeline, WGPUBindGroup group, float blendConstant) {
    WGPURenderPassColorAttachment color = {};
    color.view = view;
    color.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    color.loadOp = load ? WGPULoadOp_Load : WGPULoadOp_Clear;
    color.storeOp = WGPUStoreOp_Store;
    color.clearValue = WGPUColor{0.0, 0.0, 0.0, 1.0};
    WGPURenderPassDescriptor desc = {};
    desc.colorAttachmentCount = 1;
    desc.colorAttachments = &color;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &desc);
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 0, nullptr);
    if (load) {
        const WGPUColor k{blendConstant, blendConstant, blendConstant, blendConstant};
        wgpuRenderPassEncoderSetBlendConstant(pass, &k);
    }
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

WGPUBindGroup blurGroup(WGPUDevice device, WGPUBindGroupLayout layout, WGPUTextureView src,
                        WGPUSampler sampler) {
    WGPUBindGroupEntry e[2] = {};
    e[0].binding = 0;
    e[0].textureView = src;
    e[1].binding = 1;
    e[1].sampler = sampler;
    WGPUBindGroupDescriptor d = {};
    d.layout = layout;
    d.entryCount = 2;
    d.entries = e;
    return wgpuDeviceCreateBindGroup(device, &d);
}

}  // namespace

PostFx::~PostFx() { shutdown(); }

bool PostFx::init(WGPUDevice device, WGPUQueue queue, std::string& error) {
    shutdown();
    device_ = device;
    queue_ = queue;
    shader_ = gpu::createShaderModule(device_, shaders::kPostWGSL);

    WGPUSamplerDescriptor sd = {};
    sd.addressModeU = sd.addressModeV = sd.addressModeW = WGPUAddressMode_ClampToEdge;
    sd.magFilter = sd.minFilter = WGPUFilterMode_Linear;
    sd.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    sd.lodMinClamp = 0.f;
    sd.lodMaxClamp = 1.f;
    sd.maxAnisotropy = 1;
    sampler_ = wgpuDeviceCreateSampler(device_, &sd);

    WGPUBindGroupLayoutEntry blur[2] = {};
    blur[0].binding = 0;
    blur[0].visibility = WGPUShaderStage_Fragment;
    blur[0].texture.sampleType = WGPUTextureSampleType_Float;
    blur[0].texture.viewDimension = WGPUTextureViewDimension_2D;
    blur[1].binding = 1;
    blur[1].visibility = WGPUShaderStage_Fragment;
    blur[1].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutDescriptor ld = {};
    ld.entryCount = 2;
    ld.entries = blur;
    blurLayout_ = wgpuDeviceCreateBindGroupLayout(device_, &ld);

    WGPUBindGroupLayoutEntry comp[5] = {};
    for (int i = 0; i < 2; ++i) {
        comp[i].binding = (uint32_t)i;
        comp[i].visibility = WGPUShaderStage_Fragment;
        comp[i].texture.sampleType = WGPUTextureSampleType_Float;
        comp[i].texture.viewDimension = WGPUTextureViewDimension_2D;
    }
    comp[2].binding = 2;
    comp[2].visibility = WGPUShaderStage_Fragment;
    comp[2].texture.sampleType = WGPUTextureSampleType_Depth;
    comp[2].texture.viewDimension = WGPUTextureViewDimension_2D;
    comp[3].binding = 3;
    comp[3].visibility = WGPUShaderStage_Fragment;
    comp[3].sampler.type = WGPUSamplerBindingType_Filtering;
    comp[4].binding = 4;
    comp[4].visibility = WGPUShaderStage_Fragment;
    comp[4].buffer.type = WGPUBufferBindingType_Uniform;
    comp[4].buffer.minBindingSize = sizeof(PostUniform);
    ld.entryCount = 5;
    ld.entries = comp;
    compositeLayout_ = wgpuDeviceCreateBindGroupLayout(device_, &ld);

    WGPUPipelineLayoutDescriptor pd = {};
    pd.bindGroupLayoutCount = 1;
    pd.bindGroupLayouts = &blurLayout_;
    blurPipelineLayout_ = wgpuDeviceCreatePipelineLayout(device_, &pd);
    pd.bindGroupLayouts = &compositeLayout_;
    compositePipelineLayout_ = wgpuDeviceCreatePipelineLayout(device_, &pd);

    params_ = gpu::createBuffer(device_, sizeof(PostUniform),
                                WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, nullptr);
    if (shader_ && blurPipelineLayout_) {
        down_ = makePipeline("fs_down", kBlurFormat, false, blurPipelineLayout_);
        up_ = makePipeline("fs_up", kBlurFormat, true, blurPipelineLayout_);
    }
    if (!shader_ || !sampler_ || !blurLayout_ || !compositeLayout_ || !compositePipelineLayout_ ||
        !params_ || !down_ || !up_) {
        error = "post-processing setup failed";
        return false;
    }
    return true;
}

WGPURenderPipeline PostFx::makePipeline(const char* entry, WGPUTextureFormat format,
                                        bool blendConstant, WGPUPipelineLayout layout) {
    // The upsample is blended over the level below with the blend constant:
    // out = up * k + level * (1 - k), so every level stays a normalised (energy-
    // preserving) mix of its own blur and the wider ones under it.
    WGPUBlendState blend = {};
    blend.color.srcFactor = WGPUBlendFactor_Constant;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusConstant;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_Zero;
    blend.alpha.operation = WGPUBlendOperation_Add;
    WGPUColorTargetState target = {};
    target.format = format;
    target.writeMask = WGPUColorWriteMask_All;
    target.blend = blendConstant ? &blend : nullptr;
    WGPUFragmentState fs = {};
    fs.module = shader_;
    fs.entryPoint = sv(entry);
    fs.targetCount = 1;
    fs.targets = &target;
    WGPURenderPipelineDescriptor rpd = {};
    rpd.layout = layout;
    rpd.vertex.module = shader_;
    rpd.vertex.entryPoint = sv("vs_full");
    rpd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    rpd.primitive.cullMode = WGPUCullMode_None;
    rpd.multisample.count = 1;
    rpd.multisample.mask = 0xFFFFFFFFu;
    rpd.fragment = &fs;
    return wgpuDeviceCreateRenderPipeline(device_, &rpd);
}

void PostFx::releaseTargets() {
    for (WGPUBindGroup& group : sampled_) {
        if (group) wgpuBindGroupRelease(group);
        group = nullptr;
    }
    for (int i = 0; i < kLevels; ++i) {
        if (levelView_[i]) wgpuTextureViewRelease(levelView_[i]);
        if (levelTex_[i]) wgpuTextureRelease(levelTex_[i]);
        levelView_[i] = nullptr;
        levelTex_[i] = nullptr;
    }
    if (sceneView_) wgpuTextureViewRelease(sceneView_);
    if (sceneTex_) wgpuTextureRelease(sceneTex_);
    sceneView_ = nullptr;
    sceneTex_ = nullptr;
    width_ = height_ = 0;
}

void PostFx::shutdown() {
    releaseTargets();
    for (WGPURenderPipeline* p : {&down_, &up_, &composite_}) {
        if (*p) wgpuRenderPipelineRelease(*p);
        *p = nullptr;
    }
    compositeFormat_ = WGPUTextureFormat_Undefined;
    for (WGPUPipelineLayout* l : {&blurPipelineLayout_, &compositePipelineLayout_}) {
        if (*l) wgpuPipelineLayoutRelease(*l);
        *l = nullptr;
    }
    for (WGPUBindGroupLayout* l : {&blurLayout_, &compositeLayout_}) {
        if (*l) wgpuBindGroupLayoutRelease(*l);
        *l = nullptr;
    }
    if (params_) wgpuBufferRelease(params_);
    if (sampler_) wgpuSamplerRelease(sampler_);
    if (shader_) wgpuShaderModuleRelease(shader_);
    params_ = nullptr;
    sampler_ = nullptr;
    shader_ = nullptr;
    device_ = nullptr;
    queue_ = nullptr;
}

bool PostFx::ensureTargets(uint32_t width, uint32_t height, std::string& error) {
    if (sceneView_ && width_ == width && height_ == height) return true;
    releaseTargets();
    sceneView_ = makeTexture(device_, width, height, kSceneFormat, sceneTex_);
    bool ok = sceneView_ != nullptr;
    for (int i = 0; i < kLevels && ok; ++i) {
        const uint32_t w = std::max(1u, width >> (i + 1));
        const uint32_t h = std::max(1u, height >> (i + 1));
        levelView_[i] = makeTexture(device_, w, h, kBlurFormat, levelTex_[i]);
        ok = levelView_[i] != nullptr;
    }
    for (int i = 0; i <= kLevels && ok; ++i) {
        sampled_[i] = blurGroup(device_, blurLayout_, i == 0 ? sceneView_ : levelView_[i - 1], sampler_);
        ok = sampled_[i] != nullptr;
    }
    if (!ok) {
        releaseTargets();
        error = "post-processing target creation failed";
        return false;
    }
    width_ = width;
    height_ = height;
    return true;
}

bool PostFx::apply(WGPUCommandEncoder encoder, WGPUTextureView depthView,
                   WGPUTextureView targetView, WGPUTextureFormat targetFormat,
                   const PostSettings& s, float focusZ, std::string& error) {
    if (!sceneView_ || !depthView) {
        error = "post-processing has no targets";
        return false;
    }
    if (!composite_ || compositeFormat_ != targetFormat) {
        if (composite_) wgpuRenderPipelineRelease(composite_);
        composite_ = makePipeline("fs_composite", targetFormat, false, compositePipelineLayout_);
        compositeFormat_ = targetFormat;
        if (!composite_) {
            error = "post-processing composite pipeline creation failed";
            return false;
        }
    }

    const PostUniform u{
        glm::vec4(s.glow, s.glowThreshold, s.clarity, s.exposure),
        glm::vec4(s.outline, s.outlineWidth, s.outlineStart, s.outlineFull),
        glm::vec4(s.dof, s.dofStart, s.dofFull, s.outlineFade),
        glm::vec4(s.vibrance, s.contrast, s.split, s.vignette),
        glm::vec4(s.shadowTint, 1.f),
        glm::vec4(s.highTint, 1.f),
        glm::vec4(s.ink, 1.f),
        glm::vec4(s.hazeColor, s.haze),
        glm::vec4(focusZ, 0.f, 0.f, 0.f),
    };
    wgpuQueueWriteBuffer(queue_, params_, 0, &u, sizeof u);

    // Down the chain: scene -> 1/2 -> ... -> 1/32, then back up, each level blended over
    // the one below it. Level 0 ends as a wide, smooth blur of the whole frame.
    for (int i = 0; i < kLevels; ++i) fullScreenPass(encoder, levelView_[i], false, down_, sampled_[i], 0.f);
    for (int i = kLevels - 2; i >= 0; --i)
        fullScreenPass(encoder, levelView_[i], true, up_, sampled_[i + 2], 0.6f);

    WGPUBindGroupEntry e[5] = {};
    e[0].binding = 0;
    e[0].textureView = sceneView_;
    e[1].binding = 1;
    e[1].textureView = levelView_[0];
    e[2].binding = 2;
    e[2].textureView = depthView;
    e[3].binding = 3;
    e[3].sampler = sampler_;
    e[4].binding = 4;
    e[4].buffer = params_;
    e[4].size = sizeof(PostUniform);
    WGPUBindGroupDescriptor d = {};
    d.layout = compositeLayout_;
    d.entryCount = 5;
    d.entries = e;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(device_, &d);
    if (!group) {
        error = "post-processing bind group creation failed";
        return false;
    }
    fullScreenPass(encoder, targetView, false, composite_, group, 0.f);
    wgpuBindGroupRelease(group);
    return true;
}

}  // namespace render
