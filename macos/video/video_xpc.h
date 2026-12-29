#pragma once
/**
 * @file video_xpc.h
 * @brief A főprogram (video_view.mm) és a videófolyamat (video_service.mm) közös felülete.
 *
 * A libmpv csak a videófolyamatba (XPC-szolgáltatás) töltődik be: egy könyvtárhiba a zenét nem viheti magával. A kép közös
 * képpufferben (IOSurface) jön át, a hang egy csövön megy a főprogram lejátszó-láncába (film_audio_pipe.hpp). A lap kérései
 * és a film eseményei változatlan JSON-ként utaznak, kulcsnevek nélkül: új beállításhoz itt nem kell módosítani.
 */
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurfaceObjC.h>

/** Az azonosító egyben a fájl neve: Contents/XPCServices/<azonosító>.xpc. */
#define AQ_MAC_VIDEO_SERVICE @"io.github.szorgos.Aqulify.video"

typedef NS_ENUM(NSInteger, AqVideoAudio) { AqVideoAudioHold, AqVideoAudioArm, AqVideoAudioFinish };

/** A videófolyamat. Minden hívás azonnal visszatér; a válasz később jön. */
@protocol AqVideoService
/** Elsőként hívandó. A válasz JSON: {"ok":true,"mpv":"…","decoders":[…]} vagy {"ok":false,"error":"…"}. */
- (void)begin:(NSString*)library cache:(NSString*)dir options:(NSDictionary<NSString*, NSString*>*)options reply:(void (^)(NSString* json))reply;
/** A lap kérése (aqVideoNative). fifo: a hang csöve, csak megnyitásnál. */
- (void)request:(NSString*)json fifo:(NSString*)fifo;
/** A kép helyének mérete képpontban; 0: nem látszik. */
- (void)width:(int)w height:(int)h;
/** A hangút állapota; az epoch a legutóbbi Arm válasza, a régebbi állapot nem számít. */
- (void)audioState:(uint64_t)epoch done:(BOOL)done lost:(BOOL)lost;
- (void)chainDelay:(double)seconds;
/** Életjel. */
- (void)ping:(void (^)(int pid))reply;
@end

/** A főprogram, ahogy a videófolyamat látja. */
@protocol AqVideoHost
- (void)emit:(NSString*)json;
- (void)frame:(IOSurface*)surface;
/** Előtte (0) / Utána (1) lap egy álló képről; mindegyik külön képpuffer, amelybe többé nem rajzol senki. */
- (void)page:(int)page surface:(IOSurface*)surface;
/** A két lap látszik, x-ig (0…1, balról) az Előtte; negatív x: ismét a film. */
- (void)split:(double)x;
/** A hangút vezérlése; a videófolyamat a válaszig vár. */
- (void)audio:(AqVideoAudio)what reply:(void (^)(uint64_t epoch))reply;
- (void)shot:(NSString*)path;
- (void)log:(NSString*)text;
@end
