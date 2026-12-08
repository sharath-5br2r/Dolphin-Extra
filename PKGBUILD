# Maintainer: Sharath
pkgname=dolphin-extra
pkgver=2609b.0
pkgrel=1
pkgdesc='Dolphin Extra, an unofficial GameCube and Wii emulator fork'
arch=('x86_64')
url='https://github.com/sharath-5br2r/Dolphin-Extra'
license=('GPL-2.0-or-later')
provides=('dolphin-emu')
conflicts=('dolphin-emu')
depends=(
  alsa-lib bluez-libs bzip2 curl enet ffmpeg glslang hicolor-icon-theme
  hidapi libevdev libgl libpulse libspng libusb libx11 libxi libxrandr
  lz4 lzo miniupnpc pugixml qt6-base qt6-svg sdl3 sfml speexdsp systemd-libs
  xxhash xz zlib zlib-ng zstd
)
makedepends=(
  alsa-lib cmake git glslang libevdev libpulse miniupnpc ninja pkgconf python
  qt6-base qt6-svg vulkan-headers
)
source=("git+https://github.com/sharath-5br2r/Dolphin-Extra.git")
sha256sums=('SKIP')

pkgver() {
  cd "$srcdir/Dolphin-Extra"
  local tag count
  tag=$(git tag --list '[0-9][0-9][0-9][0-9]*' --sort=-v:refname | grep -E '^[0-9]{4}[a-z]?$' | head -n1)
  tag=${tag:-2609b}
  count=$(git rev-list --count "$tag..HEAD")
  printf '%s.%s\n' "$tag" "$count"
}

build() {
  cmake -S "$srcdir/Dolphin-Extra" -B "$srcdir/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DUSE_SYSTEM_LIBS=ON \
    -DENABLE_AUTOUPDATE=OFF \
    -DENABLE_QT_UPDATER=OFF \
    -DENABLE_TESTS=OFF \
    -DENABLE_CLI_TOOL=ON
  cmake --build "$srcdir/build"
}

package() {
  DESTDIR="$pkgdir" cmake --install "$srcdir/build"
  install -Dm644 "$srcdir/Dolphin-Extra/COPYING" "$pkgdir/usr/share/licenses/$pkgname/COPYING"
  install -Dm644 "$srcdir/Dolphin-Extra/Readme.md" "$pkgdir/usr/share/doc/$pkgname/README.md"
}
