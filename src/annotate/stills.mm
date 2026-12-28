#include "stills.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"
#include "../base/text.hpp"
#include "ink.hpp"

#import <AVFoundation/AVFoundation.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace cex::annotate {
namespace {

using ui::Canvas, ui::Color, ui::Image, ui::Path, ui::Point, ui::Rect, ui::Size;

constexpr int   kMaxEdge = 1920, kMaxSheet = 4096;
constexpr Size  kCell    = { 560, 315 };
constexpr float kPad = 12, kHeader = 48;
constexpr auto  kDisc = 0x0e1014;

// One point of the canvas is one pixel.
Image draw(Size size, const Fn<void(Canvas &)> & f) { return Image::draw(size, 1, f, true); }
// `size` or smaller, with the same proportions.
Size fit(Size image, Size size) {
    const float k = std::min({ 1.f, size.w / image.w, size.h / image.h });
    return { std::max(1.f, std::round(image.w * k)), std::max(1.f, std::round(image.h * k)) };
}
// A bold line. The cache of `Canvas::text` belongs to the main thread, so this makes its own text.
ui::TextBlock label(std::string_view s, float size, Color color, float width = 200) { return { s, { .size = size, .weight = ui::Weight::bold }, color, width, 2 * size, 1 }; }
void          draw_center(Canvas & c, Point middle, const ui::TextBlock & s) { c.text({ middle.x - s.size().w / 2, middle.y - s.size().h / 2 }, s); }

Path smooth(std::span<const Point> p) {
    Path out;
    out.move(p[0]);
    for (size_t i = 1; i + 1 < p.size(); ++i) out.quad(p[i], { (p[i].x + p[i + 1].x) / 2, (p[i].y + p[i + 1].y) / 2 });
    return std::move(out.line(p.back()));
}

struct Disc {
    Point at;
    float r;
};
// The number of a mark is outside of a corner, or else next to an edge, where it covers no other number.
Point place(const Rect & mark, float r, Size size, std::span<const Disc> others) {
    const auto  inside = [r](float v, float limit) { return limit <= 2 * r + 4 ? limit / 2 : std::clamp(v, r + 2, limit - r - 2); };
    const auto  fits   = [&](Point p) { return p == Point{ inside(p.x, size.w), inside(p.y, size.h) }; };
    const auto  is_free = [&](Point p) { return std::ranges::none_of(others, [&](const Disc & d) { return std::hypot(p.x - d.at.x, p.y - d.at.y) < r + d.r + 4; }); };
    const float left = mark.x - r - 2, right = mark.right() + r + 2, above = mark.y - r - 2, below = mark.bottom() + r + 2, x = inside(mark.x + r, size.w), y = inside(mark.y + r, size.h);
    const Point places[] = { { left, above }, { right, above }, { left, below }, { right, below }, { x, above }, { x, below }, { left, y }, { right, y } };
    for (const Point p : places)
        if (fits(p) && is_free(p)) return p;
    const auto first = std::ranges::find_if(places, fits);
    Point      p     = first != std::end(places) ? *first : Point{ inside(left, size.w), inside(above, size.h) };
    // If all of them are taken, the next free place to the right, and then in the next row.
    for (size_t i = 0; i < 64 && !is_free(p); ++i) {
        p.x += 2 * r + 4;
        if (p.x > size.w - r - 2) p = { r + 2, p.y + 2 * r + 4 };
        if (p.y > size.h - r - 2) p.y = r + 2;
    }
    return { inside(p.x, size.w), inside(p.y, size.h) };
}

bool write_png(const Image & image, const std::string & path) {
    NSMutableData * const           data = [NSMutableData data];
    const Cf<CGImageDestinationRef> to(CGImageDestinationCreateWithData((__bridge CFMutableDataRef)data, (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr));
    if (!to || !image) return false;
    // For a picture of a screen, the filters of PNG need twice the time and make a larger file.
    NSDictionary * const png = @{ (id)kCGImagePropertyPNGCompressionFilter : @(IMAGEIO_PNG_FILTER_NONE) };
    CGImageDestinationAddImage(to.get(), image.cg(), (__bridge CFDictionaryRef)@{ (id)kCGImagePropertyPNGDictionary : png });
    return CGImageDestinationFinalize(to.get()) && write_file(path, { static_cast<const char *>(data.bytes), data.length });
}

Image frame_at(AVAssetImageGenerator * frames, int64_t ms, dispatch_time_t limit) {
    const dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block Image              out;
    // There is no frame after the end of the movie.
    [frames generateCGImageAsynchronouslyForTime:CMTimeMinimum(CMTimeMake(std::max<int64_t>(ms, 0), 1000), frames.asset.duration) completionHandler:^(CGImageRef image, CMTime, NSError *) {
        if (image) out = Image(image);
        dispatch_semaphore_signal(done);
    }];
    return dispatch_semaphore_wait(done, limit) == 0 ? out : Image();
}

}  // namespace

Image draw_still(const Image & frame, const Still & still) {
    const Box &  crop = still.crop;
    const double w = double(frame.pixels().w), h = double(frame.pixels().h), x0 = std::floor(crop.x0 * w), y0 = std::floor(crop.y0 * h);
    const Rect   part{ float(x0), float(y0), float(std::ceil(crop.x1 * w) - x0), float(std::ceil(crop.y1 * h) - y0) };  // In whole pixels.
    const Size   size = fit(part.size(), { kMaxEdge, kMaxEdge });
    const double kx = double(size.w) / double(part.w), ky = double(size.h) / double(part.h);
    const auto   at = [&](double x, double y) { return Point{ float((x * w - x0) * kx), float((y * h - y0) * ky) }; };

    return draw(size, [&](Canvas & c) {
        const Cf<CGImageRef> cut(CGImageCreateWithImageInRect(frame.cg(), CGRectMake(part.x, part.y, part.w, part.h)));
        c.image({ 0, 0, size.w, size.h }, Image(cut.get()), 0, size == part.size() ? ui::Fit::pixels : ui::Fit::stretch);
        for (const Stroke & s : still.strokes) {
            std::vector<Point> points;
            for (const Dot & d : s.points) points.push_back(at(double(d.x) / kScale, double(d.y) / kScale));
            const float width = float(std::max(1., s.width * w * kx / double(std::max<int64_t>(s.fw, 1))));
            const Color color = s.laser() ? kLaserColor : kPenColor;
            if (points.size() > 1) c.stroke(smooth(points), color, { .width = width });
            if (const float r = std::max(width / 2, 1.5f); points.size() == 1) c.fill(Path().ellipse({ points[0].x - r, points[0].y - r, 2 * r, 2 * r }), color);
        }
        std::vector<Disc> numbers;
        for (const Badge & b : still.badges) {
            const size_t n = count_chars(b.label);
            const float  r = std::max(11.f, std::min(size.w, size.h) * 0.023f) * std::min(1.6f, 1 + 0.22f * float(n - 1));
            const Point  a = at(b.box.x0, b.box.y0), z = at(b.box.x1, b.box.y1), p = place({ a.x, a.y, z.x - a.x, z.y - a.y }, r, size, numbers);
            const Path   disc = std::move(Path().ellipse({ p.x - r, p.y - r, 2 * r, 2 * r }));
            c.fill(disc, ui::rgb(kDisc, .93f));
            c.stroke(disc, ui::gray(255, .96f), { .width = std::max(1.5f, 0.14f * r) });
            draw_center(c, p, label(b.label, r * (n > 1 ? .92f : 1.18f), ui::kWhite));
            numbers.push_back({ p, r });
        }
    });
}

Image draw_sheet(std::span<const Cell> cells, std::string_view title) {
    const size_t n = cells.size(), columns = n <= 1 ? 1 : n <= 4 ? 2 : n <= 9 ? 3 : 4;
    const float  across = float(columns), down = float((n + columns - 1) / columns);
    const float  k      = std::min(1.f, (kMaxSheet - kHeader - (down + 1) * kPad) / (down * kCell.h));
    const Size   cell   = { std::floor(kCell.w * k), std::floor(kCell.h * k) };
    if (cells.empty() || cell.h < 16) return {};
    const Size size = { across * (cell.w + kPad) + kPad, kHeader + down * (cell.h + kPad) + kPad };
    return draw(size, [&](Canvas & c) {
        c.fill({ 0, 0, size.w, size.h }, ui::rgb(0x121316));
        c.text({ 24, 6 }, label(title, 19, ui::rgb(0xc2c9d6, .94f), size.w - 48));
        for (size_t i = 0; i < n; ++i) {
            const Size  p = cells[i].image.pixels();
            const float s = std::min(cell.w / p.w, cell.h / p.h);
            const Rect  r = Rect{ kPad + float(i % columns) * (cell.w + kPad), kHeader + kPad + float(i / columns) * (cell.h + kPad), cell.w, cell.h }.centered({ p.w * s, p.h * s });
            const float radius = std::min(10.f, 0.06f * std::min(r.w, r.h));
            c.image(r, cells[i].image, radius, ui::Fit::stretch);
            c.stroke(Path().rect(r, radius), ui::gray(255, .13f));
            const auto  number = label(cells[i].label, 12.5f, ui::gray(255, .96f));
            const Rect  pill{ r.x + 8, r.y + 8, std::max(22.f, number.size().w + 16), 22 };
            c.fill(pill, ui::rgb(kDisc, .86f), 11);
            c.stroke(Path().rect(pill, 11), ui::gray(255, .22f));
            draw_center(c, pill.center(), number);
        }
    });
}

Task<Drawn> draw_stills(StillJob job, std::stop_token stop) {
    co_await background();
    AVAssetImageGenerator * const frames = [AVAssetImageGenerator assetImageGeneratorWithAsset:[AVURLAsset URLAssetWithURL:ns_url(job.video) options:nil]];
    frames.requestedTimeToleranceBefore = frames.requestedTimeToleranceAfter = CMTimeMake(50, 1000);
    const std::stop_callback cancel(stop, [frames] { [frames cancelAllCGImageGeneration]; });
    const dispatch_time_t    limit = dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC);
    const size_t             n     = job.stills.size();
    std::vector<Image>       small(n);
    // Four pictures at the same time, because a frame of a large screen takes 60 MB.
    std::atomic<size_t> next = 0;
    const auto          work = [&] {
        for (size_t i; (i = next++) < n && !stop.stop_requested();) {
            @autoreleasepool {
                const Still & still = job.stills[i];
                const Image   frame = frame_at(frames, still.t - job.video_offset_ms, limit);
                const Image   image = frame ? draw_still(frame, still) : Image();
                if (!write_png(image, job.folder + "/" + still.file)) continue;
                const Size size = fit(image.pixels(), kCell);
                small[i]        = draw(size, [&](Canvas & c) { c.image({ 0, 0, size.w, size.h }, image, 0, ui::Fit::stretch); });
            }
        }
    };
    dispatch_apply(4, DISPATCH_APPLY_AUTO, ^(size_t) { work(); });

    Drawn             out;
    std::vector<Cell> cells;
    for (size_t i = 0; i < n; ++i)
        if (small[i]) out.files.push_back(job.stills[i].file), cells.push_back({ std::to_string(i + 1), small[i] });
    out.sheet = !cells.empty() && !stop.stop_requested() && write_png(draw_sheet(cells, job.title), std::format("{}/{}", job.folder, kContactSheet));
    co_await main_thread();
    co_return out;
}

}  // namespace cex::annotate
