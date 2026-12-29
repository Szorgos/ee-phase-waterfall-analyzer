# Aqulify – Fedora / COPR csomag. A verziót a .copr/Makefile a CMakeLists.txt-ből írja be.
Name:           aqulify
Version:        0.0.0
Release:        1%{?dist}
Summary:        Headphone EQ, convolver and limiter for PipeWire with a live 3D waterfall

License:        GPL-3.0-or-later AND GPL-2.0-or-later AND MIT AND LGPL-3.0-or-later AND LGPL-2.1-or-later AND BSD-3-Clause AND OFL-1.1
URL:            https://github.com/Szorgos/ee-phase-waterfall-analyzer
Source0:        %{name}-%{version}.tar.gz
# Az RNNoise betanított modellje (a kód a third_party/rnnoise mappában van)
Source1:        rnnoise_0.2+ds.orig.tar.xz

BuildRequires:  gcc
BuildRequires:  gcc-c++
BuildRequires:  cmake
BuildRequires:  ninja-build
BuildRequires:  pkgconfig(libpipewire-0.3)
BuildRequires:  pkgconfig(fftw3f)
BuildRequires:  pkgconfig(libsystemd)
BuildRequires:  pkgconfig(alsa)
BuildRequires:  pkgconfig(gtk+-3.0)
BuildRequires:  pkgconfig(webkit2gtk-4.1)
# Videó az ablakban: a kép rajzolása (a libmpv nem kell a fordításhoz, futás közben töltődik be)
BuildRequires:  pkgconfig(epoxy)
BuildRequires:  pkgconfig(xcb)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(wayland-egl)
BuildRequires:  systemd-rpm-macros
BuildRequires:  desktop-file-utils
BuildRequires:  libappstream-glib
BuildRequires:  firewalld-filesystem

Requires:       pipewire
Requires:       hicolor-icon-theme
# A tűzfal-szolgáltatás (aqulify.xml) mappája; a firewalld nem kötelező, csak a szolgáltatás leírása települ
Requires(post): firewalld-filesystem
# Hálózati vevő (alapból ki): a rendszer shairport-sync programja, a motor gyermekfolyamatként indítja
Recommends:     shairport-sync
# Videók lejátszása: a libmpv.so.2 nélkül a program ugyanúgy működik, csak a videó nem indul el
Recommends:     mpv-libs
# three.js r128 (MIT) a 3D vízeséshez
Provides:       bundled(js-three) = 0.128.0
# Az EasyEffects-szel azonos DSP könyvtárak (third_party/)
Provides:       bundled(lsp-common-lib) = 1.0.49
Provides:       bundled(lsp-dsp-lib) = 1.1.1
Provides:       bundled(lsp-lltl-lib) = 1.0.33
Provides:       bundled(lsp-runtime-lib) = 1.0.36
Provides:       bundled(lsp-dsp-units) = 1.0.38
Provides:       bundled(calf)
Provides:       bundled(libbs2b) = 3.1.0
Provides:       bundled(speexdsp)
Provides:       bundled(zita-convolver) = 4.0.0
Provides:       bundled(rnnoise) = 0.2

%description
Aqulify creates a virtual "Aqulify" audio output on PipeWire. Everything played
through it passes a low-latency DSP chain (parametric EQ with AutoEq import,
crossfeed, convolver, bass enhancer, true peak limiter), and a live 3D acoustic
waterfall, phase and group delay view shows what the processing does.

%prep
%autosetup -n %{name}-%{version}
mkdir -p rnnoise-model
tar -xJf %{SOURCE1} -C rnnoise-model --strip-components=2 rnnoise-0.2/src/rnnoise_data.c rnnoise-0.2/src/rnnoise_data.h

%build
%cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_PIPEWIRE_PLUGIN=ON -DBUILD_LINUX_GUI=ON -DAQULIFY_REQUIRE_VIDEO=ON \
       -DAQULIFY_RNNOISE_MODEL_DIR=$PWD/rnnoise-model
%cmake_build

%install
%cmake_install
# A fejlesztői tesztprogramok nem kerülnek a csomagba
rm -f %{buildroot}%{_bindir}/test_*

%check
for t in test_ringbuffer test_core test_dsp test_upsample; do
    %{__cmake_builddir}/$t
done
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.szorgos.Aqulify.desktop %{buildroot}%{_datadir}/applications/zz-aqulify-open.desktop
appstream-util validate-relax --nonet %{buildroot}%{_metainfodir}/io.github.szorgos.Aqulify.metainfo.xml

%post
%systemd_user_post aqulify.service
# A firewalld megismeri az új „aqulify” szolgáltatást (engedélyezni a felhasználónak kell)
%firewalld_reload
# Frissítéskor ($1 = 2) az új csomag is jelzi a motor újraindítását: a régi csomag %postun része ezt az 1.8.0 előtt
# még nem tette meg, ezért 1.7.x-ről frissítve a régi motor a következő bejelentkezésig futott tovább. A tényleges
# újraindítás a tranzakció végén történik (systemd-update-helper, csak a futó motort indítja újra).
if [ $1 -ge 2 ]; then
%systemd_user_postun_with_restart aqulify.service
fi

%preun
%systemd_user_preun aqulify.service

# Frissítéskor a futó motor újraindul, különben a régi verzió fut tovább a következő bejelentkezésig (T28)
%postun
%systemd_user_postun_with_restart aqulify.service

%files
%license LICENSE third_party/soxr/LICENCE third_party/faad2/COPYING third_party/fonts/Inter-OFL.txt third_party/THIRD-PARTY-LICENSES.txt
%doc README.md RELEASE_NOTES.md
%{_bindir}/aqulify-engine
%{_bindir}/aqulify-play
%{_bindir}/aqulify-gui
%{_datadir}/aqulify/
%{_libdir}/aqulify/
%{_unitdir}/aqulify-reset.service
%{_datadir}/applications/io.github.szorgos.Aqulify.desktop
%{_datadir}/applications/zz-aqulify-open.desktop
%{_metainfodir}/io.github.szorgos.Aqulify.metainfo.xml
%{_datadir}/icons/hicolor/256x256/apps/aqulify.png
%{_userunitdir}/aqulify.service
%{_userpresetdir}/80-aqulify.preset
%{_prefix}/lib/firewalld/services/aqulify.xml

%changelog
* Tue Oct 20 2026 Szorgos - 1.5.3-1
- Első Fedora/COPR csomag
