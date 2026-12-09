#!/usr/bin/env bash
# apt-csomagok telepítése a CI-gépen: egy akadozó Ubuntu-tükör ne vigye el a lépés teljes idejét.
# Előbb csak letölt (ez szakítható meg időkorláttal), a telepítést már nem szakítja meg. Ha a letöltés nem sikerül
# időben, átáll az archive.ubuntu.com tükörre; a már letöltött csomagok megmaradnak. Csak x86-os Ubuntu-futtatóra.
# Használat: bash tools/ci/apt_install.sh csomag...
set -euo pipefail

mirrors="${AQ_APT_MIRRORS:-/etc/apt/apt-mirrors.txt}"
opts=(-o Acquire::http::Timeout=10 -o Acquire::https::Timeout=10 -o Acquire::Retries=3)

fetch() {
  sudo timeout 2m apt-get "${opts[@]}" update -q &&
    sudo timeout 6m apt-get "${opts[@]}" install -y -q --download-only "$@"
}

if ! fetch "$@"; then
  echo "::warning title=apt::a letöltés a futtató tükréről nem sikerült időben, átállás: archive.ubuntu.com"
  if [ -f "$mirrors" ]; then
    echo "http://archive.ubuntu.com/ubuntu/" | sudo tee "$mirrors" >/dev/null
  fi
  fetch "$@"
fi
sudo apt-get "${opts[@]}" install -y -q "$@"
