# Maintainer: Sharath
# Adapted from dolphin-emu-git AUR PKGBUILD (Daniel Peukert <daniel@peukert.cc>)

_projectname='dolphin'
if [[ "${OPTIMIZE,,}" == "on" ]]; then
	warning "Enabling Optimised Build, The binary might run only on your device only"
	_mainpkgname="$_projectname-extra-optimized"
	_toolpkgname="$_projectname-extra-tool-optimized"
else
	_mainpkgname="$_projectname-extra"
  _toolpkgname="$_projectname-extra-tool"
fi
pkgbase="$_mainpkgname-git"
pkgname=("$pkgbase" "$_toolpkgname-git")
pkgver=2609b.3290
pkgrel=1
pkgdesc='Dolphin Extra, an unofficial GameCube and Wii emulator fork'
_pkgdescappend=' - git version'
arch=('x86_64' 'aarch64')
url='https://github.com/sharath-5br2r/Dolphin-Extra'
license=('GPL-2.0-or-later')
depends=(
	# Based on the repo package
	'alsa-lib' 'bluez-libs' 'bzip2' 'curl' 'enet' 'ffmpeg' 'fmt' 'glibc'
	'glslang' 'hidapi' 'libevdev' 'libgcc' 'libgl' 'libpulse' 'libspng'
	'libstdc++' 'libusb' 'libx11' 'libxi' 'libxrandr' 'lz4' 'lzo' 'pugixml'
	'qt6-base' 'sdl3' 'sfml' 'speexdsp' 'systemd-libs' 'xxhash' 'xz' 'zlib'
	'zlib-ng' 'zstd'
	# Additional dependencies to replace vendored deps
	'cubeb' 'libiconv' 'llvm' 'minizip-ng'
)
makedepends=(
	'cmake' 'git' 'miniupnpc' 'ninja' 'python' 'qt6-svg' 'vulkan-headers'
)
if [[ "${OPTIMIZE,,}" == "on" ]]; then
	makedepends+=('clang')
fi
checkdepends=('gtest')
optdepends=('pulseaudio: PulseAudio backend')
if [[ "${OPTIMIZE,,}" == "on" ]]; then
	options=('lto')
else
	options=('!lto')
fi
source=()
b2sums=()

_sourcedirectory="$pkgbase"

prepare() {
	ln -sfn "$startdir" "$srcdir/$_sourcedirectory"
}

pkgver() {
	cd "$startdir"
	local tag count
	tag=$(git tag --list '[0-9][0-9][0-9][0-9]*' --sort=-v:refname | grep -E '^[0-9]{4}[a-z]?$' | head -n1)
	count=$(git rev-list --count "$tag..HEAD")
	printf '%s.%s\n' "$tag" "$count"
}

build() {
	cd "$srcdir/$_sourcedirectory/"

	local _cmake_args=(
		-DCMAKE_BUILD_TYPE=RelWithDebInfo
		-DCMAKE_SKIP_RPATH=ON
		-DCMAKE_INSTALL_PREFIX='/usr'
		-DDISTRIBUTOR='github.com/sharath-5br2r/Dolphin-Extra'
		-DENABLE_AUTOUPDATE=OFF
		-DENABLE_QT_UPDATER=OFF
		-DENABLE_TESTS=OFF
		-DENABLE_CLI_TOOL=ON
		-DUSE_SYSTEM_LIBS=ON
		-DUSE_SYSTEM_LIBMGBA=OFF
		-DUSE_SYSTEM_MBEDTLS=OFF
		-Wno-dev
	)
	if [[ "${OPTIMIZE,,}" == "on" ]]; then
		CFLAGS+=" -march=native -O3"
		CXXFLAGS+=" -march=native -O3"
		_cmake_args+=(
			-DCMAKE_C_COMPILER=clang
			-DCMAKE_CXX_COMPILER=clang++
			-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON
		)
	fi

	cmake -S '.' -B 'build-archpkg/' -G Ninja "${_cmake_args[@]}"
	cmake --build 'build-archpkg/'
}

check() {
	cd "$srcdir/$_sourcedirectory/"
	_checkversion="$(git describe | cut --delimiter='-' --fields=1-2)"

	_checkoutput="$(QT_QPA_PLATFORM='offscreen' "$srcdir/$_sourcedirectory/build-archpkg/Binaries/$_projectname-emu" --version)"
	printf '%s\n' "$_checkoutput"
	printf '%s\n' "$_checkoutput" | grep -q -E "^${_projectname^}( Extra)?( \[.+\])? ${_checkversion}(-dirty)?(-ICC)?$"
}

_package_main() {
	pkgdesc="$pkgdesc$_pkgdescappend"
	depends+=(
		'hicolor-icon-theme' 'miniupnpc' 'qt6-svg'
	)
	provides=("$_projectname-emu")
	conflicts=("$_projectname-emu")

	cd "$srcdir/$_sourcedirectory/"
	DESTDIR="$pkgdir" cmake --install 'build-archpkg/'
	install -Dm644 'Data/51-usb-device.rules' "$pkgdir/usr/lib/udev/rules.d/51-usb-device.rules"
	install -Dm644 'build-archpkg/Flatpak/org.DolphinEmu.dolphin-emu.metainfo.xml' "$pkgdir/usr/share/metainfo/org.DolphinEmu.dolphin-emu.metainfo.xml"

	rm -rf "$pkgdir/usr/bin/$_projectname-tool"
}

package_dolphin-extra-git() {
	_package_main
}

package_dolphin-extra-optimized-git() {
	_package_main
}

_package_tool() {
	pkgdesc="$pkgdesc - CLI-based utility for functions such as managing disc images$_pkgdescappend"
	provides=("$_projectname-emu-tool")
	conflicts=("$_projectname-emu-tool")

	cd "$srcdir/$_sourcedirectory/"
	install -Dm755 "build-archpkg/Binaries/$_projectname-tool" "$pkgdir/usr/bin/$_projectname-tool"
}

package_dolphin-extra-tool-git() {
	_package_tool
}

package_dolphin-extra-tool-optimized-git() {
	_package_tool
}

