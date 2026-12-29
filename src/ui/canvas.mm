#include "canvas.hpp"

#include "../base/apple.h"
#include "../base/paths.hpp"

#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#include <list>
#include <unordered_map>

namespace cex::ui {
namespace {

CGRect  cg(const Rect & r) { return CGRectMake(r.x, r.y, r.w, r.h); }
Rect    from_cg(CGRect r) { return { static_cast<float>(r.origin.x), static_cast<float>(r.origin.y), static_cast<float>(r.size.width), static_cast<float>(r.size.height) }; }

CGColorSpaceRef srgb() {
    static const CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    return space;
}
Cf<CGColorRef> cg_color(Color c) {
    const CGFloat v[] = { c.r, c.g, c.b, c.a };
    return Cf<CGColorRef>(CGColorCreate(srgb(), v));
}
void set_fill(CGContextRef ctx, Color c) {
    CGContextSetFillColorSpace(ctx, srgb());
    const CGFloat v[] = { c.r, c.g, c.b, c.a };
    CGContextSetFillColor(ctx, v);
}
void set_stroke(CGContextRef ctx, Color c) {
    CGContextSetStrokeColorSpace(ctx, srgb());
    const CGFloat v[] = { c.r, c.g, c.b, c.a };
    CGContextSetStrokeColor(ctx, v);
}
void add_rounded(CGContextRef ctx, const Rect & r, float radius) {
    radius = std::min({ radius, r.w / 2, r.h / 2 });
    if (radius <= 0) return CGContextAddRect(ctx, cg(r));
    const Cf<CGPathRef> p(CGPathCreateWithRoundedRect(cg(r), radius, radius, nullptr));
    CGContextAddPath(ctx, p.get());
}

NSFontWeight ns_weight(Weight w) {
    switch (w) {
        case Weight::regular: return NSFontWeightRegular;
        case Weight::medium: return NSFontWeightMedium;
        case Weight::semibold: return NSFontWeightSemibold;
        case Weight::bold: return NSFontWeightBold;
    }
    return NSFontWeightRegular;
}
CTFontDescriptorRef font_file(const char * name) {
    NSArray * const files = CFBridgingRelease(CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)ns_url(resource_path(name))));
    return (__bridge_retained CTFontDescriptorRef)files.firstObject;
}
// The file has one set of outlines for all weights ("wght") and sizes ("opsz").
NSFont * inter_font(const Font & f) {
    const Cf<CTFontDescriptorRef> file(font_file("Inter.ttf"));
    if (!file) return [NSFont systemFontOfSize:f.size];
    NSDictionary * const digits = @{ (__bridge NSString *)kCTFontOpenTypeFeatureTag : @"tnum", (__bridge NSString *)kCTFontOpenTypeFeatureValue : @(f.digits) };
    NSDictionary * const style  = @{
        (__bridge NSString *)kCTFontVariationAttribute : @{ @(0x77676874) : @(f.inter), @(0x6f70737a) : @(std::clamp(f.size, 14.f, 32.f)) },
        (__bridge NSString *)kCTFontFeatureSettingsAttribute : @[ digits ],
    };
    const Cf<CTFontDescriptorRef> descriptor(CTFontDescriptorCreateCopyWithAttributes(file.get(), (__bridge CFDictionaryRef)style));
    return CFBridgingRelease(CTFontCreateWithFontDescriptor(descriptor.get(), f.size, nullptr));
}
NSFont * make_font(const Font & f) {
    if (f.inter > 0) return inter_font(f);
    if (f.cinzel)
        if (const Cf<CTFontDescriptorRef> file{ font_file("Cinzel.ttf") }) return CFBridgingRelease(CTFontCreateWithFontDescriptor(file.get(), f.size, nullptr));
    const auto weight = ns_weight(f.weight);
    if (f.mono) return [NSFont monospacedSystemFontOfSize:f.size weight:weight];
    if (f.digits) return [NSFont monospacedDigitSystemFontOfSize:f.size weight:weight];
    NSFont * const font = [NSFont systemFontOfSize:f.size weight:weight];
    if (!f.rounded) return font;
    return [NSFont fontWithDescriptor:[font.fontDescriptor fontDescriptorWithDesign:NSFontDescriptorSystemDesignRounded] ?: font.fontDescriptor size:f.size] ?: font;
}
NSCache<NSNumber *, NSFont *> * fonts() {
    static NSCache<NSNumber *, NSFont *> * const cache = [NSCache new];
    return cache;
}
NSFont * ns_font(const Font & f) {
    NSNumber * const key = @(static_cast<uint64_t>(f.inter * 8) << 32 | static_cast<uint64_t>(f.size * 64) << 8 | static_cast<uint64_t>(f.cinzel) << 5 | static_cast<uint64_t>(f.rounded) << 4 | static_cast<uint64_t>(f.weight) << 2 | static_cast<uint64_t>(f.mono) << 1 | static_cast<uint64_t>(f.digits));
    if (NSFont * font = [fonts() objectForKey:key]) return font;
    NSFont * const font = make_font(f);
    [fonts() setObject:font forKey:key];
    return font;
}

// Lines of text that the last frames used. A line costs about 15 µs to make, and most lines stay for many frames.
struct Line {
    std::shared_ptr<const __CTLine> line;
    float                           width = 0, ascent = 0, descent = 0;
};
class LineCache {
  public:
    const Line & get(std::string_view text, const Font & f, float max_width) {
        const float numbers[]{ f.size, f.inter, f.tracking };
        std::string key(reinterpret_cast<const char *>(numbers), sizeof numbers);
        key += static_cast<char>(f.cinzel << 6 | f.caps << 5 | f.rounded << 4 | static_cast<int>(f.weight) << 2 | f.mono << 1 | f.digits);
        key.append(reinterpret_cast<const char *>(&max_width), sizeof max_width).append(text);
        if (const auto it = index_.find(key); it != index_.end()) {
            lines_.splice(lines_.begin(), lines_, it->second);
            return it->second->second;
        }
        if (lines_.size() >= 1024) {
            index_.erase(lines_.back().first);
            lines_.pop_back();
        }
        lines_.emplace_front(std::move(key), make(text, f, max_width));
        index_.emplace(lines_.front().first, lines_.begin());
        return lines_.front().second;
    }
    void clear() { index_.clear(), lines_.clear(); }

  private:
    static Line make(std::string_view text, const Font & f, float max_width) {
        NSMutableDictionary * const attributes = [@{ NSFontAttributeName : ns_font(f), (__bridge NSString *)kCTForegroundColorFromContextAttributeName : @YES } mutableCopy];
        if (f.tracking != 0) attributes[(__bridge NSString *)kCTTrackingAttributeName] = @(f.tracking);
        const auto make_line = [&](NSString * s) {
            return Cf<CTLineRef>(CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)[[NSAttributedString alloc] initWithString:s attributes:attributes]));
        };
        Cf<CTLineRef> line = make_line(ns(text));
        CGFloat       ascent, descent, width = CTLineGetTypographicBounds(line.get(), &ascent, &descent, nullptr);
        if (max_width > 0 && width > static_cast<CGFloat>(max_width) + 0.5) {
            const auto dots = make_line(@"…");
            if (Cf<CTLineRef> cut{ CTLineCreateTruncatedLine(line.get(), static_cast<double>(max_width), kCTLineTruncationEnd, dots.get()) }) line = std::move(cut);
            width = CTLineGetTypographicBounds(line.get(), &ascent, &descent, nullptr);
        }
        if (f.caps) ascent = ns_font(f).capHeight, descent = 0;
        return { std::shared_ptr<const __CTLine>(line.release(), CfRelease{}), static_cast<float>(width), static_cast<float>(ascent), static_cast<float>(descent) };
    }
    std::list<std::pair<std::string, Line>>                                                 lines_;
    std::unordered_map<std::string_view, std::list<std::pair<std::string, Line>>::iterator> index_;
};
LineCache & lines() {
    static thread_local LineCache cache;
    return cache;
}

// The light of a symbol. The parts of its edge add up in linear colors, so thin light lines on a dark surface stay bright.
struct Ink {
    Ink(Color c, bool is_plain) : color(c), light(0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b), under(light > 0.45f ? 0.1f : 0.95f), plain(is_plain) {}
    // The coverage for a drawing that adds sRGB colors, as Core Graphics does.
    [[nodiscard]] float coverage(float a) const {
        if (plain) return a;
        return std::clamp((from_light(std::lerp(to_light(under), to_light(light), a)) - under) / (light - under), 0.f, 1.f);
    }
    Color color;
    float light, under;  // The luminance of the ink, and of the surfaces of a theme with such an ink.
    bool  plain;
};
// Draws a symbol into a picture of `w` × `h` pixels, with its visible part in the center.
Image draw_symbol(std::string_view name, float size, Weight weight, const Ink & ink, int w, int h, float scale) {
    // Next to a text with the same weight, a symbol looks thin. So it gets the next weight.
    const auto                         heavier = ink.plain ? weight : static_cast<Weight>(std::min(static_cast<int>(weight) + 1, static_cast<int>(Weight::bold)));
    NSImageSymbolConfiguration * const config  = [NSImageSymbolConfiguration configurationWithPointSize:static_cast<CGFloat>(size) weight:ns_weight(heavier)];
    NSImage * const                    symbol  = [[NSImage imageWithSystemSymbolName:ns(name) accessibilityDescription:nil] imageWithSymbolConfiguration:config];
    if (!symbol) return {};
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h)), black = pixels;
    {
        const Cf<CGContextRef> ctx(CGBitmapContextCreate(black.data(), static_cast<size_t>(w), static_cast<size_t>(h), 8, static_cast<size_t>(w) * 4, srgb(), static_cast<uint32_t>(kCGImageAlphaPremultipliedLast)));
        NSGraphicsContext * const before = NSGraphicsContext.currentContext;
        NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:ctx.get() flipped:NO];
        const CGSize  s = symbol.size;
        const CGFloat k = std::min({ static_cast<CGFloat>(scale), 0.92 * w / s.width, 0.92 * h / s.height });  // Wide symbols shrink.
        if (ink.plain) {  // The scale of the context lets macOS put the lines on whole pixels. Without it, they are on whole points, and the symbol is larger.
            CGContextTranslateCTM(ctx.get(), std::floor((w - s.width * k) / 2), std::floor((h - s.height * k) / 2)), CGContextScaleCTM(ctx.get(), k, k);
            [symbol drawInRect:NSMakeRect(0, 0, s.width, s.height)];
        } else {
            [symbol drawInRect:NSMakeRect((w - s.width * k) / 2, (h - s.height * k) / 2, s.width * k, s.height * k)];
        }
        NSGraphicsContext.currentContext = before;
    }
    struct Box {
        int left, top, right = -1, bottom = -1;
    };
    const auto coverage = [&](int x, int y) { return black[static_cast<size_t>(y * w + x)] >> 24; };
    const auto box_of   = [&](uint32_t least) {
        Box b{ w, h };
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (coverage(x, y) >= least) b = { std::min(b.left, x), std::min(b.top, y), std::max(b.right, x), std::max(b.bottom, y) };
        return b;
    };
    // What the user sees goes to the middle. On glass, a symbol with an odd size is half a pixel to the left and half a pixel down.
    const Box all = box_of(ink.plain ? 1 : 17), seen = ink.plain ? box_of(40) : all;
    if (seen.right < 0) return {};
    const int dx = std::clamp(ink.plain ? (w - 1 - seen.left - seen.right) >> 1 : (w - 1 - seen.left - seen.right) / 2, -all.left, w - 1 - all.right);
    const int dy = std::clamp(ink.plain ? (h - seen.top - seen.bottom) >> 1 : (h - 1 - seen.top - seen.bottom) / 2, -all.top, h - 1 - all.bottom);
    for (int y = all.top; y <= all.bottom; ++y)
        for (int x = all.left; x <= all.right; ++x) {
            const float a    = ink.coverage(static_cast<float>(coverage(x, y)) / 255) * 255;
            const auto  part = [a](float v) { return static_cast<uint32_t>(v * a + 0.5f); };
            pixels[static_cast<size_t>((y + dy) * w + x + dx)] = part(ink.color.r) | part(ink.color.g) << 8 | part(ink.color.b) << 16 | part(1) << 24;
        }
    return Image::from_rgba(pixels, w);
}
// Symbols that the last frames used. The first drawing of a symbol takes 0.5 ms.
std::unordered_map<std::string, Image> & symbols() {
    static thread_local std::unordered_map<std::string, Image> cache;
    return cache;
}

void draw_line(CGContextRef ctx, CTLineRef line, float x, float baseline) {
    CGContextSetTextMatrix(ctx, CGAffineTransformMakeScale(1, -1));
    CGContextSetTextPosition(ctx, x, baseline);
    CTLineDraw(line, ctx);
}

}  // namespace

NSFont * native_font(const Font & font) { return ns_font(font); }
float text_width(std::string_view text, const Font & font) { return text.empty() ? 0 : lines().get(text, font, 0).width; }

void drop_drawing_caches() {
    lines().clear();
    symbols().clear();
    [fonts() removeAllObjects];  // Core Graphics keeps pictures of all letters that a font drew, and an animation draws many.
}

// --- Text blocks ------------------------------------------------------------------------------------------------

struct TextBlock::Layout {
    struct Row {
        std::shared_ptr<const __CTLine> line;
        float                           x = 0, top = 0, height = 0, baseline = 0;
    };
    std::vector<Row>  rows;
    std::vector<Span> spans;
    std::string       text;
    NSString *        native = nil;
    float             width = 0, height = 0, left = 0;  // `left` is the start of the widest line.

    [[nodiscard]] CFIndex unit_at(size_t byte) const { return static_cast<CFIndex>(ns(std::string_view(text).substr(0, byte)).length); }
};

// The end of the line that starts at `at`. Core Text also breaks a line after a hyphen, but the design does this only at a
// space. Text without spaces, such as Japanese or a long address, keeps its breaks.
static CFIndex line_end(CTTypesetterRef setter, NSString * text, CFIndex at, float width) {
    const CFIndex end   = at + std::max<CFIndex>(CTTypesetterSuggestLineBreak(setter, at, static_cast<double>(width)), 1);
    const auto    space = [&](CFIndex i) { return [NSCharacterSet.whitespaceAndNewlineCharacterSet characterIsMember:[text characterAtIndex:static_cast<NSUInteger>(i)]]; };
    if (end >= static_cast<CFIndex>(text.length) || space(end - 1) || [text characterAtIndex:static_cast<NSUInteger>(end - 1)] > 127) return end;
    for (CFIndex i = end - 1; i > at; --i)
        if (space(i - 1)) return i;
    return end;
}

TextBlock::TextBlock(std::string_view text, const Font & font, Color color, float width, float line_height, int max_lines, Align align)
    : TextBlock({ Span{ std::string(text), font, color, kClear, false, false } }, width, line_height, max_lines, align) {}

TextBlock::TextBlock(std::vector<Span> spans, float width, float line_height, int max_lines, Align align) {
    auto out = std::make_shared<Layout>();
    NSMutableAttributedString * const all = [NSMutableAttributedString new];
    for (const Span & s : spans) {
        const auto color = cg_color(s.color);
        NSMutableDictionary * const attributes = [@{ NSFontAttributeName : ns_font(s.font), (__bridge NSString *)kCTForegroundColorAttributeName : (__bridge id)color.get() } mutableCopy];
        if (s.underline) attributes[(__bridge NSString *)kCTUnderlineStyleAttributeName] = @(kCTUnderlineStyleSingle);
        [all appendAttributedString:[[NSAttributedString alloc] initWithString:ns(s.text) attributes:attributes]];
        out->text += s.text;
    }
    out->spans  = std::move(spans);
    out->native = all.string;

    const Cf<CTTypesetterRef> setter(CTTypesetterCreateWithAttributedString((__bridge CFAttributedStringRef)all));
    const auto                length = static_cast<CFIndex>(all.length);
    float                     y = 0;
    for (CFIndex at = 0; at < length;) {
        CFIndex       n    = line_end(setter.get(), all.string, at, width) - at;
        const bool    last = max_lines > 0 && static_cast<int>(out->rows.size()) + 1 == max_lines && at + n < length;
        Cf<CTLineRef> line(CTTypesetterCreateLine(setter.get(), CFRangeMake(at, last ? length - at : n)));
        if (last) {
            const Cf<CTLineRef> dots(CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)[[NSAttributedString alloc] initWithString:@"…" attributes:[all attributesAtIndex:static_cast<NSUInteger>(at) effectiveRange:nil]]));
            if (Cf<CTLineRef> cut{ CTLineCreateTruncatedLine(line.get(), static_cast<double>(width), kCTLineTruncationEnd, dots.get()) }) line = std::move(cut);
            n = length - at;
        }
        CGFloat     ascent, descent, leading;
        const auto  w      = static_cast<float>(CTLineGetTypographicBounds(line.get(), &ascent, &descent, &leading) - CTLineGetTrailingWhitespaceWidth(line.get()));
        const float height = line_height > 0 ? line_height : std::round(static_cast<float>(ascent + descent + leading) * 1.1f);
        const float x      = align == Align::left ? 0 : (width - w) * (align == Align::center ? 0.5f : 1.f);
        out->rows.push_back({ std::shared_ptr<const __CTLine>(line.release(), CfRelease{}), x, y, height, y + (height + static_cast<float>(ascent - descent)) / 2 });
        out->width = std::max(out->width, w);
        out->left  = at == 0 ? x : std::min(out->left, x);
        y += height;
        at += n;
    }
    out->height = y;
    layout_     = std::move(out);
}
Size TextBlock::size() const { return { layout_->width, layout_->height }; }
int  TextBlock::lines() const { return static_cast<int>(layout_->rows.size()); }

std::vector<Rect> TextBlock::boxes(size_t from, size_t to) const {
    std::vector<Rect> out;
    const CFIndex     a = layout_->unit_at(from), b = layout_->unit_at(to);
    for (const auto & row : layout_->rows) {
        const CFRange r = CTLineGetStringRange(row.line.get());
        const CFIndex l = std::max(a, r.location), e = std::min(b, r.location + r.length);
        if (l >= e) continue;
        const auto x0 = static_cast<float>(CTLineGetOffsetForStringIndex(row.line.get(), l, nullptr)), x1 = static_cast<float>(CTLineGetOffsetForStringIndex(row.line.get(), e, nullptr));
        out.push_back({ row.x + std::min(x0, x1), row.top, std::abs(x1 - x0), row.height });
    }
    return out;
}

// --- Images and paths -------------------------------------------------------------------------------------------

Image::Image(CGImage * image) : image_(CGImageRetain(image), CGImageRelease) {}

Image Image::load(const std::string & path, int max_pixels) {
    const Cf<CGImageSourceRef> source(CGImageSourceCreateWithURL((__bridge CFURLRef)ns_url(path), nullptr));
    if (!source) return {};
    NSDictionary * const options = @{
        (__bridge NSString *)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
        (__bridge NSString *)kCGImageSourceCreateThumbnailWithTransform : @YES,
        (__bridge NSString *)kCGImageSourceShouldCacheImmediately : @YES,
        (__bridge NSString *)kCGImageSourceThumbnailMaxPixelSize : @(max_pixels ? max_pixels : 16384),
    };
    const Cf<CGImageRef> image(CGImageSourceCreateThumbnailAtIndex(source.get(), 0, (__bridge CFDictionaryRef)options));
    return image ? Image(image.get()) : Image();
}
Image Image::app_icon(const std::string & app, int pixels) {
    NSString * path = ns(app);
    if (!app.starts_with('/')) path = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:path].path;
    if (!path) return {};
    NSRect         box  = NSMakeRect(0, 0, pixels, pixels);  // The transform below makes a point a pixel.
    NSImage *      icon = [NSWorkspace.sharedWorkspace iconForFile:path];
    const CGImageRef image = [icon CGImageForProposedRect:&box context:nil hints:@{ NSImageHintCTM : [NSAffineTransform transform] }];
    return image ? Image(image) : Image();
}
Image Image::from_rgba(std::span<const uint32_t> pixels, int width) {
    const auto                 w = static_cast<size_t>(width), h = pixels.size() / w;
    const Cf<CFDataRef>        data(CFDataCreate(nullptr, reinterpret_cast<const uint8_t *>(pixels.data()), static_cast<CFIndex>(w * h * 4)));
    const Cf<CGDataProviderRef> provider(CGDataProviderCreateWithCFData(data.get()));
    const Cf<CGImageRef>       image(CGImageCreate(w, h, 8, 32, w * 4, srgb(), static_cast<uint32_t>(kCGImageAlphaPremultipliedLast), provider.get(), nullptr, false, kCGRenderingIntentDefault));
    return image ? Image(image.get()) : Image();
}
Image Image::draw(Size size, float scale, const Fn<void(Canvas &)> & f, bool opaque) {
    const float            w = std::max(std::round(size.w * scale), 1.f), h = std::max(std::round(size.h * scale), 1.f);
    const Cf<CGContextRef> context(CGBitmapContextCreate(nullptr, static_cast<size_t>(w), static_cast<size_t>(h), 8, 0, srgb(), static_cast<uint32_t>(opaque ? kCGImageAlphaNoneSkipLast : kCGImageAlphaPremultipliedLast)));
    if (!context) return {};
    CGContextSetAllowsFontSmoothing(context.get(), opaque);
    CGContextTranslateCTM(context.get(), 0, h);
    CGContextScaleCTM(context.get(), scale, -scale);
    Canvas canvas(context.get(), { 0, 0, size.w, size.h }, scale);
    f(canvas);
    return Image(Cf<CGImageRef>(CGBitmapContextCreateImage(context.get())).get());
}
Size Image::pixels() const { return image_ ? Size{ static_cast<float>(CGImageGetWidth(image_.get())), static_cast<float>(CGImageGetHeight(image_.get())) } : Size{}; }

Path::Path() : path_(CGPathCreateMutable(), CGPathRelease) {}
Path & Path::move(Point p) { return CGPathMoveToPoint(static_cast<CGMutablePathRef>(path_.get()), nullptr, p.x, p.y), *this; }
Path & Path::line(Point p) { return CGPathAddLineToPoint(static_cast<CGMutablePathRef>(path_.get()), nullptr, p.x, p.y), *this; }
Path & Path::curve(Point a, Point b, Point p) { return CGPathAddCurveToPoint(static_cast<CGMutablePathRef>(path_.get()), nullptr, a.x, a.y, b.x, b.y, p.x, p.y), *this; }
Path & Path::quad(Point c, Point p) { return CGPathAddQuadCurveToPoint(static_cast<CGMutablePathRef>(path_.get()), nullptr, c.x, c.y, p.x, p.y), *this; }
Path & Path::arc(Point c, float r, float from, float to, bool clockwise) { return CGPathAddArc(static_cast<CGMutablePathRef>(path_.get()), nullptr, c.x, c.y, r, from, to, !clockwise), *this; }
Path & Path::rect(Rect r, float radius) {
    radius = std::min({ radius, r.w / 2, r.h / 2 });
    return CGPathAddRoundedRect(static_cast<CGMutablePathRef>(path_.get()), nullptr, ui::cg(r), radius, radius), *this;
}
Path & Path::ellipse(Rect r) { return CGPathAddEllipseInRect(static_cast<CGMutablePathRef>(path_.get()), nullptr, ui::cg(r)), *this; }
Path & Path::close() { return CGPathCloseSubpath(static_cast<CGMutablePathRef>(path_.get())), *this; }

// --- Canvas -----------------------------------------------------------------------------------------------------

Canvas::Scope::~Scope() {
    if (!cg) return;
    if (layer) CGContextEndTransparencyLayer(cg);
    CGContextRestoreGState(cg);
}
Canvas::Canvas(Canvas & c, Point o, float k)
    : cg_(c.cg_), dirty_{ (c.dirty_.x - o.x) / k, (c.dirty_.y - o.y) / k, c.dirty_.w / k, c.dirty_.h / k }, scale_(c.scale_ * k), shadow_unit_(c.shadow_unit_ * k), unit_(cg_) {
    if (!cg_) return;
    CGContextSaveGState(cg_);
    CGContextTranslateCTM(cg_, o.x, o.y);
    CGContextScaleCTM(cg_, k, k);
}
Canvas::Scope Canvas::clip(Rect r, float radius) {
    if (cg_) {
        CGContextSaveGState(cg_);
        if (radius <= 0) {
            CGContextClipToRect(cg_, ui::cg(r));
        } else {
            add_rounded(cg_, r, radius);
            CGContextClip(cg_);
        }
    }
    return Scope(cg_);
}
Canvas::Scope Canvas::clip(const Path & p) {
    if (cg_) {
        CGContextSaveGState(cg_);
        CGContextAddPath(cg_, p.cg());
        CGContextClip(cg_);
    }
    return Scope(cg_);
}
Canvas::Scope Canvas::alpha(float a) {
    Scope s(cg_);
    if (cg_) {
        CGContextSaveGState(cg_);
        CGContextSetAlpha(cg_, a);
        CGContextBeginTransparencyLayerWithRect(cg_, CGContextGetClipBoundingBox(cg_), nullptr);
        s.layer = true;
    }
    return s;
}
Canvas::Scope Canvas::shadow(const Shadow & s) {
    if (cg_) {
        CGContextSaveGState(cg_);
        CGContextSetShadowWithColor(cg_, CGSizeMake(0, -s.dy * shadow_unit_), s.blur * shadow_unit_, cg_color(s.color).get());
    }
    return Scope(cg_);
}
Canvas::Scope Canvas::transform(Point o, float sx, float sy, float angle) {
    if (cg_) {
        CGContextSaveGState(cg_);
        CGContextTranslateCTM(cg_, o.x, o.y);
        CGContextRotateCTM(cg_, angle);
        CGContextScaleCTM(cg_, sx, sy);
        CGContextTranslateCTM(cg_, -o.x, -o.y);
    }
    return Scope(cg_);
}

namespace {
struct Pixels {
    size_t                w, h;
    std::vector<uint32_t> all = std::vector<uint32_t>(w * h);

    // Four pixels become one.
    void halve() {
        Pixels half{ w / 2, h / 2 };
        for (size_t y = 0; y < half.h; ++y) {
            const uint32_t * const a = &all[2 * w * y], * const b = a + w;
            uint32_t * const       to = &half.all[half.w * y];
            for (size_t x = 0; x < half.w; ++x) {
                const auto two = [&](int shift) {  // Channels, with the sum of the four pixels and the rounding.
                    const auto part = [&](uint32_t p) { return p >> shift & 0x00ff00ff; };
                    return part(a[2 * x]) + part(a[2 * x + 1]) + part(b[2 * x]) + part(b[2 * x + 1]) + 0x00020002;
                };
                to[x] = (two(0) >> 2 & 0x00ff00ff) | (two(8) << 6 & 0xff00ff00);
            }
        }
        *this = std::move(half);
    }
    // Each turn mixes a pixel with its two neighbors. A turn with the neighbors behind them is as strong as four turns. The pixels at the edge do not change.
    void blur(float sigma) {
        const long            turns = std::lround(2 * sigma * sigma), far = turns / 5, near = turns - 4 * far;
        std::vector<uint32_t> other = all;
        for (const size_t next : { size_t{ 4 }, 4 * w })
            for (long i = 0; i < near + far; ++i) {
                const size_t         step = i < near ? next : 2 * next, end = 4 * all.size() - step;
                const auto * const   from = reinterpret_cast<const uint8_t *>(all.data());
                auto * const         to   = reinterpret_cast<uint8_t *>(other.data());
                for (size_t at = step; at < end; ++at) to[at] = static_cast<uint8_t>((((from[at - step] + from[at + step]) >> 1) + from[at] + 1) >> 1);
                all.swap(other);
            }
    }
    void fade(float alpha) {
        const auto k = static_cast<uint32_t>(std::lround(256 * std::clamp(alpha, 0.f, 1.f)));
        for (uint32_t & p : all) p = ((p & 0x00ff00ff) * k >> 8 & 0x00ff00ff) | ((p >> 8 & 0x00ff00ff) * k & 0xff00ff00);
    }
};
}  // namespace
void Canvas::soften(Rect r, float blur, float alpha, const Fn<void()> & f) {
    if (!shows(r) || (blur <= 0 && alpha >= 1)) return f();
    // `f` draws the same sharp picture for each blur, always on the same pixels, so letters keep their shape and their place.
    const float edge = std::ceil(1.3f * blur) + 2, cell = 8 / scale_;
    const Rect  seen = from_cg(CGContextGetClipBoundingBox(cg_)).intersect(r).inset(-edge);
    const float x = std::floor(seen.x / cell) * cell, y = std::floor(seen.y / cell) * cell;
    const Rect  box{ x, y, std::ceil((seen.right() - x) / cell) * cell, std::ceil((seen.bottom() - y) / cell) * cell };
    Pixels      p{ static_cast<size_t>(std::lround(box.w * scale_)), static_cast<size_t>(std::lround(box.h * scale_)) };
    // The picture has the format of a window. CoreGraphics needs much longer when it must change the order of the channels.
    constexpr uint32_t kFormat = uint32_t{ kCGImageAlphaPremultipliedFirst } | uint32_t{ kCGBitmapByteOrder32Host };
    const auto         bitmap  = [&] { return Cf<CGContextRef>(CGBitmapContextCreate(p.all.data(), p.w, p.h, 8, 4 * p.w, srgb(), kFormat)); };
    if (const auto context = bitmap()) {
        CGContextSetAllowsFontSmoothing(context.get(), false);
        CGContextTranslateCTM(context.get(), -box.x * scale_, static_cast<CGFloat>(p.h) + box.y * scale_);
        CGContextScaleCTM(context.get(), scale_, -scale_);
        const auto before = std::tuple(std::exchange(cg_, context.get()), std::exchange(dirty_, box), std::exchange(shadow_unit_, scale_));
        f();
        std::tie(cg_, dirty_, shadow_unit_) = before;
    }
    // A large blur needs few pixels, so the cost is always small.
    float sigma = blur / 2 * scale_;
    for (; sigma > 2.4f; sigma = std::sqrt(sigma * sigma - 0.25f) / 2) p.halve();
    p.blur(sigma);
    p.fade(alpha);  // CoreGraphics needs ten times as long to draw a transparent picture.
    image(box, Image(Cf<CGImageRef>(CGBitmapContextCreateImage(bitmap().get())).get()), 0, Fit::stretch);
}

void Canvas::fill(Rect r, Color c, float radius) {
    if (!shows(r) || c.a <= 0) return;
    set_fill(cg_, c);
    if (radius <= 0) return CGContextFillRect(cg_, ui::cg(r));
    add_rounded(cg_, r, radius);
    CGContextFillPath(cg_);
}
void Canvas::fill(Rect r, const Gradient & g, float radius) {
    if (shows(r)) fill(Path().rect(r, radius), g);
}
void Canvas::dim(Rect r, Rect hole, float part) {
    if (!shows(r) || part <= 0) return;
    const CGRect sides[] = { ui::cg(Rect{ r.x, r.y, r.w, hole.y - r.y }), ui::cg(Rect{ r.x, hole.bottom(), r.w, r.bottom() - hole.bottom() }), ui::cg(Rect{ r.x, hole.y, hole.x - r.x, hole.h }), ui::cg(Rect{ hole.right(), hole.y, r.right() - hole.right(), hole.h }) };
    // An sRGB color is about 1.055 * light^(1 / 2.4) - 0.055. A black fill does the multiplication, and a difference the
    // subtraction. "Plus darker" is exact for black too, but it needs much more time.
    const float lost  = 1 - std::pow(1 - part, 1 / 2.4f);
    const auto  state = clip(r);
    set_fill(cg_, gray(0, lost));
    CGContextFillRects(cg_, sides, std::size(sides));
    CGContextSetBlendMode(cg_, kCGBlendModeDifference);
    set_fill(cg_, mix(kBlack, kWhite, 0.055f * lost));
    CGContextFillRects(cg_, sides, std::size(sides));
}
void Canvas::border(Rect r, const Border & b, float radius) {
    if (!shows(r) || b.color.a <= 0 || b.width <= 0) return;
    set_stroke(cg_, b.color);
    CGContextSetLineWidth(cg_, b.width);
    add_rounded(cg_, r.inset(b.width / 2), std::max(radius - b.width / 2, 0.f));
    CGContextStrokePath(cg_);
}
void Canvas::box(Rect r, Color c, const Border & b, float radius, const Shadow & s) {
    if (!shows(r.inset(-s.blur - std::abs(s.dy)))) return;
    if (s.blur > 0 || s.dy != 0) {
        {
            const auto scope = shadow(s);
            fill(r, Color{ c.r, c.g, c.b, 1 }, radius);
        }
        if (c.a >= 1) return border(r, b, radius);
    }
    fill(r, c, radius);
    border(r, b, radius);
}
void Canvas::line(Point a, Point b, Color c, const Stroke & s) { stroke(Path().move(a).line(b), c, s); }
void Canvas::fill(const Path & p, Color c, bool even_odd) {
    if (!cg_ || c.a <= 0) return;
    set_fill(cg_, c);
    CGContextAddPath(cg_, p.cg());
    even_odd ? CGContextEOFillPath(cg_) : CGContextFillPath(cg_);
}
void Canvas::fill(const Path & p, const Gradient & g) {
    if (!cg_) return;
    const CGFloat          v[] = { g.top.r, g.top.g, g.top.b, g.top.a, g.bottom.r, g.bottom.g, g.bottom.b, g.bottom.a };
    const Cf<CGGradientRef> gradient(CGGradientCreateWithColorComponents(srgb(), v, nullptr, 2));
    const CGRect           box = CGPathGetBoundingBox(p.cg());
    const auto             scope = clip(p);
    const CGPoint          end = g.horizontal ? CGPointMake(CGRectGetMaxX(box), box.origin.y) : CGPointMake(box.origin.x, CGRectGetMaxY(box));
    CGContextDrawLinearGradient(cg_, gradient.get(), box.origin, end, kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
}
void Canvas::stroke(const Path & p, Color c, const Stroke & s) {
    if (!cg_ || c.a <= 0) return;
    CGContextSaveGState(cg_);
    set_stroke(cg_, c);
    CGContextSetLineWidth(cg_, s.width);
    CGContextSetLineCap(cg_, s.round ? kCGLineCapRound : kCGLineCapButt);
    CGContextSetLineJoin(cg_, s.round ? kCGLineJoinRound : kCGLineJoinMiter);
    if (!s.dash.empty()) {
        const std::vector<CGFloat> dash(s.dash.begin(), s.dash.end());
        CGContextSetLineDash(cg_, 0, dash.data(), dash.size());
    }
    CGContextAddPath(cg_, p.cg());
    CGContextStrokePath(cg_);
    CGContextRestoreGState(cg_);
}

void Canvas::text(Rect box, std::string_view s, const Font & f, Color c, Align align) {
    if (s.empty() || c.a <= 0 || box.w <= 0 || !shows(box.inset(0, -4))) return;
    const Line & line = lines().get(s, f, box.w);
    const float  x    = align == Align::left ? box.x : align == Align::center ? box.x + (box.w - line.width) / 2 : box.right() - line.width;
    // The baseline is on a pixel, so the letters of all rows have the same sharpness.
    const float baseline = std::round((box.y + (box.h + line.ascent - line.descent) / 2) * scale_) / scale_;
    set_fill(cg_, c);
    draw_line(cg_, line.line.get(), x, baseline);
}
void Canvas::text(Rect box, std::string_view s, const Font & f, const Gradient & g, Align align) {
    const Rect all = box.inset(-4, -f.size / 2);
    if (s.empty() || box.w <= 0 || !shows(all)) return;
    // The letters are a mask for the color.
    const float baseline = std::round((box.y + (box.h + lines().get(s, f, box.w).ascent - lines().get(s, f, box.w).descent) / 2) * scale_) / scale_, high = static_cast<float>(ns_font(f).capHeight);
    const auto  bounds   = clip(all);
    const auto  layer    = alpha(1);
    text(box, s, f, kWhite, align);
    CGContextSetBlendMode(cg_, kCGBlendModeSourceIn);
    CGContextSaveGState(cg_);
    const CGFloat           v[] = { g.top.r, g.top.g, g.top.b, g.top.a, g.bottom.r, g.bottom.g, g.bottom.b, g.bottom.a };
    const Cf<CGGradientRef> gradient(CGGradientCreateWithColorComponents(srgb(), v, nullptr, 2));
    CGContextDrawLinearGradient(cg_, gradient.get(), CGPointMake(0, baseline - high), CGPointMake(0, baseline), kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CGContextRestoreGState(cg_);
}
void Canvas::text(Point at, const TextBlock & block) {
    const auto & l = *block.layout_;
    if (!shows({ at.x + l.left, at.y, std::max(l.width, 1.f) + 8, l.height })) return;
    size_t byte = 0;
    for (const Span & s : l.spans) {
        if (s.fill.a > 0)
            for (const Rect & r : block.boxes(byte, byte + s.text.size())) fill(r.moved(at.x, at.y).inset(-1.5f, 0.5f), s.fill, 3);
        byte += s.text.size();
    }
    for (const auto & row : l.rows)
        if (dirty_.touches({ at.x + l.left, at.y + row.top, l.width + 8, row.height })) draw_line(cg_, row.line.get(), at.x + row.x, std::round((at.y + row.baseline) * scale_) / scale_);
    byte = 0;
    for (const Span & s : l.spans) {
        if (s.strike)
            for (const Rect & r : block.boxes(byte, byte + s.text.size())) fill({ at.x + r.x, at.y + r.center().y, r.w, 1 }, fade(s.color, 0.8f));
        byte += s.text.size();
    }
}

void Canvas::symbol(Rect box, std::string_view name, float size, Color c, Weight weight, bool plain) {
    const int w = static_cast<int>(std::lround(box.w * scale_)), h = static_cast<int>(std::lround(box.h * scale_));
    if (name.empty() || c.a <= 0 || w <= 0 || h <= 0 || !shows(box)) return;
    const auto  byte = [](float v) { return std::lround(v * 255); };
    std::string key  = std::format("{}|{}|{}|{}x{}|{}|{},{},{}|{}", name, size, static_cast<int>(weight), w, h, scale_, byte(c.r), byte(c.g), byte(c.b), plain);
    auto &      all  = symbols();
    auto        it   = all.find(key);
    if (it == all.end()) {
        if (all.size() >= 512) all.clear();
        it = all.emplace(std::move(key), draw_symbol(name, size, weight, Ink(c, plain), w, h, scale_)).first;
    }
    // On whole pixels, so the picture keeps its sharp lines.
    image({ std::round(box.x * scale_) / scale_, std::round(box.y * scale_) / scale_, static_cast<float>(w) / scale_, static_cast<float>(h) / scale_ }, it->second, 0, Fit::stretch, c.a);
}

void Canvas::image(Rect r, const Image & image, float radius, Fit fit, float alpha) {
    if (!image || !shows(r)) return;
    const Size p = image.pixels();
    Rect       to = r;
    if (fit == Fit::fill || fit == Fit::contain) {
        const float k = fit == Fit::contain ? std::min(r.w / p.w, r.h / p.h) : std::max(r.w / p.w, r.h / p.h);
        to            = r.centered({ p.w * k, p.h * k });
    }
    const auto scope = clip(radius > 0 && fit == Fit::contain ? to : r, radius);
    CGContextSetAlpha(cg_, static_cast<CGFloat>(alpha));
    CGContextSetInterpolationQuality(cg_, fit == Fit::pixels ? kCGInterpolationNone : kCGInterpolationHigh);
    CGContextTranslateCTM(cg_, to.x, to.bottom());
    CGContextScaleCTM(cg_, 1, -1);
    CGContextDrawImage(cg_, CGRectMake(0, 0, to.w, to.h), image.cg());
}

}  // namespace cex::ui
