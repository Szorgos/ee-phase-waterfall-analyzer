/**
 * @file video_platform_mac.mm
 * @brief A kis képek macOS-es része (video_platform.hpp): ImageIO, a videófolyamat sora (film_queue.h).
 */
#include "video_platform.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <pthread/qos.h>

#include "film_queue.h"

namespace aq_video::platform {

namespace {
std::string jpeg(CGImageRef image) {
    if (!image) return {};
    NSMutableData* out = [NSMutableData new];
    std::string s;
    if (CGImageDestinationRef d = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)out, CFSTR("public.jpeg"), 1, nullptr)) {
        CGImageDestinationAddImage(d, image, (__bridge CFDictionaryRef)@{ (__bridge NSString*)kCGImageDestinationLossyCompressionQuality : @0.78 });
        if (CGImageDestinationFinalize(d)) s.assign(static_cast<const char*>(out.bytes), out.length);
        CFRelease(d);
    }
    CGImageRelease(image);
    return s;
}
} // namespace

std::filesystem::path thumbDir() {
    NSString* c = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
    return std::filesystem::path((c ?: NSTemporaryDirectory()).UTF8String) / "Aqulify" / "video-kepek";
}
bool makePrivateDir(const std::filesystem::path& dir) {
    return [NSFileManager.defaultManager createDirectoryAtPath:@(dir.c_str()) withIntermediateDirectories:YES attributes:@{ NSFilePosixPermissions : @0700 } error:nil];
}

std::string jpegFromRgb(const unsigned char* rgb, int w, int h) {
    @autoreleasepool {
        NSData* px = [NSData dataWithBytes:rgb length:static_cast<size_t>(w) * static_cast<size_t>(h) * 3];
        CGDataProviderRef p = CGDataProviderCreateWithCFData((__bridge CFDataRef)px);
        CGColorSpaceRef c = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGImageRef i = CGImageCreate(static_cast<size_t>(w), static_cast<size_t>(h), 8, 24, static_cast<size_t>(w) * 3, c,
                                     static_cast<CGBitmapInfo>(kCGImageAlphaNone), p, nullptr, false, kCGRenderingIntentDefault);
        CGColorSpaceRelease(c);
        CGDataProviderRelease(p);
        return jpeg(i);
    }
}
std::string jpegFromFile(const std::string& file, int side) {
    @autoreleasepool {
        CGImageSourceRef s = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(file.c_str())], nullptr);
        if (!s) return {};
        CGImageRef i = CGImageSourceCreateThumbnailAtIndex(s, 0, (__bridge CFDictionaryRef)@{
            (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
            (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform : @YES,
            (__bridge NSString*)kCGImageSourceThumbnailMaxPixelSize : @(side) });
        CFRelease(s);
        return jpeg(i);
    }
}

void backgroundThread() { pthread_set_qos_class_self_np(QOS_CLASS_BACKGROUND, 0); }
// Ugyanaz a sor, amelyen a Thumbs megszűnik: egy kései válasz így nem találkozhat a megszűnésével
void post(std::function<void()> fn) { dispatch_async(filmQueue(), ^{ fn(); }); }

} // namespace aq_video::platform
