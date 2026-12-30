#pragma once
// GPU layer. webgpu.h only — no backend-specific header is ever included here,
// so swapping wgpu-native for Dawn (or adding a third implementation) stays a
// build-system decision rather than a code change.
#include <webgpu/webgpu.h>
#include <cstdint>
#include <string>
#include <vector>

namespace gpu {

// A literal as webgpu.h takes it.
inline WGPUStringView sv(const char* s) { return WGPUStringView{s, WGPU_STRLEN}; }

// A stencil face that does nothing: zero-init leaves compare and every op Undefined, and the state
// has to be legal even where nothing uses stencil. Field by field: WGPU structs are not
// aggregate-assignable in C++.
inline void setStencilOps(WGPUStencilFaceState& s) {
    s.compare = WGPUCompareFunction_Always;
    s.failOp = WGPUStencilOperation_Keep;
    s.depthFailOp = WGPUStencilOperation_Keep;
    s.passOp = WGPUStencilOperation_Keep;
}

// The blends the draws share. Alpha is D3DXSPRITE_ALPHABLEND's pair; Additive is SrcAlpha/One;
// Multiply is dest = src * dst; Invert is src * (1 - dst), the negative over a white source.
enum class Blend { Alpha, Additive, Multiply, Invert };
inline WGPUBlendState blendState(Blend blend) {
    WGPUBlendState state = {};
    state.color.operation = state.alpha.operation = WGPUBlendOperation_Add;
    if (blend == Blend::Alpha || blend == Blend::Additive) {
        state.color.srcFactor = WGPUBlendFactor_SrcAlpha;
        state.alpha.srcFactor = WGPUBlendFactor_One;
        state.color.dstFactor = state.alpha.dstFactor =
            blend == Blend::Alpha ? WGPUBlendFactor_OneMinusSrcAlpha : WGPUBlendFactor_One;
    } else {
        state.color.srcFactor = blend == Blend::Multiply ? WGPUBlendFactor_Dst : WGPUBlendFactor_OneMinusDst;
        state.color.dstFactor = WGPUBlendFactor_Zero;
        state.alpha.srcFactor = WGPUBlendFactor_Zero;
        state.alpha.dstFactor = WGPUBlendFactor_One;
    }
    return state;
}

struct Context {
    WGPUInstance instance = nullptr;
    WGPUAdapter  adapter  = nullptr;
    WGPUDevice   device   = nullptr;
    WGPUQueue    queue    = nullptr;
    std::string  backend;      // "Vulkan", "D3D12", "Metal", "WebGPU(browser)"
    std::string  adapterName;  // driver/device string, for logs and bug reports
};

// What the platform actually offers. Worth reporting rather than assuming: the
// web exposes exactly one present mode, and surface formats differ per backend.
struct Swapchain {
    WGPUSurface       surface        = nullptr;
    WGPUTextureFormat format         = WGPUTextureFormat_Undefined;
    WGPUPresentMode   presentMode    = WGPUPresentMode_Fifo;
    uint32_t          width          = 0;
    uint32_t          height         = 0;
    bool              supportsFifo   = false;
    bool              vsync          = true;   // wanted; read by configureSwapchain
    bool              stale          = false;  // must be configured again before the next frame
    int               formatCount    = 0;
    int               presentModeCount = 0;
};

struct Frame {
    WGPUTexture        texture = nullptr;
    WGPUTextureView    view    = nullptr;
    WGPUCommandEncoder encoder = nullptr;
};

// The surface is created from the instance, so instance creation is separate:
// createInstance -> plat::createSurface -> createContext.
bool createInstance(Context&, std::string& error);
bool createContext(Context&, WGPUSurface, std::string& error);
void destroyContext(Context&);

// With `vsync`, configures FIFO when the platform has it — that is the cap-at-refresh behaviour
// the original game has, and on the web it is the only mode there is. Without it, the first of
// Immediate and Mailbox the platform has: neither makes the loop wait for the display.
bool configureSwapchain(Context&, Swapchain&, uint32_t width, uint32_t height, std::string& error);

// Skipped: the surface has no image to give now (a minimized window on Windows), and the frame
// holds nothing to end. If the surface went out of date, `stale` is set as well.
enum class FrameStart { Ready, Skipped, Failed };
FrameStart beginFrame(Context&, Swapchain&, Frame&, std::string& error);
bool endFrame(Context&, Swapchain&, Frame&);

WGPUShaderModule createShaderModule(WGPUDevice, const char* wgsl);
WGPUBuffer       createBuffer(WGPUDevice, uint64_t size, WGPUBufferUsage usage, const void* data);

// Copies a buffer's [offset, offset + size) range into host memory. The wait is the
// same AllowProcessEvents loop the adapter and device requests use — which on the web
// also has to yield to the browser's event loop — so it lives here rather than being
// re-implemented by every caller that reads a texture back.
bool readBuffer(WGPUInstance, WGPUBuffer, uint64_t offset, uint64_t size,
                std::vector<uint8_t>& out, std::string& error);

// Creating an object never fails visibly: the device hands back a handle, and every use of it is
// then ignored. Between these two, whatever the device rejects comes back as a result instead of
// reaching the uncaptured callback. False, with `error` set, when it rejected something.
void pushErrorChecks(WGPUDevice);
bool popErrorChecks(WGPUDevice, std::string& error);

const char* presentModeName(WGPUPresentMode);
const char* backendName(WGPUBackendType);

}  // namespace gpu
