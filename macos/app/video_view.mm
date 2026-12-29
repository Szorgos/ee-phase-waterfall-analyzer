/**
 * @file video_view.mm
 * @brief Lásd video_view.h.
 *
 * Szálak: minden a fő szálon, a hangút (FilmAudioPipe) hívásai az audio_ soron, mert várhatnak. A videófolyamat eseményei is
 * az audio_ soron át jönnek a fő szálra: így a "stopped" csak akkor ér a laphoz, amikor a kimenet már le van zárva.
 */
#import "video_view.h"

#import <CoreAudio/CoreAudio.h>
#import <QuartzCore/QuartzCore.h>

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <signal.h>

#include <cmath>
#include <iostream>
#include <string>

#include "audio_types.hpp"
#include "film_audio_pipe.hpp"
#include "group_process.hpp"
#include "mini_json.hpp"
#include "media_session.hpp"
#include "video_library.hpp"
#import "../video/video_xpc.h"

namespace json = ee_analyzer::json;

namespace {

constexpr uint32_t kRate = 48000;
constexpr double kFrozenSeconds = 6, kStartSeconds = 25;   // az első indításkor a rendszer minden függőséget ellenőriz: mérve 9 s

constexpr long long kBrewBytes = 489'000'000;   // a brew install mpv a függőségeivel, a lemezen (Apple Silicon, macOS 26, 39 csomag, mérve)

double now() { return CACurrentMediaTime(); }
NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
std::string q(const std::string& s) { return "\"" + ee_analyzer::media::jsonEscape(s) + "\""; }

/** Az alapértelmezett kimenet saját késése (s): Bluetooth-nál akár 0,2 s, a képnek ennyivel is várnia kell. */
double deviceLatency() {
    AudioObjectPropertyAddress a{ kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    AudioObjectID dev = kAudioObjectUnknown;
    UInt32 n = sizeof dev;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &n, &dev) != noErr || dev == kAudioObjectUnknown) return 0;
    const auto frames = [&](AudioObjectID id, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) {
        AudioObjectPropertyAddress p{ sel, scope, kAudioObjectPropertyElementMain };
        UInt32 v = 0, size = sizeof v;
        return AudioObjectGetPropertyData(id, &p, 0, nullptr, &size, &v) == noErr ? static_cast<double>(v) : 0.0;
    };
    double f = frames(dev, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput) + frames(dev, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput) +
               frames(dev, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal);
    AudioObjectPropertyAddress s{ kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain };
    AudioObjectID stream = kAudioObjectUnknown;
    n = sizeof stream;   // az első adatfolyam elég
    if (AudioObjectGetPropertyData(dev, &s, 0, nullptr, &n, &stream) == noErr && stream != kAudioObjectUnknown)
        f += frames(stream, kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal);
    AudioObjectPropertyAddress r{ kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    Float64 rate = 0;
    n = sizeof rate;
    if (AudioObjectGetPropertyData(dev, &r, 0, nullptr, &n, &rate) != noErr || rate < 8000) rate = kRate;
    return std::min(f / rate, 2.0);
}

NSString* cacheDir() {
    NSString* d = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"Aqulify"];
    [NSFileManager.defaultManager createDirectoryAtPath:d withIntermediateDirectories:YES attributes:@{ NSFilePosixPermissions : @0700 } error:nil];
    return d;
}

} // namespace

@interface AqVideoView () <AqVideoHost>
@end

@implementation AqVideoView {
    NSView* box_;
    CALayer* picture_;
    CALayer *after_, *beforeBox_, *before_;   // Előtte / Utána: két álló kép a film fölött; a beforeBox_ a vonalig vág
    double split_;                            // a vonal helye; negatív: a film látszik
    void (^emit_)(NSString*);
    NSTimer* clock_;
    NSString* shot_;
    double x_, y_, w_, h_;
    BOOL shown_;

    // a videófolyamat
    NSXPCConnection* conn_;
    int life_;                    // hányadik folyamat: egy régi késői jelzése ne számítson
    BOOL ready_;
    int pid_;
    double started_, alive_;
    NSString* info_;              // a begin sikeres válasza
    NSMutableArray* waiting_;     // akik a begin válaszára várnak: void (^)(NSString* error)
    std::string dir_, version_, loadError_;
    uint64_t token_;              // a megnyitott film
    std::string film_, sound_;    // a film és a külön hangfájl útvonala: a fájlválasztók kezdő mappájához; naplóba nem kerül
    BOOL ended_;                  // a végén áll: az életjel és a kimenet pihen, az újraindulásig (Arm)

    // a hangút
    dispatch_queue_t audio_;
    ee_analyzer::player::FilmOutput* output_;         // nem birtokolt
    std::unique_ptr<aq_video::FilmAudioPipe> pipe_;   // csak az audio_ soron
    uint64_t epoch_;                                  // csak az audio_ soron

    NSOpenPanel* panel_;          // a hangfájl választója
    NSArray<UTType*>* filter_;

    // a telepítés
    std::shared_ptr<aq_mac_video::GroupProcess> brew_;
    BOOL cancelled_;
    void (^installed_)(const char*);   // a „Telepítés most” válasza; pontosan egyszer hívjuk (answerInstall)
}

- (instancetype)initWithContainer:(NSView*)container output:(ee_analyzer::player::FilmOutput*)output emit:(void (^)(NSString*))emit {
    if (!(self = [super init])) return nil;
    box_ = container;
    emit_ = [emit copy];
    waiting_ = [NSMutableArray new];
    audio_ = dispatch_queue_create("aqulify.video.audio", DISPATCH_QUEUE_SERIAL);
    output_ = output;
    pipe_ = std::make_unique<aq_video::FilmAudioPipe>(*output);
    picture_ = [CALayer layer];
    picture_.contentsGravity = kCAGravityResize;
    picture_.backgroundColor = NSColor.blackColor.CGColor;
    picture_.hidden = YES;
    [box_.layer addSublayer:picture_];
    after_ = [CALayer layer];
    beforeBox_ = [CALayer layer];
    before_ = [CALayer layer];
    beforeBox_.masksToBounds = YES;
    for (CALayer* l in @[ after_, before_ ]) l.contentsGravity = kCAGravityResize;
    after_.hidden = beforeBox_.hidden = YES;
    [beforeBox_ addSublayer:before_];
    [box_.layer addSublayer:after_];
    [box_.layer addSublayer:beforeBox_];
    split_ = -1;
    return self;
}

// ------------------------------------------------------------------ a folyamat élete

/** A folyamat indítása, ha nem fut; done: a hiba oka, vagy nil. */
- (void)connect:(void (^)(NSString* error))done {
    if (ready_) return done(nil);
    [waiting_ addObject:[done copy]];
    if (conn_) return;
    const aq_mac_video::Library lib = aq_mac_video::find();
    if (lib.state != aq_mac_video::Library::State::Found) return [self started:lib.state == aq_mac_video::Library::State::Unsafe ? @"unsafe" : @"missing"];
    dir_ = lib.dir;
    const int life = ++life_;
    started_ = alive_ = now();
    pid_ = 0;
    NSXPCConnection* c = [[NSXPCConnection alloc] initWithServiceName:AQ_MAC_VIDEO_SERVICE];
    c.remoteObjectInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqVideoService)];
    c.exportedInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqVideoHost)];
    c.exportedObject = self;
    __weak AqVideoView* weak = self;
    void (^gone)(void) = ^{ dispatch_async(dispatch_get_main_queue(), ^{ [weak lost:life why:"a videófolyamat leállt"]; }); };
    c.interruptionHandler = gone;
    c.invalidationHandler = gone;
    conn_ = c;
    [c resume];
    NSMutableDictionary* o = [@{ @"ao" : @"pcm", @"ao-pcm-waveheader" : @"no", @"audio-samplerate" : @(kRate).stringValue,
                                 @"input-media-keys" : @"no", @"media-controls" : @"no" } mutableCopy];
    if ([NSFileManager.defaultManager isReadableFileAtPath:@"/etc/ssl/cert.pem"]) { o[@"tls-ca-file"] = @"/etc/ssl/cert.pem"; o[@"tls-verify"] = @"yes"; }
    [[c remoteObjectProxy] begin:ns(lib.path) cache:cacheDir() options:o reply:^(NSString* a) {
        dispatch_async(dispatch_get_main_queue(), ^{ [weak began:a life:life]; });
    }];
    [self startClock];
}

/** Az életjel csak induláskor és film közben jár: üresjáratban a program ne ébressze a gépet. */
- (void)startClock {
    alive_ = now();
    if (clock_) return;
    __weak AqVideoView* weak = self;
    clock_ = [NSTimer scheduledTimerWithTimeInterval:0.25 repeats:YES block:^(NSTimer*) { [weak beat]; }];
}

- (void)began:(NSString*)answer life:(int)life {
    if (life != life_ || !conn_) return;
    json::Value v;
    const bool ok = json::parse(answer.UTF8String, v) && v.get("ok") && v.get("ok")->b;
    if (!ok) {
        loadError_ = v.get("error") ? v.get("error")->stringOr("") : "";
        std::cerr << "[Videó] A lejátszókönyvtár nem használható: " << loadError_ << "\n";
        return [self drop];
    }
    loadError_.clear();
    version_ = v.get("mpv") ? v.get("mpv")->stringOr("") : "";
    info_ = answer;
    ready_ = YES;
    [self place];
    [self started:nil];
}
/** A begin válasza mindenkinek, aki várt rá; a lista előbb kiürül, így senki nem kaphat kétszer választ. */
- (void)started:(NSString*)error {
    NSArray* w = [waiting_ copy];
    [waiting_ removeAllObjects];
    for (void (^f)(NSString*) in w) f(error);
}

/** A kapcsolat bontása; a folyamat a filmet leállítja, a rendszer később bezárja. Aki még az indulásra várt, választ kap. */
- (void)drop {
    ++life_;
    [clock_ invalidate];
    clock_ = nil;
    NSXPCConnection* c = conn_;
    conn_ = nil;
    ready_ = NO;
    [c invalidate];
    [self clearPicture];
    ended_ = NO;
    dispatch_async(audio_, ^{ self->pipe_->close(); });
    [self started:@"load_failed"];
}

/** Összeomlott vagy lefagyott: a lap a film hibájaként kapja meg, a főprogramban semmi nem áll meg. */
- (void)lost:(int)life why:(const char*)why {
    if (life != life_ || !conn_) return;
    const uint64_t t = token_;
    if (t || !ready_) std::cerr << "[Videó] Hiba: " << why << ".\n";   // film nélkül a rendszer bezárhatja a tétlen folyamatot
    token_ = 0;
    [self drop];
    if (t) [self tell:ns("{\"token\":" + std::to_string(t) + ",\"event\":\"error\",\"code\":\"failed\"}")];
}

/** Életjel, és a hangút állapota. */
- (void)beat {
    const int life = life_;
    if (ready_ && (!token_ || ended_)) {
        [clock_ invalidate];
        clock_ = nil;
        return;
    }
    if (now() - (pid_ ? alive_ : started_) > (pid_ ? kFrozenSeconds : kStartSeconds)) {
        if (pid_) kill(pid_, SIGKILL);
        return [self lost:life why:pid_ ? "a videófolyamat lefagyott, leállítottuk" : "a videófolyamat nem indult el"];
    }
    __weak AqVideoView* weak = self;
    [[conn_ remoteObjectProxy] ping:^(int pid) {
        dispatch_async(dispatch_get_main_queue(), ^{ AqVideoView* s = weak; if (s && life == s->life_) { s->pid_ = pid; s->alive_ = now(); } });
    }];
    if (!token_) return;
    id<AqVideoService> s = [conn_ remoteObjectProxy];
    dispatch_async(audio_, ^{
        if (!self->pipe_->isOpen()) return;
        [s audioState:self->epoch_ done:self->pipe_->done() lost:self->pipe_->lost()];
        [s chainDelay:self->pipe_->latencySeconds() + deviceLatency()];
    });
}

/** Az esemény a hangút sorából megy a lapnak: a sorrend megmarad, és a leállás jelzése előtt a kimenet már zárva van. */
- (void)tell:(NSString*)event {
    dispatch_async(audio_, ^{ dispatch_async(dispatch_get_main_queue(), ^{ self->emit_(event); }); });
}

// ------------------------------------------------------------------ a videófolyamat hívásai (a kapcsolat szálán)

- (void)emit:(NSString*)text {
    json::Value v;
    if (!json::parse(text.UTF8String, v)) return;
    const std::string e = v.get("event") ? v.get("event")->stringOr("") : "";
    const uint64_t t = v.get("token") ? static_cast<uint64_t>(std::max(0.0, v.get("token")->numberOr(0))) : 0;
    const BOOL over = t != 0 && (e == "stopped" || e == "error"), end = e == "ended";
    std::string track;   // a most szóló külön hangfájl ("-": nincs), csak a fájlválasztó kezdő mappájához
    if (e == "audiotrack") track = v.get("path") && !v.get("path")->stringOr("").empty() ? v.get("path")->stringOr("") : "-";
    if (end) dispatch_async(audio_, ^{ self->pipe_->rest(); });   // innen, nem a fő szálon át: egy gyors visszatekerés Arm-ja csak utána jöhet
    dispatch_async(dispatch_get_main_queue(), ^{
        if (end && t == self->token_) self->ended_ = YES;
        if (!track.empty() && t == self->token_) self->sound_ = track == "-" ? "" : track;
        if (over && t == self->token_) {   // egy közben megnyitott másik film útja maradjon nyitva
            self->token_ = 0;
            [self clearPicture];
            dispatch_async(self->audio_, ^{ self->pipe_->close(); });
        }
        [self tell:text];
    });
}
- (void)frame:(IOSurface*)surface {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self->token_) return;
        [CATransaction begin];
        CATransaction.disableActions = YES;
        self->picture_.contents = surface;
        [CATransaction commit];
    });
}
- (void)page:(int)page surface:(IOSurface*)surface {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self->token_) return;
        [CATransaction begin];
        CATransaction.disableActions = YES;
        (page == 0 ? self->before_ : self->after_).contents = surface;
        [CATransaction commit];
    });
}
- (void)split:(double)x {
    dispatch_async(dispatch_get_main_queue(), ^{
        self->split_ = self->token_ ? x : -1;
        [self layoutPicture];
        if (self->split_ < 0) self->before_.contents = self->after_.contents = nil;   // a képpufferek felszabadulnak
    });
}
- (void)audio:(AqVideoAudio)what reply:(void (^)(uint64_t))reply {
    if (what == AqVideoAudioArm) dispatch_async(dispatch_get_main_queue(), ^{   // a film (újra) elindul
        self->ended_ = NO;
        if (self->conn_ && self->token_) [self startClock];
    });
    dispatch_async(audio_, ^{
        if (what == AqVideoAudioHold) self->pipe_->hold();
        else if (what == AqVideoAudioFinish) self->pipe_->finish();
        else { self->pipe_->arm(); ++self->epoch_; }
        reply(self->epoch_);
    });
}
- (void)shot:(NSString*)path { dispatch_async(dispatch_get_main_queue(), ^{ self->shot_ = path; }); }
- (void)log:(NSString*)text { std::cerr << text.UTF8String << "\n"; }

// ------------------------------------------------------------------ a lap kérései

- (void)request:(NSString*)text reply:(void (^)(NSString*))reply {
    json::Value r;
    if (!json::parse(text.UTF8String, r) || !r.get("op")) return reply(@"null");
    const std::string op = r.get("op")->stringOr("");
    const auto n = [&](const char* k) { return r.get(k) ? std::clamp(r.get(k)->numberOr(0), -20000.0, 20000.0) : 0.0; };
    if (op.rfind("pkg:", 0) == 0) return [self package:op.substr(4) reply:reply];
    if (op == "init") {
        return [self connect:^(NSString* error) {
            if (error) return reply(@"{\"ready\":false,\"mpv\":\"\",\"decoders\":[],\"features\":[],\"screens\":[]}");
            std::string s = self->info_.UTF8String;   // {"ok":true,"mpv":…}
            reply(ns("{\"ready\":true,\"screens\":[]," + s.substr(1)));
        }];
    }
    if (op == "copytext") {
        const std::string t = r.get("text") ? r.get("text")->stringOr("") : "";
        [NSPasteboard.generalPasteboard clearContents];
        const BOOL ok = !t.empty() && [NSPasteboard.generalPasteboard setString:ns(t) forType:NSPasteboardTypeString];
        return reply(ok ? @"{\"ok\":true}" : @"null");
    }
    reply(@"null");
    if (op == "rect") {
        x_ = n("x"); y_ = n("y"); w_ = n("w"); h_ = n("h");
        shown_ = r.get("shown") && r.get("shown")->b;
        [self place];
    } else if (op == "copy") {
        NSImage* i = shot_ ? [[NSImage alloc] initWithContentsOfFile:shot_] : nil;
        [NSPasteboard.generalPasteboard clearContents];
        const BOOL ok = i && [NSPasteboard.generalPasteboard writeObjects:@[ i ]];
        return [self tell:ok ? @"{\"event\":\"copied\",\"ok\":true}" : @"{\"event\":\"copied\",\"ok\":false}"];
    } else if (op == "subfile") return [self pickSubtitle];
    else if (op == "audiofile") {
        if (!r.get("clear") || !r.get("clear")->b) return [self pickSound];
        if (ready_ && token_) [[conn_ remoteObjectProxy] request:@"{\"op\":\"audioclear\"}" fifo:@""];
        return;
    }
    if (op == "open") {
        film_ = r.get("path") ? r.get("path")->stringOr("") : "";
        sound_ = r.get("audioFile") ? r.get("audioFile")->stringOr("") : "";
    }
    if (op == "open") return [self open:text token:static_cast<uint64_t>(std::max(0.0, r.get("token") ? r.get("token")->numberOr(0) : 0))];
    // csak a lap ismert kérései mehetnek át: fájlt megnyitni (subadd) csak a fájlválasztó adhat
    bool known = false;
    for (const char* k : { "cmd", "lift", "compare", "lines", "preview", "learn", "poster" }) known = known || op == k;
    if (!known) return;
    const uint64_t t = r.get("token") ? static_cast<uint64_t>(std::max(0.0, r.get("token")->numberOr(0))) : 0;
    if (!ready_ && op == "cmd" && t != 0 && t == token_ && r.get("action") && r.get("action")->stringOr("") == "stop") {
        token_ = 0;   // a videófolyamat még indul: a film ne nyíljon meg utólag, és a sor ne várjon hiába
        return [self tell:ns("{\"token\":" + std::to_string(t) + ",\"event\":\"stopped\"}")];
    }
    // a végéről újrainduló filmnél az életjel már a tekerés alatt is járjon, ne csak az Arm-tól
    if (const std::string a = op == "cmd" && r.get("action") ? r.get("action")->stringOr("") : ""; ready_ && ended_ && t != 0 && t == token_ && (a == "seek" || a == "play")) {
        ended_ = NO;
        [self startClock];
    }
    if (ready_) [[conn_ remoteObjectProxy] request:text fifo:@""];
    else if (op == "learn" || op == "poster")   // a kis képek film nélkül is kellenek
        [self connect:^(NSString* error) { if (!error) [[self->conn_ remoteObjectProxy] request:text fifo:@""]; }];
}

- (void)open:(NSString*)text token:(uint64_t)t {
    if (!t) return;
    token_ = t;
    ended_ = NO;
    [self connect:^(NSString* error) {
        if (self->token_ != t) return;   // közben másik film nyílt, vagy leállt
        if (error) {
            self->token_ = 0;
            return [self tell:ns("{\"token\":" + std::to_string(t) + ",\"event\":\"error\",\"code\":\"no_player\"}")];
        }
        const int life = self->life_;
        dispatch_async(self->audio_, ^{
            std::string err;
            if (self->output_->taken()) self->pipe_->close();   // közben zene szólt: új út kell
            const bool ok = self->pipe_->isOpen() ? self->pipe_->wake(err) : self->pipe_->open(kRate, err);
            NSString* fifo = @"";
            if (ok) for (const auto& [k, v] : self->pipe_->mpvOptions()) if (k == "ao-pcm-file") fifo = ns(v);
            const double late = ok ? self->pipe_->latencySeconds() + deviceLatency() : 0;
            dispatch_async(dispatch_get_main_queue(), ^{
                if (self->token_ != t || life != self->life_) {   // közben leállt; ha másik film nyílt, az út már az övé
                    if (!self->token_) dispatch_async(self->audio_, ^{ self->pipe_->close(); });
                    return;
                }
                if (!ok) {
                    std::cerr << "[Videó] A film hangkimenete nem nyílt meg: " << err << "\n";
                    self->token_ = 0;
                    return [self tell:ns("{\"token\":" + std::to_string(t) + ",\"event\":\"error\",\"code\":\"failed\"}")];
                }
                [self startClock];
                id<AqVideoService> s = [self->conn_ remoteObjectProxy];
                [s chainDelay:late];
                [s request:text fifo:fifo];
            });
        });
    }];
}

/** A film rétege, és ha az Előtte / Utána látszik, a két lap. A vonal mozgatása csak ennyi: újrarajzolás nem kell hozzá. */
- (void)layoutPicture {
    const CGRect r = CGRectMake(x_, box_.bounds.size.height - y_ - h_, w_, h_);
    const BOOL pages = shown_ && split_ >= 0 && before_.contents && after_.contents;
    [CATransaction begin];
    CATransaction.disableActions = YES;
    picture_.hidden = !shown_;
    picture_.frame = r;
    after_.hidden = beforeBox_.hidden = !pages;
    after_.frame = r;
    beforeBox_.frame = CGRectMake(r.origin.x, r.origin.y, r.size.width * std::clamp(split_, 0.0, 1.0), r.size.height);
    before_.frame = CGRectMake(0, 0, r.size.width, r.size.height);
    [CATransaction commit];
}
- (void)clearPicture {
    split_ = -1;
    picture_.contents = before_.contents = after_.contents = nil;
    [self layoutPicture];
}

/** A lap megmondja, hol van a film helye (CSS-képpont, felülről). */
- (void)place {
    const double s = box_.window.backingScaleFactor ?: 1;
    [self layoutPicture];
    if (!ready_) return;
    id<AqVideoService> v = [conn_ remoteObjectProxy];
    [v width:shown_ ? static_cast<int>(std::lround(w_ * s)) : 0 height:shown_ ? static_cast<int>(std::lround(h_ * s)) : 0];
    [v request:ns("{\"op\":\"rect\",\"w\":" + std::to_string(static_cast<int>(w_)) + ",\"h\":" + std::to_string(static_cast<int>(h_)) + "}") fifo:@""];
}

/** Fájlválasztó a filmhez; a választott fájl csak a videófolyamatnak megy, a lap legfeljebb az esemény mezőjében látja. Mégse: semmi nem történik. */
- (void)pick:(NSOpenPanel*)p next:(const std::string&)beside done:(void (^)(const std::string& path))done {
    const uint64_t t = token_;
    if (!t || !ready_) return;
    p.allowsMultipleSelection = NO;
    p.canChooseDirectories = NO;
    if (!beside.empty() && beside.find("://") == std::string::npos) p.directoryURL = [NSURL fileURLWithPath:ns(beside)].URLByDeletingLastPathComponent;
    [p beginSheetModalForWindow:box_.window completionHandler:^(NSModalResponse r) {
        if (r != NSModalResponseOK || !p.URL.isFileURL || t != self->token_ || !self->ready_) return;   // közben válthatott a film
        done(p.URL.path.UTF8String);
    }];
}
- (void)pickSubtitle {
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.message = @"SRT, ASS, VTT, SUB, SUP";
    [self pick:p next:film_ done:^(const std::string& path) {
        [[self->conn_ remoteObjectProxy] request:ns("{\"op\":\"subadd\",\"path\":" + q(path) + "}") fifo:@""];
    }];
}
/** Külön hangfájl. A szűrő átváltható minden fájlra ("*", mint a többi rendszeren): a kiterjesztés félrevezető is lehet. */
- (void)pickSound {
    NSMutableArray<UTType*>* types = [NSMutableArray new];
    const auto add = [&](const char* ext) { if (UTType* t = [UTType typeWithFilenameExtension:@(ext)]) [types addObject:t]; };
    for (const char* e : ee_analyzer::player::kAudioExtensions) add(e);
    for (const char* e : ee_analyzer::player::kFilmAudioExtensions) add(e);
    filter_ = types;
    panel_ = [NSOpenPanel openPanel];
    panel_.allowedContentTypes = types;
    NSPopUpButton* kinds = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 320, 28) pullsDown:NO];
    [kinds addItemsWithTitles:@[ @"FLAC, WAV, MP3, AAC, AC3, DTS, MKA", @"*" ]];
    kinds.target = self;
    kinds.action = @selector(soundKind:);
    panel_.accessoryView = kinds;
    panel_.accessoryViewDisclosed = YES;
    [self pick:panel_ next:sound_.empty() ? film_ : sound_ done:^(const std::string& path) {
        [[self->conn_ remoteObjectProxy] request:ns("{\"op\":\"audioadd\",\"path\":" + q(path) + "}") fifo:@""];
    }];
}
- (void)soundKind:(NSPopUpButton*)sender { panel_.allowedContentTypes = sender.indexOfSelectedItem == 0 ? filter_ : @[]; }   // üres lista: minden fájl

- (void)windowFullscreen:(BOOL)on { emit_(on ? @"{\"event\":\"window\",\"fullscreen\":true}" : @"{\"event\":\"window\",\"fullscreen\":false}"); }

- (void)pageGone {
    token_ = 0;
    shown_ = NO;
    if (conn_) [self drop];
    [self place];
}

- (void)close:(BOOL)quitting {
    [self pageGone];
    if (const auto b = brew_) {
        cancelled_ = YES;
        b->cancel();   // a teljes folyamatcsoportnak; a határozottabb jelet a saját szála küldi, ha kell
        if (quitting && !b->waitFor(1500)) b->terminate();
        brew_ = nullptr;
    }
    [self answerInstall:"cancelled"];
    dispatch_sync(audio_, ^{});   // a kimenet lezárása a lejátszó megszűnése előtt; az ablak bezárása után azonnal kiléphet a program
}

// ------------------------------------------------------------------ a könyvtár beszerzése (mac-csomag-mezok-javaslat)

- (void)package:(const std::string&)what reply:(void (^)(NSString*))reply {
    void (^result)(const char*) = ^(const char* r) { reply(ns(std::string("{\"result\":\"") + r + "\"}")); };
    if (what == "info") {
        // A könyvtár kipróbálása is kell hozzá: a "ready" azt jelenti, hogy be is töltődött
        return [self connect:^(NSString* error) { reply(ns([self packageInfo:error ? error.UTF8String : ""])); }];
    }
    if (what == "search") return [self connect:^(NSString* e) { result(!e ? "ok" : [e isEqualToString:@"missing"] ? "not_found" : e.UTF8String); }];
    if (what == "cancel") { if (brew_) { cancelled_ = YES; brew_->cancel(); } return reply(@"null"); }   // SIGINT: a Homebrew maga takarít
    if (what == "download") return [self install:result];
    reply(@"null");
}

- (std::string)packageInfo:(const std::string&)error {
    const bool brew = aq_mac_video::kNative;   // Intelre a Homebrew nem ad kész csomagot, ott a MacPorts a javasolt
    aq_mac_video::Place p;
    for (const auto& x : aq_mac_video::places()) if (x.source == (brew ? "homebrew" : "macports")) p = x;
    const bool manager = ::access((p.prefix + (brew ? "/bin/brew" : "/bin/port")).c_str(), X_OK) == 0;
    const long os = NSProcessInfo.processInfo.operatingSystemVersion.majorVersion;
    std::string s = "{\"system\":\"mac\",\"file\":\"mpv\",\"bytes\":" + std::to_string(brew ? kBrewBytes : 0) + ",\"helpUrl\":\"\",\"state\":" + q(error.empty() ? "ready" : error == "missing" ? "missing" : "damaged");
    if (error == "unsafe" || error == "load_failed") s += ",\"reason\":" + q(error);
    if (error.empty()) s += ",\"version\":" + q(version_) + ",\"dir\":" + q(dir_);
    s += std::string(",\"cpu\":") + (aq_mac_video::kNative ? "\"arm64\"" : "\"x86_64\"") + ",\"osMajor\":" + std::to_string(os) + ",\"manager\":" + (manager ? "true" : "false");
    // Régebbi macOS-en a parancs hosszú helyi fordításba kezdhet
    s += std::string(",\"canInstall\":") + (brew && manager && os >= 15 ? "true" : "false");
    if (brew)
        s += ",\"source\":\"Homebrew\",\"license\":\"GPL-2.0+, LGPL-2.1+\",\"pageUrl\":\"https://formulae.brew.sh/formula/mpv\",\"managerUrl\":\"https://brew.sh/\","
             "\"command\":\"brew install mpv\",\"other\":{\"source\":\"MacPorts\",\"pageUrl\":\"https://ports.macports.org/port/mpv/\"}";
    else
        s += ",\"source\":\"MacPorts\",\"license\":\"GPL-2+\",\"pageUrl\":\"https://ports.macports.org/port/mpv/\",\"managerUrl\":\"https://www.macports.org/install.php\","
             "\"command\":\"sudo port install mpv\"";
    return s + "}";
}

- (void)answerInstall:(const char*)result {
    void (^f)(const char*) = installed_;
    installed_ = nil;
    if (f) f(result);
}

/** brew install mpv: rögzített útvonal, héj nélkül, saját folyamatcsoportban. A kimenetből csak a települő csomag neve megy a lapnak. */
- (void)install:(void (^)(const char*))result {
    const std::string brew = aq_mac_video::places().front().prefix + "/bin/brew";
    if (brew_ || !aq_mac_video::kNative || ::access(brew.c_str(), X_OK) != 0) return result("install_failed");
    std::vector<std::string> env;
    NSDictionary<NSString*, NSString*>* own = NSProcessInfo.processInfo.environment;
    for (NSString* k in @[ @"HOME", @"USER", @"LOGNAME", @"TMPDIR", @"LANG", @"http_proxy", @"https_proxy", @"all_proxy", @"no_proxy" ])
        if (NSString* v = own[k]) env.push_back(std::string(k.UTF8String) + "=" + v.UTF8String);
    for (const char* v : { "PATH=/usr/bin:/bin:/usr/sbin:/sbin", "HOMEBREW_NO_COLOR=1", "HOMEBREW_NO_EMOJI=1", "HOMEBREW_NO_ENV_HINTS=1" }) env.emplace_back(v);
    __weak AqVideoView* weak = self;
    const auto line = [weak](const std::string& text) {
        const std::string item = aq_mac_video::brewItem(text);
        if (!item.empty()) dispatch_async(dispatch_get_main_queue(), ^{ if (AqVideoView* s = weak) s->emit_(ns("{\"event\":\"package\",\"item\":" + q(item) + "}")); });
    };
    const auto exit = [weak](int code) { dispatch_async(dispatch_get_main_queue(), ^{ [weak installEnded:code]; }); };
    cancelled_ = NO;
    brew_ = aq_mac_video::GroupProcess::start(brew, { "install", "mpv" }, env, line, exit);
    if (!brew_) return result("install_failed");
    installed_ = [result copy];
}
- (void)installEnded:(int)code {
    if (!brew_) return;   // a bezárás már felelt helyette
    brew_ = nullptr;
    if (cancelled_) return [self answerInstall:"cancelled"];
    if (code != 0) {
        std::cerr << "[Videó] A brew install mpv hibával állt le (kód " << code << ").\n";
        return [self answerInstall:"install_failed"];
    }
    emit_(@"{\"event\":\"package\",\"checking\":true}");
    [self connect:^(NSString* e) { [self answerInstall:!e ? "ok" : [e isEqualToString:@"missing"] ? "not_found" : e.UTF8String]; }];
}
@end
