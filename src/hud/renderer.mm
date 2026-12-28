#include "renderer.hpp"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include "../base/apple.h"
#include "../base/files.hpp"
#include "../base/paths.hpp"

namespace cex::hud {
namespace {

constexpr MTLPixelFormat kFormat = MTLPixelFormatBGRA8Unorm_sRGB;  // Metal mixes linear light and stores sRGB.

MTLTextureDescriptor * describe(MTLPixelFormat format, size_t w, size_t h, MTLTextureUsage usage) {
    MTLTextureDescriptor * const d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:std::max<size_t>(w, 1) height:std::max<size_t>(h, 1) mipmapped:NO];
    d.usage       = usage;
    d.storageMode = MTLStorageModeShared;
    return d;
}

}  // namespace

struct Renderer::Impl {
    struct Picture {  // Of a label.
        Label          label;
        float          scale;
        id<MTLTexture> texture;
        uint64_t       frame;  // The last use.
    };
    struct Frame {  // Like in hud.metal.
        Size  size;
        float scale, unused = 0;
    };
    id<MTLDevice>              device;
    id<MTLCommandQueue>        queue;
    id<MTLRenderPipelineState> shapes, words;
    std::vector<Picture>       pictures;
    uint64_t                   frame = 0;

    id<MTLTexture> texture(const Label & l, float scale) {
        for (Picture & p : pictures)
            if (p.scale == scale && p.label == l) return p.frame = frame, p.texture;
        // Of text and symbols, only the alpha counts, but macOS does not draw symbols into a smaller format. The colors of a file are linear light.
        const bool                colors = l.kind == Label::Kind::file;
        const auto                w = size_t(std::ceil(l.size.w * scale)), h = size_t(std::ceil(l.size.h * scale)), row = w * (colors ? 8 : 4);
        std::vector<std::byte>    pixels(row * h);
        const Cf<CGColorSpaceRef> space(CGColorSpaceCreateWithName(colors ? kCGColorSpaceLinearSRGB : kCGColorSpaceSRGB));
        const uint32_t            half = uint32_t(kCGBitmapFloatComponents) | uint32_t(kCGBitmapByteOrder16Little);
        const Cf<CGContextRef>    cg(CGBitmapContextCreate(pixels.data(), w, h, colors ? 16 : 8, row, space.get(), uint32_t(kCGImageAlphaPremultipliedLast) | (colors ? half : 0)));
        const id<MTLTexture>      t = [device newTextureWithDescriptor:describe(colors ? MTLPixelFormatRGBA16Float : MTLPixelFormatRGBA8Unorm, w, h, MTLTextureUsageShaderRead)];
        if (cg) {
            CGContextSetAllowsFontSmoothing(cg.get(), false);
            CGContextTranslateCTM(cg.get(), 0, CGFloat(h));
            CGContextScaleCTM(cg.get(), scale, -scale);
            const Rect box{ 0, 0, l.size.w, l.size.h };
            ui::Canvas c(cg.get(), box, scale);
            if (l.kind == Label::Kind::text) c.text(box, l.text, l.font, ui::kWhite, l.align);
            else if (l.kind == Label::Kind::symbol) c.symbol(box, l.text, l.font.size, ui::kWhite, l.font.weight);
            else c.image(box, ui::Image::load(l.text));
            [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:row];
        }
        pictures.push_back({ l, scale, t, frame });
        return t;
    }

    id<MTLCommandBuffer> encode(const Sketch & s, id<MTLTexture> target, float scale) {
        ++frame;
        MTLRenderPassDescriptor * const pass = [MTLRenderPassDescriptor new];
        pass.colorAttachments[0].texture     = target;
        pass.colorAttachments[0].loadAction  = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor  = MTLClearColorMake(0, 0, 0, 0);  // The default is black.
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        const id<MTLCommandBuffer>        commands = [queue commandBuffer];
        const id<MTLRenderCommandEncoder> encoder  = [commands renderCommandEncoderWithDescriptor:pass];
        if (!s.shapes.empty()) {
            const Frame          f{ { float(target.width) / scale, float(target.height) / scale }, scale };
            const id<MTLBuffer>  buffer = [device newBufferWithBytes:s.shapes.data() length:s.shapes.size() * sizeof(Shape) options:MTLResourceStorageModeShared];
            [encoder setVertexBuffer:buffer offset:0 atIndex:0];
            [encoder setFragmentBuffer:buffer offset:0 atIndex:0];
            [encoder setVertexBytes:&f length:sizeof f atIndex:1];
            [encoder setFragmentBytes:&f length:sizeof f atIndex:1];
            // One call draws all shapes up to the next label. Each label has its own texture.
            for (size_t from = 0, to; from < s.shapes.size(); from = to) {
                const int label = s.shapes[from].label;
                to              = from + 1;
                while (label < 0 && to < s.shapes.size() && s.shapes[to].label < 0) ++to;
                [encoder setRenderPipelineState:label < 0 ? shapes : words];
                if (label >= 0) [encoder setFragmentTexture:texture(s.labels[size_t(label)], scale) atIndex:0];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:to - from baseInstance:from];
            }
        }
        [encoder endEncoding];
        std::erase_if(pictures, [&](const Picture & p) { return p.frame + 60 < frame; });  // A window can show several sketches in turn.
        return commands;
    }
};

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::~Renderer() = default;

Result<std::unique_ptr<Renderer>> Renderer::make(const std::string & path) {
    const auto source = read_file(path.empty() ? resource_path("hud.metal") : path, 1 << 20);
    if (!source) return std::unexpected(source.error());
    auto impl    = std::make_unique<Impl>();
    impl->device = MTLCreateSystemDefaultDevice();
    if (!impl->device) return fail("this Mac has no Metal device");
    NSError *            error   = nil;
    const id<MTLLibrary> library = [impl->device newLibraryWithSource:ns(*source) options:nil error:&error];
    if (!library) return fail("cannot compile the shaders of the HUD: {}", str(error));
    // The short form of this method gives no error for a missing or incomplete function, and then the pipeline stops the app.
    const auto function = [&](NSString * name) { return [library newFunctionWithName:name constantValues:[MTLFunctionConstantValues new] error:&error]; };

    MTLRenderPipelineDescriptor * const d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction                      = function(@"shape_corner");
    MTLRenderPipelineColorAttachmentDescriptor * const color = d.colorAttachments[0];
    color.pixelFormat     = kFormat;
    color.blendingEnabled = YES;
    color.sourceRGBBlendFactor = color.sourceAlphaBlendFactor = MTLBlendFactorOne;
    color.destinationRGBBlendFactor = color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    for (auto [pipeline, name] : { std::pair{ &impl->shapes, @"shape_color" }, std::pair{ &impl->words, @"label_color" } }) {
        if (d.vertexFunction) d.fragmentFunction = function(name);
        if (d.fragmentFunction) *pipeline = [impl->device newRenderPipelineStateWithDescriptor:d error:&error];
        if (!*pipeline) return fail("cannot prepare the shaders of the HUD: {}", str(error));
    }
    impl->queue = [impl->device newCommandQueue];
    return std::unique_ptr<Renderer>(new Renderer(std::move(impl)));
}

// Metal draws straight into the memory of the image. A copy from a texture costs a millisecond more for a picture as wide as a window.
ui::Image Renderer::picture(const Sketch & sketch, Size size, float scale) {
    const id<MTLDevice> device = impl_->device;
    const size_t        w = size_t(std::lround(size.w * scale)), h = size_t(std::lround(size.h * scale));
    if (!w || !h) return {};
    const size_t               align = [device minimumLinearTextureAlignmentForPixelFormat:kFormat], row = (w * 4 + align - 1) / align * align;
    const id<MTLBuffer>        memory   = [device newBufferWithLength:row * h options:MTLResourceStorageModeShared];
    const id<MTLTexture>       target   = [memory newTextureWithDescriptor:describe(kFormat, w, h, MTLTextureUsageRenderTarget) offset:0 bytesPerRow:row];
    if (!target) return {};
    const id<MTLCommandBuffer> commands = impl_->encode(sketch, target, scale);
    [commands commit];
    [commands waitUntilCompleted];

    const Cf<CGColorSpaceRef>   space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
    const Cf<CGDataProviderRef> data(CGDataProviderCreateWithData((__bridge_retained void *)memory, memory.contents, row * h, [](void * info, const void *, size_t) { CFRelease(info); }));
    const Cf<CGImageRef>        image(CGImageCreate(w, h, 8, 32, row, space.get(), CGBitmapInfo(kCGBitmapByteOrder32Little) | CGBitmapInfo(kCGImageAlphaPremultipliedFirst), data.get(), nullptr, false, kCGRenderingIntentDefault));
    return ui::Image(image.get());
}

void Renderer::draw(const Sketch & sketch, CAMetalLayer * layer, float scale, bool together) {
    if (!layer.device) {
        layer.device          = impl_->device;
        layer.pixelFormat     = kFormat;
        layer.framebufferOnly = YES;
        layer.opaque          = NO;
        const Cf<CGColorSpaceRef> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
        layer.colorspace = space.get();
    }
    layer.contentsScale           = scale;
    layer.drawableSize            = CGSizeMake(layer.bounds.size.width * scale, layer.bounds.size.height * scale);
    layer.presentsWithTransaction = together;
    const id<CAMetalDrawable> drawable = [layer nextDrawable];
    if (!drawable) return;
    const id<MTLCommandBuffer> commands = impl_->encode(sketch, drawable.texture, scale);
    if (!together) [commands presentDrawable:drawable];
    [commands commit];
    if (!together) return;
    [commands waitUntilScheduled];
    [drawable present];
}

}  // namespace cex::hud
