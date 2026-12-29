#pragma once
// Helyettesítő Apple-fejléc, csak szintaktikai átnézéshez (clang -fsyntax-only, Linuxon). Csak az van benne, amit a próbaprogram
// használ; az IOSurface, a CGL és az NSXPC sorai a nyilvános SDK-fejlécek szerint. Futtatható program nem készül belőle.
#include <cstddef>
#include <cstdint>
#include <sys/types.h>
#pragma clang assume_nonnull begin
typedef signed char BOOL_; typedef bool BOOL; typedef long NSInteger; typedef unsigned long NSUInteger; typedef double CGFloat; typedef int32_t OSStatus; typedef uint32_t UInt32, OSType; typedef int kern_return_t;
#define nil nullptr
#define YES __objc_yes
#define NO __objc_no
#define NS_RETURNS_INNER_POINTER __attribute__((objc_returns_inner_pointer))
enum { noErr = 0 };
struct CGPoint { CGFloat x, y; }; struct CGSize { CGFloat width, height; }; struct CGRect { CGPoint origin; CGSize size; };
typedef CGRect NSRect; typedef CGSize NSSize;
CGRect CGRectMake(CGFloat, CGFloat, CGFloat, CGFloat); NSRect NSMakeRect(CGFloat, CGFloat, CGFloat, CGFloat); CGFloat NSMidX(NSRect); CGFloat NSMidY(NSRect);
#define MIN(a, b) ((a) < (b) ? (a) : (b))
@class NSString, NSError, NSDate; @class NSArray<__covariant T>;
@protocol NSObject @end
@protocol NSSecureCoding @end
@protocol NSCopying @end
__attribute__((objc_root_class)) @interface NSObject <NSObject> + (instancetype)new; + (instancetype)alloc; - (instancetype)init; - (id)copy; @end
@interface NSString : NSObject <NSCopying>
@property(readonly) NSUInteger length; @property(readonly) const char* UTF8String;
+ (nullable instancetype)stringWithUTF8String:(const char*)s; + (instancetype)stringWithFormat:(NSString*)f, ... __attribute__((format(__NSString__, 1, 2)));
- (NSString*)stringByReplacingOccurrencesOfString:(NSString*)a withString:(NSString*)b; - (BOOL)isEqualToString:(NSString*)s; - (BOOL)containsString:(NSString*)s;
- (NSArray<NSString*>*)componentsSeparatedByCharactersInSet:(id)c;
@end
@interface NSSimpleCString : NSString @end
@interface NSConstantString : NSSimpleCString @end
@interface NSNumber : NSObject @property(readonly) double doubleValue; @property(readonly) BOOL boolValue; @property(readonly) int intValue;
+ (NSNumber*)numberWithInt:(int)v; + (NSNumber*)numberWithDouble:(double)v; + (NSNumber*)numberWithFloat:(float)v; + (NSNumber*)numberWithBool:(BOOL)v; + (NSNumber*)numberWithUnsignedInt:(unsigned)v; + (NSNumber*)numberWithLong:(long)v;
+ (NSNumber*)numberWithUnsignedLong:(unsigned long)v; + (NSNumber*)numberWithUnsignedLongLong:(unsigned long long)v; + (NSNumber*)numberWithLongLong:(long long)v; @end
@interface NSArray<__covariant T> : NSObject @property(readonly) NSUInteger count; - (T)objectAtIndexedSubscript:(NSUInteger)i; + (instancetype)arrayWithObjects:(const id _Nonnull[_Nullable])o count:(NSUInteger)n; - (NSString*)componentsJoinedByString:(NSString*)s; @end
@interface NSDictionary<__covariant K, __covariant V> : NSObject - (nullable V)objectForKeyedSubscript:(K)k; + (instancetype)dictionaryWithObjects:(const V _Nonnull[_Nullable])o forKeys:(const K<NSCopying> _Nonnull[_Nullable])k count:(NSUInteger)n; @end
@interface NSMutableDictionary<K, V> : NSDictionary<K, V> - (void)setObject:(nullable V)o forKeyedSubscript:(K<NSCopying>)k; @end
@interface NSObject (Kieg) - (BOOL)isKindOfClass:(Class)c; + (Class)class; - (void)setValue:(nullable id)v forKey:(NSString*)k; @end
@interface NSNull : NSObject @property(class, readonly) NSNull* null; @end
@interface NSData : NSObject @property(readonly) NSUInteger length; @property(readonly) const void* bytes; @end
@interface NSError : NSObject @property(readonly) NSString* localizedDescription; @end
@interface NSJSONSerialization : NSObject + (nullable NSData*)dataWithJSONObject:(id)o options:(NSUInteger)p error:(NSError* _Nullable* _Nullable)e; @end
@interface NSCharacterSet : NSObject @property(class, readonly) NSCharacterSet* newlineCharacterSet; @end
@interface NSTimer : NSObject + (NSTimer*)scheduledTimerWithTimeInterval:(double)t repeats:(BOOL)r block:(void (^)(NSTimer*))b; - (void)invalidate; @end
@interface NSNotification : NSObject @end
NSString* NSTemporaryDirectory(void); NSString* NSStringFromSize(NSSize); void NSLog(NSString* f, ...) __attribute__((format(__NSString__, 1, 2)));
// ---- NSXPC
@interface NSXPCInterface : NSObject + (NSXPCInterface*)interfaceWithProtocol:(Protocol*)p; @end
@interface NSXPCConnection : NSObject
- (instancetype)initWithServiceName:(NSString*)s; @property(nullable, retain) NSXPCInterface *exportedInterface, *remoteObjectInterface; @property(nullable, retain) id exportedObject;
@property(readonly, retain) id remoteObjectProxy; - (id)remoteObjectProxyWithErrorHandler:(void (^)(NSError* error))h; @property(nullable, copy) void (^interruptionHandler)(void); @property(nullable, copy) void (^invalidationHandler)(void);
- (void)resume; - (void)invalidate; + (nullable NSXPCConnection*)currentConnection; @property(readonly) pid_t processIdentifier; @end
@class NSXPCListener;
@protocol NSXPCListenerDelegate <NSObject> @optional - (BOOL)listener:(NSXPCListener*)l shouldAcceptNewConnection:(NSXPCConnection*)c; @end
@interface NSXPCListener : NSObject + (NSXPCListener*)serviceListener; @property(nullable, weak) id<NSXPCListenerDelegate> delegate; - (void)resume; @end
// ---- dispatch
#define DISPATCH_TIME_NOW 0ull
#define NSEC_PER_SEC 1000000000ull
#define DISPATCH_QUEUE_SERIAL nullptr
@protocol OS_dispatch_queue <NSObject> @end
@protocol OS_dispatch_source <NSObject> @end
typedef NSObject<OS_dispatch_queue>* dispatch_queue_t; typedef NSObject<OS_dispatch_source>* dispatch_source_t; typedef uint64_t dispatch_time_t;
dispatch_time_t dispatch_time(dispatch_time_t, int64_t); void dispatch_after(dispatch_time_t, dispatch_queue_t, void (^)(void)); void dispatch_async(dispatch_queue_t, void (^)(void)); dispatch_queue_t dispatch_get_main_queue(void);
dispatch_queue_t dispatch_queue_create(const char* _Nullable, void* _Nullable); extern int _dst_signal;
#define DISPATCH_SOURCE_TYPE_SIGNAL (&_dst_signal)
dispatch_source_t dispatch_source_create(int*, uintptr_t, uintptr_t, dispatch_queue_t _Nullable); void dispatch_source_set_event_handler(dispatch_source_t, void (^ _Nullable)(void)); void dispatch_resume(id);
// ---- IOSurface
typedef struct __attribute__((objc_bridge(id))) __IOSurface* IOSurfaceRef; typedef uint32_t IOSurfaceLockOptions; enum { kIOSurfaceLockReadOnly = 1 };
typedef NSString* IOSurfacePropertyKey; extern IOSurfacePropertyKey IOSurfacePropertyKeyWidth, IOSurfacePropertyKeyHeight, IOSurfacePropertyKeyBytesPerElement, IOSurfacePropertyKeyPixelFormat;
@interface IOSurface : NSObject <NSSecureCoding>
- (nullable instancetype)initWithProperties:(NSDictionary<IOSurfacePropertyKey, id>*)p; - (kern_return_t)lockWithOptions:(IOSurfaceLockOptions)o seed:(nullable uint32_t*)s; - (kern_return_t)unlockWithOptions:(IOSurfaceLockOptions)o seed:(nullable uint32_t*)s;
@property(readonly) NSInteger width, height, bytesPerRow; @property(readonly) void* baseAddress NS_RETURNS_INNER_POINTER; @property(readonly, getter=isInUse) BOOL inUse; @end
// ---- OpenGL
typedef unsigned GLuint, GLenum; typedef int GLint, GLsizei; typedef unsigned char GLubyte; typedef struct _CGLContextObject* CGLContextObj; typedef struct _CGLPixelFormatObject* CGLPixelFormatObj;
typedef enum _CGLPixelFormatAttribute { kCGLPFAAccelerated = 73, kCGLPFAAllowOfflineRenderers = 96, kCGLPFAOpenGLProfile = 99 } CGLPixelFormatAttribute; typedef enum _CGLOpenGLProfile { kCGLOGLPVersion_3_2_Core = 0x3200 } CGLOpenGLProfile;
typedef enum _CGLError { kCGLNoError = 0 } CGLError;
CGLError CGLChoosePixelFormat(const CGLPixelFormatAttribute* a, CGLPixelFormatObj _Nullable* _Nonnull p, GLint* n); CGLError CGLCreateContext(CGLPixelFormatObj p, CGLContextObj _Nullable s, CGLContextObj _Nullable* _Nonnull c);
CGLError CGLDestroyPixelFormat(CGLPixelFormatObj); CGLError CGLSetCurrentContext(CGLContextObj _Nullable); CGLError CGLDestroyContext(CGLContextObj); const char* CGLErrorString(CGLError);
CGLError CGLTexImageIOSurface2D(CGLContextObj, GLenum, GLenum, GLsizei, GLsizei, GLenum, GLenum, IOSurfaceRef, GLuint);
enum { GL_RENDERER = 0x1F01, GL_VERSION = 0x1F02, GL_TEXTURE_RECTANGLE = 0x84F5, GL_RGBA8 = 0x8058, GL_BGRA = 0x80E1, GL_UNSIGNED_INT_8_8_8_8_REV = 0x8367, GL_FRAMEBUFFER = 0x8D40, GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_FRAMEBUFFER_COMPLETE = 0x8CD5 };
const GLubyte* glGetString(GLenum); void glGenTextures(GLsizei, GLuint*); void glBindTexture(GLenum, GLuint); void glGenFramebuffers(GLsizei, GLuint*); void glBindFramebuffer(GLenum, GLuint); void glFramebufferTexture2D(GLenum, GLenum, GLenum, GLuint, GLint);
GLenum glCheckFramebufferStatus(GLenum); void glDeleteFramebuffers(GLsizei, const GLuint*); void glDeleteTextures(GLsizei, const GLuint*); void glFlush(void);
// ---- ablak, rétegek, webes nézet
typedef struct CGColor* CGColorRef; @interface NSColor : NSObject + (NSColor*)colorWithSRGBRed:(CGFloat)r green:(CGFloat)g blue:(CGFloat)b alpha:(CGFloat)a; @property(class, readonly) NSColor* blackColor; @property(readonly) CGColorRef CGColor; @end
extern NSString* const kCAGravityResize;
@interface CALayer : NSObject + (instancetype)layer; @property CGRect frame; @property(copy) NSString* contentsGravity; @property CGFloat contentsScale; @property(nullable, strong) id contents; @property(nullable) CGColorRef backgroundColor; - (void)addSublayer:(CALayer*)l; @end
@interface CATransaction : NSObject + (void)begin; + (void)commit; + (void)flush; @property(class) BOOL disableActions; @end
enum { NSViewWidthSizable = 2, NSViewHeightSizable = 16 };
@interface NSView : NSObject - (instancetype)initWithFrame:(NSRect)f; @property NSRect frame, bounds; @property BOOL wantsLayer; @property(nullable, strong) CALayer* layer; @property NSUInteger autoresizingMask; - (void)addSubview:(NSView*)v; @end
enum { NSWindowStyleMaskTitled = 1, NSWindowStyleMaskClosable = 2, NSWindowStyleMaskResizable = 8, NSBackingStoreBuffered = 2, NSWindowCollectionBehaviorFullScreenPrimary = 128, NSApplicationActivationPolicyRegular = 0 };
@protocol NSWindowDelegate <NSObject> @optional - (void)windowDidEnterFullScreen:(NSNotification*)n; - (void)windowDidExitFullScreen:(NSNotification*)n; @end
@interface NSWindow : NSObject - (instancetype)initWithContentRect:(NSRect)r styleMask:(NSUInteger)s backing:(NSUInteger)b defer:(BOOL)d; @property(copy) NSString* title; @property BOOL releasedWhenClosed; @property(nullable, weak) id<NSWindowDelegate> delegate;
@property NSUInteger collectionBehavior; @property(strong) NSColor* backgroundColor; @property(nullable, strong) NSView* contentView; @property(readonly) NSRect frame; @property(readonly) CGFloat backingScaleFactor; - (void)makeKeyAndOrderFront:(nullable id)s; - (void)toggleFullScreen:(nullable id)s; @end
@interface NSScreen : NSObject @property(class, readonly, nullable) NSScreen* mainScreen; @property(readonly) NSRect visibleFrame; @end
@protocol NSApplicationDelegate <NSObject> @optional - (void)applicationDidFinishLaunching:(NSNotification*)n; @end
@interface NSApplication : NSObject @property(class, readonly) NSApplication* sharedApplication; @property(nullable, weak) id<NSApplicationDelegate> delegate; - (BOOL)setActivationPolicy:(NSInteger)p; - (void)activateIgnoringOtherApps:(BOOL)f; - (void)run; @end
extern NSApplication* NSApp;
@class WKUserContentController; @interface WKScriptMessage : NSObject @property(readonly) id body; @end
@protocol WKScriptMessageHandler <NSObject> - (void)userContentController:(WKUserContentController*)u didReceiveScriptMessage:(WKScriptMessage*)m; @end
@interface WKUserContentController : NSObject - (void)addScriptMessageHandler:(id<WKScriptMessageHandler>)h name:(NSString*)n; @end
@interface WKWebViewConfiguration : NSObject @property(strong) WKUserContentController* userContentController; @end
@interface WKWebView : NSView - (instancetype)initWithFrame:(CGRect)f configuration:(WKWebViewConfiguration*)c; - (nullable id)loadHTMLString:(NSString*)s baseURL:(nullable id)u; - (void)evaluateJavaScript:(NSString*)s completionHandler:(void (^_Nullable)(id _Nullable, NSError* _Nullable))h; @end
// ---- hang, óra
typedef struct OpaqueAudioComponent* AudioComponent; typedef struct ComponentInstanceRecord* AudioComponentInstance; typedef AudioComponentInstance AudioUnit; typedef UInt32 AudioUnitRenderActionFlags;
struct AudioComponentDescription { OSType componentType, componentSubType, componentManufacturer; UInt32 componentFlags, componentFlagsMask; };
struct AudioStreamBasicDescription { double mSampleRate; UInt32 mFormatID, mFormatFlags, mBytesPerPacket, mFramesPerPacket, mBytesPerFrame, mChannelsPerFrame, mBitsPerChannel, mReserved; };
struct AudioBuffer { UInt32 mNumberChannels, mDataByteSize; void* _Nullable mData; }; struct AudioBufferList { UInt32 mNumberBuffers; AudioBuffer mBuffers[1]; }; struct AudioTimeStamp { double mSampleTime; uint64_t mHostTime; double mRateScalar; uint64_t mWordClockTime; UInt32 mFlags; };
typedef OSStatus (*AURenderCallback)(void* inRefCon, AudioUnitRenderActionFlags* f, const AudioTimeStamp* t, UInt32 bus, UInt32 n, AudioBufferList* _Nullable b); struct AURenderCallbackStruct { AURenderCallback _Nullable inputProc; void* _Nullable inputProcRefCon; };
enum : UInt32 { kAudioUnitType_Output = 1, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, kAudioFormatLinearPCM, kAudioFormatFlagIsFloat = 1, kAudioFormatFlagIsPacked = 8, kAudioUnitProperty_StreamFormat = 8, kAudioUnitProperty_SetRenderCallback = 23, kAudioUnitScope_Input = 1, kAudioTimeStampHostTimeValid = 2 };
AudioComponent _Nullable AudioComponentFindNext(AudioComponent _Nullable, const AudioComponentDescription*); OSStatus AudioComponentInstanceNew(AudioComponent, AudioComponentInstance _Nullable* _Nonnull); OSStatus AudioComponentInstanceDispose(AudioComponentInstance);
OSStatus AudioUnitSetProperty(AudioUnit, UInt32, UInt32, UInt32, const void* _Nullable, UInt32); OSStatus AudioUnitInitialize(AudioUnit); OSStatus AudioUnitUninitialize(AudioUnit); OSStatus AudioOutputUnitStart(AudioUnit); OSStatus AudioOutputUnitStop(AudioUnit);
struct mach_timebase_info_data_t { uint32_t numer, denom; }; int mach_timebase_info(mach_timebase_info_data_t*); extern "C" uint64_t mach_absolute_time(void);
#pragma clang assume_nonnull end
