// Renders a local HTML file to a PNG with WebKit, without a window. Usage: snapshot PAGE.html OUT.png WIDTH HEIGHT
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

@interface Shot : NSObject <WKNavigationDelegate>
@property NSString * out;
@property NSSize size;
@end
@implementation Shot
- (void)webView:(WKWebView *)view didFinishNavigation:(WKNavigation *)n {
    NSString * const ready = @"await document.fonts.ready; await Promise.all([...document.images].map(i => i.decode().catch(() => 0))); await new Promise(r => setTimeout(r, 250)); return document.documentElement.scrollHeight;";
    [view callAsyncJavaScript:ready arguments:nil inFrame:nil inContentWorld:WKContentWorld.pageWorld completionHandler:^(id height, NSError * error) {
        if (error) NSLog(@"%@", error);
        printf("page height %.0f\n", [height doubleValue]);
        WKSnapshotConfiguration * const c = [WKSnapshotConfiguration new];
        c.rect = NSMakeRect(0, 0, self.size.width, self.size.height);
        c.snapshotWidth = @(self.size.width);
        [view takeSnapshotWithConfiguration:c completionHandler:^(NSImage * image, NSError * e) {
            if (!image) NSLog(@"%@", e), exit(1);
            NSBitmapImageRep * const b = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:self.size.width pixelsHigh:self.size.height bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
            NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithBitmapImageRep:b];
            NSGraphicsContext.currentContext.imageInterpolation = NSImageInterpolationHigh;
            [image drawInRect:NSMakeRect(0, 0, self.size.width, self.size.height)];
            [NSGraphicsContext.currentContext flushGraphics];
            const BOOL ok = [[[b bitmapImageRepByRetaggingWithColorSpace:NSColorSpace.sRGBColorSpace] representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:self.out atomically:YES];
            exit(ok ? 0 : 1);
        }];
    }];
}
@end
int main(int argc, char ** argv) {
    @autoreleasepool {
        if (argc != 5) return puts("Usage: snapshot PAGE.html OUT.png WIDTH HEIGHT"), 2;
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyProhibited;
        Shot * const s = [Shot new];
        s.out = @(argv[2]), s.size = NSMakeSize(atof(argv[3]), atof(argv[4]));
        WKWebView * const v = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, s.size.width, s.size.height)];
        v.navigationDelegate = s;
        NSURL * const page = [NSURL fileURLWithPath:@(argv[1])].absoluteURL;
        [v loadFileURL:page allowingReadAccessToURL:[NSURL fileURLWithPath:@"/"]];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ puts("no picture after 30 s"), exit(1); });
        [NSApp run];
    }
}
