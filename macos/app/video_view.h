#pragma once
/**
 * @file video_view.h
 * @brief A film képe a webes felület alatt, és a videófolyamat felügyelete (video_xpc.h). Csak a fő szálról hívható.
 *
 * - A folyamat az első kérésnél indul. Ha összeomlik, lefagy vagy a könyvtár hibás, a lap a film hibájaként kapja meg; a
 *   következő kérés új folyamatot indít. A főprogram és a zene közben soha nem vár rá.
 * - A film hangja a lejátszó megosztott kimenetén szól, a lejátszó láncával. A kimenet a film idejére csak ezé: a sor a zenét
 *   előbb leállítja, és csak a film leállásának visszajelzése után indítja, a visszajelzés előtt pedig itt már lezárul.
 */
#import <Cocoa/Cocoa.h>

#include "file_player.hpp"

@interface AqVideoView : NSObject
/** container: a webes nézet alatti nézet; emit: egy esemény a lapnak (JSON), a fő szálon. */
- (instancetype)initWithContainer:(NSView*)container
                           output:(ee_analyzer::player::PlayerOutput*)output
                             emit:(void (^)(NSString* json))emit;
/** A lap kérése (aqVideoNative, és a csomaglap hívásai "pkg:" előtaggal); a válasz JSON. */
- (void)request:(NSString*)json reply:(void (^)(NSString* json))reply;
/** Az ablak teljes képernyős állapota megváltozott (a lap ebből tudja, mit jelentsen a motornak). */
- (void)windowFullscreen:(BOOL)on;
/** A lap összeomlott vagy újratöltődik: a film megáll. */
- (void)pageGone;
/** Kilépés: a film megáll, a futó telepítés megszakad. */
- (void)close;
@end
