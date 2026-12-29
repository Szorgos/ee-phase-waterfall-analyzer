/**
 * A próba főprogramja: ablak, átlátszó webes felület, alatta a film képe; közben egy külön, néma „motor” a zenelejátszó helyett.
 * A forgatókönyveket és a napló alakját a futtat.sh írja le. A libmpv ide soha nem töltődik be.
 */
#import <AudioToolbox/AudioToolbox.h>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <WebKit/WebKit.h>

#include <fcntl.h>
#include <mach/mach_time.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "kozos.h"

namespace {

constexpr double kRata = 48000, kTartalek = 0.200;

double hostMp(uint64_t t) {
    static const mach_timebase_info_data_t b = [] { mach_timebase_info_data_t x; mach_timebase_info(&x); return x; }();
    return static_cast<double>(t) * b.numer / b.denom * 1e-9;
}
double most() { return hostMp(mach_absolute_time()); }

// ------------------------------------------------------------------ napló
FILE* g_naplo = nullptr;
std::mutex g_naploZar;
void sor(NSDictionary* d) {
    NSData* j = [NSJSONSerialization dataWithJSONObject:d options:0 error:nil];
    if (!j || !g_naplo) return;
    std::lock_guard<std::mutex> l(g_naploZar);
    fwrite(j.bytes, 1, j.length, g_naplo);
    fputc('\n', g_naplo);
    fflush(g_naplo);
}
/** Állapotsor; a futtat.sh pontosan ezt az alakot keresi, ezért kézzel áll össze. */
void allapot(const char* nev, NSString* reszlet) {
    NSString* r = [[reszlet stringByReplacingOccurrencesOfString:@"\\" withString:@"/"] stringByReplacingOccurrencesOfString:@"\"" withString:@"'"];
    r = [[r componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet] componentsJoinedByString:@" "];
    std::lock_guard<std::mutex> l(g_naploZar);
    if (g_naplo) { fprintf(g_naplo, "{\"mit\": \"all\", \"nev\": \"%s\", \"reszlet\": \"%s\"}\n", nev, r.UTF8String); fflush(g_naplo); }
}
void allitas(NSString* nev, id ok, bool kotelezo, NSString* reszlet) {
    sor(@{ @"mit" : @"allitas", @"nev" : nev, @"ok" : ok, @"kotelezo" : @(kotelezo), @"reszlet" : reszlet });
}

// ------------------------------------------------------------------ hangkimenet
class Kimenet {
public:
    using Fv = std::function<void(float* lr, size_t n, double ido)>;   // ido: ekkor szólal meg az első minta (a gép óráján)
    ~Kimenet() { zar(); }
    bool nyit(Fv fv, std::string& hiba) {
        fv_ = std::move(fv);
        AudioComponentDescription d{ kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0 };
        AudioComponent c = AudioComponentFindNext(nullptr, &d);
        AudioStreamBasicDescription f{};
        f.mSampleRate = kRata;
        f.mFormatID = kAudioFormatLinearPCM;
        f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        f.mBytesPerPacket = f.mBytesPerFrame = 8;
        f.mFramesPerPacket = 1;
        f.mChannelsPerFrame = 2;
        f.mBitsPerChannel = 32;
        AURenderCallbackStruct cb{ &Kimenet::hiv, this };
        OSStatus s = c ? AudioComponentInstanceNew(c, &u_) : -1;
        if (s == noErr) s = AudioUnitSetProperty(u_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f);
        if (s == noErr) s = AudioUnitSetProperty(u_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
        if (s == noErr) s = AudioUnitInitialize(u_);
        if (s == noErr) s = AudioOutputUnitStart(u_);
        if (s != noErr) { hiba = "hangkimenet: " + std::to_string(s); zar(); }
        return s == noErr;
    }
    void zar() {
        if (!u_) return;
        AudioOutputUnitStop(u_);
        AudioUnitUninitialize(u_);
        AudioComponentInstanceDispose(u_);
        u_ = nullptr;
    }

private:
    static OSStatus hiv(void* p, AudioUnitRenderActionFlags*, const AudioTimeStamp* t, UInt32, UInt32 n, AudioBufferList* b) {
        if (b && b->mNumberBuffers == 1 && b->mBuffers[0].mData)
            static_cast<Kimenet*>(p)->fv_(static_cast<float*>(b->mBuffers[0].mData), n, t && (t->mFlags & kAudioTimeStampHostTimeValid) ? hostMp(t->mHostTime) : most());
        return noErr;
    }
    AudioUnit u_ = nullptr;
    Fv fv_;
};

/** A „zene”: néma hang a főprogramban; azt méri, hogy a videó hibái közben a hangszál végig fut-e. */
struct Motor {
    std::atomic<uint64_t> hivas{ 0 }, kimaradas{ 0 };
    double elozo = 0, hossz = 0;
    Kimenet ki;
    bool nyit(std::string& hiba) {
        return ki.nyit([this](float* lr, size_t n, double ido) {
            memset(lr, 0, n * 2 * sizeof(float));
            if (elozo > 0 && ido - elozo > 2.5 * hossz) kimaradas.fetch_add(1, std::memory_order_relaxed);
            elozo = ido;
            hossz = static_cast<double>(n) / kRata;
            hivas.fetch_add(1, std::memory_order_relaxed);
        }, hiba);
    }
};

/** A film hangja: a cső olvasója, gyűrű, és kiadáskor a sípok ideje. Órajel-kiegyenlítés itt nincs. */
class FilmHang {
public:
    std::atomic<double> elore{ 0 };   // a visszahívás ennyivel előbb jön, mint ahogy a hang megszólal
    std::atomic<uint64_t> ures{ 0 };
    std::string cso;
    bool nyit(std::string& hiba) {
        gyuru_.resize(kKeret * 2);
        std::string d = std::string(NSTemporaryDirectory().UTF8String) + "/aqproba-XXXXXX";
        if (!mkdtemp(d.data())) { hiba = "ideiglenes mappa"; return false; }
        mappa_ = d;
        cso = d + "/hang";
        if (mkfifo(cso.c_str(), 0600) != 0 || (rd_ = open(cso.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0 || (wr_ = open(cso.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC)) < 0) {
            hiba = "cső";
            return false;
        }
        th_ = std::thread([this] { olvas(); });
        return ki_.nyit([this](float* lr, size_t n, double ido) { ad(lr, n, ido); }, hiba);
    }
    void zar() {
        ki_.zar();
        kilep_ = true;
        if (th_.joinable()) th_.join();
        if (rd_ >= 0) close(rd_);
        if (wr_ >= 0) close(wr_);
        rd_ = wr_ = -1;
        if (!cso.empty()) { unlink(cso.c_str()); rmdir(mappa_.c_str()); }
        cso.clear();
    }
    /** Új film: a régi hang elvész. Csak akkor hívható, amikor a videófolyamat nem ír. */
    void elolrol() {
        elso_ = -1;
        kezd_.store(irt_.load());
        ujra_.fetch_add(1);
    }
    /** A kiadott sípok: (másodperc, idő); a naplózó szál hívja. */
    void sipok(const std::function<void(int, double)>& f) {
        for (uint64_t v = sipKi_.load(); v < sipBe_.load(std::memory_order_acquire); sipKi_.store(++v)) f(sip_[v % 64].mp, sip_[v % 64].ido);
    }
    ~FilmHang() { zar(); }

private:
    static constexpr uint64_t kKeret = 1 << 19;
    void olvas() {
        std::vector<char> b(1 << 18);
        size_t van = 0;
        int olvasott = 0;
        while (!kilep_) {
            pollfd p{ rd_, POLLIN, 0 };
            if (poll(&p, 1, 50) <= 0) continue;
            if (const int u = ujra_.load(); u != olvasott) { olvasott = u; van = 0; }   // egy félbeszakadt író fél kerete ne csúsztassa el az újat
            const ssize_t n = read(rd_, b.data() + van, b.size() - van);
            if (n <= 0) continue;
            van += static_cast<size_t>(n);
            const size_t k = van / 8;
            const float* x = reinterpret_cast<const float*>(b.data());
            const uint64_t w = irt_.load(std::memory_order_relaxed);
            for (size_t i = 0; i < k; ++i) { gyuru_[2 * ((w + i) % kKeret)] = x[2 * i]; gyuru_[2 * ((w + i) % kKeret) + 1] = x[2 * i + 1]; }
            irt_.store(w + k, std::memory_order_release);
            if (k && elso_.load() < 0) elso_ = most();
            van -= k * 8;
            memmove(b.data(), b.data() + k * 8, van);
        }
    }
    /** Hangszál: nincs foglalás, zár, I/O. */
    void ad(float* lr, size_t n, double ido) {
        memset(lr, 0, n * 2 * sizeof(float));
        elore = ido - most();
        if (const int u = ujra_.load(); u != latott_) { latott_ = u; szol_ = false; csend_ = 1e9; }
        const double e = elso_.load();
        size_t at = 0;
        if (!szol_) {
            const double var = (e + kTartalek - most()) * kRata;
            if (e < 0 || var >= static_cast<double>(n)) return;
            at = var > 0 ? static_cast<size_t>(var) : 0;
            olv_ = kezd_.load();
            poz_ = 0;
            szol_ = true;
        }
        const uint64_t w = irt_.load(std::memory_order_acquire);
        for (size_t i = at; i < n; ++i) {
            if (olv_ >= w) { ures.fetch_add(1, std::memory_order_relaxed); break; }
            const float x = gyuru_[2 * (olv_ % kKeret)];
            lr[2 * i] = x;
            lr[2 * i + 1] = gyuru_[2 * (olv_ % kKeret) + 1];
            if (std::abs(x) > 0.02f) {
                if (csend_ > kRata / 4) {
                    const uint64_t v = sipBe_.load(std::memory_order_relaxed);
                    sip_[v % 64] = { static_cast<int>(std::lround(static_cast<double>(poz_) / kRata)), ido + static_cast<double>(i) / kRata };
                    sipBe_.store(v + 1, std::memory_order_release);
                }
                csend_ = 0;
            } else {
                csend_ += 1;
            }
            ++olv_;
            ++poz_;
        }
    }
    struct Sip { int mp; double ido; };
    Kimenet ki_;
    std::thread th_;
    std::vector<float> gyuru_;
    std::string mappa_;
    int rd_ = -1, wr_ = -1;
    std::atomic<bool> kilep_{ false };
    std::atomic<uint64_t> irt_{ 0 }, kezd_{ 0 }, sipBe_{ 0 }, sipKi_{ 0 };
    std::atomic<double> elso_{ -1 };
    std::atomic<int> ujra_{ 0 };
    Sip sip_[64] = {};
    int latott_ = 0;          // innen lefelé csak a hangszálé
    bool szol_ = false;
    double csend_ = 1e9;
    uint64_t olv_ = 0, poz_ = 0;
};

NSString* const kLap = @"<!doctype html><meta charset=utf-8><style>html,body{margin:0;height:100%;background:transparent;overflow:hidden;font:15px -apple-system}"
    "#f{position:absolute}#z{position:absolute;left:90.625%;top:90.278%;width:6.25%;height:6.944%;background:#0f0}"
    "#s{position:absolute;left:4%;top:90.3%;color:#fff;background:#000a;padding:4px 10px;border-radius:8px}</style>"
    "<div id=f><div id=s>A felület a film fölött</div><div id=z></div></div><script>"
    "function r(){const W=innerWidth,H=innerHeight,w=Math.min(W,H*16/9),h=w*9/16,x=(W-w)/2,y=(H-h)/2,f=document.getElementById('f').style;"
    "f.left=x+'px';f.top=y+'px';f.width=w+'px';f.height=h+'px';webkit.messageHandlers.hely.postMessage([x,y,w,h]);}"
    "addEventListener('resize',r);r();function szoveg(t){document.getElementById('s').textContent=t}</script>";

} // namespace

@interface Proba : NSObject <NSApplicationDelegate, NSWindowDelegate, WKScriptMessageHandler, AqGazda>
@property(nonatomic, copy) NSString *forgatokonyv, *konyvtar, *film;
@end

@implementation Proba {
    NSWindow* ablak_;
    NSView* filmNezet_;
    CALayer* kep_;
    WKWebView* web_;
    NSXPCConnection* kapcsolat_;
    NSTimer* ora_;
    NSArray<NSNumber*>* hely_;
    Motor motor_;
    FilmHang hang_;
    std::map<int, int> latott_;   // sorszám → darab; csak a fő szál
    int jo_, rossz_, pid_, menet_, elo_;
    double utolsoElet_, indult_;
    BOOL megy_, volt_, hibas_;
    NSString *hwdec_, *mod_;
}

- (void)applicationDidFinishLaunching:(NSNotification*)n {
    std::string hiba;
    if (!motor_.nyit(hiba)) allitas(@"Hangeszköz", @NO, true, @(hiba.c_str()));
    hiba.clear();
    if (!hang_.nyit(hiba)) allitas(@"A film hangkimenete", @NO, true, @(hiba.c_str()));
    [self ablakotNyit];
    int __block k = 0;
    ora_ = [NSTimer scheduledTimerWithTimeInterval:0.25 repeats:YES block:^(NSTimer*) {
        if (++k % 2 == 0) sor(@{ @"mit" : @"motor", @"ido" : @(most()), @"hivas" : @(self->motor_.hivas.load()), @"kimaradas" : @(self->motor_.kimaradas.load()) });
        self->hang_.sipok(^(int mp, double ido) { sor(@{ @"mit" : @"hang", @"ido" : @(ido), @"mp" : @(mp) }); });
        [self elet];
    }];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [self inditas:@"gl"]; });
}

- (void)ablakotNyit {
    const NSRect k = NSScreen.mainScreen.visibleFrame;
    const CGFloat w = MIN(960, k.size.width - 20), h = MIN(580, k.size.height - 40);
    ablak_ = [[NSWindow alloc] initWithContentRect:NSMakeRect(NSMidX(k) - w / 2, NSMidY(k) - h / 2, w, h)
                                         styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    ablak_.title = @"AqVideoProba";
    ablak_.releasedWhenClosed = NO;
    ablak_.delegate = self;
    ablak_.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
    ablak_.backgroundColor = [NSColor colorWithSRGBRed:0.04 green:0.06 blue:0.08 alpha:1];
    NSView* tarto = [[NSView alloc] initWithFrame:ablak_.contentView.bounds];
    tarto.wantsLayer = YES;
    filmNezet_ = [[NSView alloc] initWithFrame:tarto.bounds];
    filmNezet_.wantsLayer = YES;
    filmNezet_.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    filmNezet_.layer.backgroundColor = NSColor.blackColor.CGColor;
    kep_ = [CALayer layer];
    kep_.contentsGravity = kCAGravityResize;
    [filmNezet_.layer addSublayer:kep_];
    WKWebViewConfiguration* c = [WKWebViewConfiguration new];
    [c.userContentController addScriptMessageHandler:self name:@"hely"];
    web_ = [[WKWebView alloc] initWithFrame:tarto.bounds configuration:c];
    web_.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [web_ setValue:@NO forKey:@"drawsBackground"];
    [tarto addSubview:filmNezet_];
    [tarto addSubview:web_];   // a webes felület van felül
    ablak_.contentView = tarto;
    [web_ loadHTMLString:kLap baseURL:nil];
    [ablak_ makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

/** A lap mondja meg, hol van a film helye (CSS-képpont, felülről). */
- (void)userContentController:(WKUserContentController*)u didReceiveScriptMessage:(WKScriptMessage*)m {
    if (![m.body isKindOfClass:[NSArray class]] || [m.body count] != 4) return;
    hely_ = m.body;
    [self helyez];
}
- (void)helyez {
    if (!hely_) return;
    const double x = hely_[0].doubleValue, y = hely_[1].doubleValue, w = hely_[2].doubleValue, h = hely_[3].doubleValue, s = ablak_.backingScaleFactor;
    [CATransaction begin];
    CATransaction.disableActions = YES;
    kep_.contentsScale = s;
    kep_.frame = CGRectMake(x, filmNezet_.bounds.size.height - y - h, w, h);
    [CATransaction commit];
    [[kapcsolat_ remoteObjectProxy] meret:static_cast<int>(lround(w * s)) magas:static_cast<int>(lround(h * s))];
}

// ------------------------------------------------------------------ a videófolyamat
- (void)inditas:(NSString*)mod {
    [kapcsolat_ invalidate];
    const int ez = ++elo_;   // egy régi kapcsolat késői jelzése ne számítson
    mod_ = mod;
    megy_ = hibas_ = NO;
    jo_ = rossz_ = pid_ = 0;
    latott_.clear();
    utolsoElet_ = indult_ = most();
    hang_.elolrol();
    NSXPCConnection* k = [[NSXPCConnection alloc] initWithServiceName:AQ_SZOLG_NEV];
    k.remoteObjectInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqSzolg)];
    k.exportedInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqGazda)];
    k.exportedObject = self;
    k.interruptionHandler = ^{ dispatch_async(dispatch_get_main_queue(), ^{ if (ez == self->elo_) [self hiba:@"a videófolyamat leállt"]; }); };
    kapcsolat_ = k;
    [k resume];
    id<AqSzolg> s = [k remoteObjectProxyWithErrorHandler:^(NSError* e) {
        NSString* t = e.localizedDescription;
        dispatch_async(dispatch_get_main_queue(), ^{ if (ez == self->elo_) [self hiba:t]; });
    }];
    [self helyez];
    [s kezdd:self.konyvtar film:self.film cso:@(hang_.cso.c_str()) mod:mod keses:kTartalek + hang_.elore.load() valasz:^(NSDictionary* a) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (ez != self->elo_) return;
            sor(@{ @"mit" : @"adat", @"mod" : mod, @"valasz" : a, @"elore" : @(self->hang_.elore.load()) });
            if (![a[@"ok"] boolValue]) return [self hiba:a[@"hiba"] ?: @"ismeretlen"];
            if ([self.forgatokonyv isEqualToString:@"betoltes"] && [mod isEqualToString:@"gl"])
                allitas(@"OpenGL a videófolyamatban", @YES, true, [NSString stringWithFormat:@"%@, %@", a[@"valtozat"], a[@"rajzolo"]]);
        });
    }];
}

/** Életjel: ha 6 s-ig nincs válasz, a videófolyamatot leállítjuk. A főprogram közben soha nem vár rá. */
- (void)elet {
    if (hibas_ || !kapcsolat_) return;
    if (pid_ && most() - utolsoElet_ > 6) {
        kill(pid_, SIGKILL);
        return [self hiba:@"a videófolyamat lefagyott, leállítottuk"];
    }
    if (!pid_ && most() - indult_ > 25) return [self hiba:@"a videófolyamat nem indult el"];
    const int ez = elo_;
    [[kapcsolat_ remoteObjectProxyWithErrorHandler:^(NSError*) {}] elsz:^(int pid) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (ez != self->elo_) return;
            self->utolsoElet_ = most();
            if (self->pid_ != pid) sor(@{ @"mit" : @"szolgaltatas", @"pid" : @(pid) });
            self->pid_ = pid;
        });
    }];
}

- (void)hiba:(NSString*)mi {
    if (hibas_) return;
    hibas_ = YES;
    ++elo_;
    [kapcsolat_ invalidate];
    kapcsolat_ = nil;
    kep_.contents = nil;
    [web_ evaluateJavaScript:@"szoveg('A videó megszakadt. A zene tovább szól.')" completionHandler:nil];
    allapot("hiba-jelezve", mi);
    if ([self.forgatokonyv isEqualToString:@"betoltes"]) {
        if ([mod_ isEqualToString:@"gl"]) {
            allitas(@"OpenGL a videófolyamatban", @NO, true, mi);
            return [self inditas:@"sw"];
        }
        allitas(@"Képátadás processzoros rajzolással", @NO, false, mi);
        allapot("vege", @"hibával");
        return [self kilep:1];
    }
    if ([self.forgatokonyv isEqualToString:@"film"]) return [self kilep:1];
    if (volt_) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [self inditas:@"gl"]; });
}

- (void)kocka:(IOSurface*)kep {
    [kep lockWithOptions:kIOSurfaceLockReadOnly seed:nullptr];
    const int n = kockaSorszam(static_cast<const uint8_t*>(kep.baseAddress), static_cast<size_t>(kep.bytesPerRow), static_cast<int>(kep.width), static_cast<int>(kep.height));
    [kep unlockWithOptions:kIOSurfaceLockReadOnly seed:nullptr];
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self->hibas_) return;
        [CATransaction begin];
        CATransaction.disableActions = YES;
        self->kep_.contents = kep;
        [CATransaction commit];
        [CATransaction flush];
        const double t = most();
        if (n < 0) { ++self->rossz_; return; }
        ++self->jo_;
        if (self->latott_[n]++ == 0) sor(@{ @"mit" : @"kep", @"ido" : @(t), @"kocka" : @(n) });
        if (!self->megy_ && self->jo_ >= 5) { self->megy_ = YES; [self megy]; }
    });
}
- (void)adat:(NSDictionary*)a {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (a[@"hwdec"]) self->hwdec_ = a[@"hwdec"];
        sor(@{ @"mit" : @"adat", @"mod" : self->mod_, @"allapot" : a, @"ures" : @(self->hang_.ures.load()), @"rossz" : @(self->rossz_) });
    });
}

// ------------------------------------------------------------------ forgatókönyvek
- (void)utana:(double)mp mit:(void (^)(void))fv {
    const int ez = elo_;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(mp * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ if (ez == self->elo_) fv(); });
}
/** Az új film képe megjelent. */
- (void)megy {
    NSString* mennyi = [NSString stringWithFormat:@"az első képig %.2f s", most() - indult_];
    if ([self.forgatokonyv isEqualToString:@"betoltes"]) {
        const BOOL gl = [mod_ isEqualToString:@"gl"];
        [self utana:4 mit:^{
            NSString* r = [NSString stringWithFormat:@"%d olvasható kocka, %d rossz, %@", self->jo_, self->rossz_, mennyi];
            allitas(gl ? @"Képátadás OpenGL-lel" : @"Képátadás processzoros rajzolással", @(self->jo_ > 30 && self->rossz_ == 0), gl, r);
            if (gl) {
                NSString* h = self->hwdec_ ?: @"";
                const BOOL van = [h containsString:@"videotoolbox"];
                allitas(@"VideoToolbox", van ? (id)@YES : (id)NSNull.null, false, h.length ? h : @"nincs adat");
                const int ez = self->elo_;
                [[self->kapcsolat_ remoteObjectProxyWithErrorHandler:^(NSError*) {}] allj:^{
                    dispatch_async(dispatch_get_main_queue(), ^{ if (ez == self->elo_) [self inditas:@"sw"]; });
                }];
                return;
            }
            allapot("vege", [NSString stringWithFormat:@"gyorsítás: %@", self->hwdec_ ?: @"-"]);
            [self kilep:0];
        }];
        return;
    }
    if ([self.forgatokonyv isEqualToString:@"hiba"]) {
        allapot(volt_ ? "ujra" : "ablak", mennyi);
        volt_ = YES;
        return;
    }
    allapot("ablak", mennyi);
    [self utana:15 mit:^{ [self->ablak_ toggleFullScreen:nil]; }];
}
- (void)windowDidEnterFullScreen:(NSNotification*)n {
    [self helyez];
    [self utana:1 mit:^{ allapot("teljes", NSStringFromSize(self->ablak_.frame.size)); }];
    [self utana:15 mit:^{ [self->ablak_ toggleFullScreen:nil]; }];
}
- (void)windowDidExitFullScreen:(NSNotification*)n {
    [self helyez];
    [self utana:1 mit:^{ allapot("vissza", @""); }];
    [self utana:15 mit:^{ allapot("vege", @""); [self kilep:0]; }];
}
- (void)kilep:(int)kod {
    ++elo_;
    [ora_ invalidate];
    [kapcsolat_ invalidate];
    kapcsolat_ = nil;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{
        self->hang_.zar();
        self->motor_.ki.zar();
        fflush(nullptr);
        _exit(kod);
    });
}
@end

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        NSMutableDictionary<NSString*, NSString*>* a = [NSMutableDictionary new];
        for (int i = 1; i + 1 < argc; i += 2) a[@(argv[i])] = @(argv[i + 1]);
        g_naplo = fopen((a[@"--naplo"] ?: @"/dev/stdout").UTF8String, "a");
        static Proba* p = [Proba new];
        p.forgatokonyv = a[@"--forgatokonyv"] ?: @"film";
        p.konyvtar = a[@"--konyvtar"] ?: @"";
        p.film = a[@"--film"] ?: @"";
        signal(SIGTERM, SIG_IGN);
        static dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(t, ^{ [p kilep:0]; });
        dispatch_resume(t);
        NSApplication* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        app.delegate = p;
        [app run];
    }
    return 0;
}
