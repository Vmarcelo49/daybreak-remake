#pragma once
// Screen-space post-processing of the 3D frame: background softening, a depth outline,
// diffusion glow, a colour grade and a vignette (shaders/post_wgsl.h).
//
// A port rule (tier 6), not recovered behaviour: the original renders its scene straight
// to the D3D backbuffer with no post pass. It is off by default, and off means the scene
// renders into the caller's target exactly as before — no intermediate copy, no extra
// pass — so every banked capture and fingerprint is untouched.
//
// When on, SceneRenderer draws the scene into this object's colour target and apply()
// writes the processed frame into the caller's. The HUD and menus are drawn later into
// that target, so they are never filtered.
#include <webgpu/webgpu.h>

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

namespace render {

// What the effect does, in the units the shader takes. The defaults are the "anime"
// look the exploration settled on; `enabled` alone gates the pass.
struct PostSettings {
    bool  enabled = false;
    float glow = 0.5f;             // diffusion: strength of the screened bright blur
    float glowThreshold = 0.62f;   // luminance where the glow starts
    float clarity = 0.12f;         // local contrast on the in-focus layer
    float exposure = 1.05f;
    float outline = 0.85f;         // depth-outline opacity
    float outlineWidth = 2.0f;     // pixels at 720 lines, scaled with the frame
    float outlineStart = 0.06f;    // relative depth jump where the line starts...
    float outlineFull = 0.25f;     // ...and where it is fully opaque
    glm::vec3 ink{0.32f, 0.26f, 0.34f};   // line colour as a multiple of the pixel's own
    float dof = 0.8f;              // background softening strength
    float dofStart = 1.25f;        // x the focus distance: softening starts...
    float dofFull = 3.0f;          // ...and is full
    float outlineFade = 3.0f;      // x the focus distance past which outlines fade out
    float haze = 0.15f;            // aerial perspective on the softened background
    glm::vec3 hazeColor{0.78f, 0.84f, 0.90f};
    float vibrance = 0.30f;
    float contrast = 0.12f;
    float split = 0.6f;            // split-tone weight
    glm::vec3 shadowTint{0.93f, 0.95f, 1.06f};   // cool shadows
    glm::vec3 highTint{1.04f, 1.01f, 0.95f};     // warm highlights
    float vignette = 0.22f;

    bool operator==(const PostSettings& o) const {
        return enabled == o.enabled && glow == o.glow && glowThreshold == o.glowThreshold &&
               clarity == o.clarity && exposure == o.exposure && outline == o.outline &&
               outlineWidth == o.outlineWidth && outlineStart == o.outlineStart &&
               outlineFull == o.outlineFull && ink == o.ink && dof == o.dof &&
               dofStart == o.dofStart && dofFull == o.dofFull && outlineFade == o.outlineFade &&
               haze == o.haze && hazeColor == o.hazeColor && vibrance == o.vibrance &&
               contrast == o.contrast && split == o.split && shadowTint == o.shadowTint &&
               highTint == o.highTint && vignette == o.vignette;
    }
    bool operator!=(const PostSettings& o) const { return !(*this == o); }
};

// The named looks the Options row and --post= offer: "off", "on" (the anime look the
// defaults above describe), "soft" (more glow and background blur, no clarity) and
// "crisp" (sharper, stronger outline, lighter blur). False for any other name, leaving
// `out` untouched. settings::storablePostEffect is the persisted side of the same list.
inline bool postPreset(const std::string& name, PostSettings& out) {
    PostSettings p;
    if (name == "off") {
        out = p;
        return true;
    }
    p.enabled = true;
    if (name == "soft") {
        p.glow = 0.6f;
        p.glowThreshold = 0.5f;
        p.clarity = 0.f;
        p.dof = 1.f;
        p.haze = 0.18f;
        p.contrast = 0.05f;
        p.exposure = 1.06f;
    } else if (name == "crisp") {
        p.glow = 0.2f;
        p.clarity = 0.3f;
        p.dof = 0.45f;
        p.haze = 0.06f;
        p.outline = 1.f;
        p.contrast = 0.25f;
        p.vibrance = 0.4f;
    } else if (name != "on") {
        return false;
    }
    out = p;
    return true;
}

class PostFx {
public:
    PostFx() = default;
    ~PostFx();
    PostFx(const PostFx&) = delete;
    PostFx& operator=(const PostFx&) = delete;

    bool init(WGPUDevice, WGPUQueue, std::string& error);
    void shutdown();

    // The scene's colour target at this size (RGBA8Unorm), created or resized on demand.
    bool ensureTargets(uint32_t width, uint32_t height, std::string& error);
    WGPUTextureView sceneView() const { return sceneView_; }
    static constexpr WGPUTextureFormat kSceneFormat = WGPUTextureFormat_RGBA8Unorm;

    // Blurs the scene and composites it into `targetView`. `depthView` is the scene's
    // depth as a depth-only view at the same size. `focusZ` is the farthest fighter's
    // 1/(1 - depth) (the shader's distance measure), or 0 to let the shader find a focus.
    bool apply(WGPUCommandEncoder, WGPUTextureView depthView, WGPUTextureView targetView,
               WGPUTextureFormat targetFormat, const PostSettings&, float focusZ,
               std::string& error);

private:
    static constexpr int kLevels = 5;   // 1/2 .. 1/32 of the frame
    static constexpr WGPUTextureFormat kBlurFormat = WGPUTextureFormat_RGBA16Float;

    WGPURenderPipeline makePipeline(const char* entry, WGPUTextureFormat, bool blendConstant,
                                    WGPUPipelineLayout);
    void releaseTargets();

    WGPUDevice device_ = nullptr;
    WGPUQueue  queue_ = nullptr;
    WGPUShaderModule    shader_ = nullptr;
    WGPUSampler         sampler_ = nullptr;
    WGPUBindGroupLayout blurLayout_ = nullptr, compositeLayout_ = nullptr;
    WGPUPipelineLayout  blurPipelineLayout_ = nullptr, compositePipelineLayout_ = nullptr;
    WGPURenderPipeline  down_ = nullptr, up_ = nullptr, composite_ = nullptr;
    WGPUTextureFormat   compositeFormat_ = WGPUTextureFormat_Undefined;
    WGPUBuffer          params_ = nullptr;

    uint32_t width_ = 0, height_ = 0;
    WGPUTexture     sceneTex_ = nullptr;
    WGPUTextureView sceneView_ = nullptr;
    WGPUTexture     levelTex_[kLevels] = {};
    WGPUTextureView levelView_[kLevels] = {};
    // What a blur pass reads, made with the targets: [0] the scene, [i + 1] level i.
    WGPUBindGroup   sampled_[kLevels + 1] = {};
};

}  // namespace render
