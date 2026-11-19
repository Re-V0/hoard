# Maintainer: re-v0
pkgname=hoard
pkgver=0.3.0
pkgrel=1
pkgdesc="A board of pictures that learns your taste from your B.LAIR_QT library"
arch=('x86_64')
url="https://gitlab.com/re-v0/hoard"
license=('MPL-2.0' 'MIT')
# python-pytorch is also provided by its CUDA and ROCm builds.
depends=('qt6-base' 'qt6-svg' 'hicolor-icon-theme' 'python' 'python-pytorch' 'python-numpy' 'python-pillow')
optdepends=('blairqt: the library HOARD learns from and saves into')
makedepends=('cmake' 'ninja' 'qt6-tools')
# A local package of the tree this file sits in: there is no public
# repository to fetch a tag from yet. Once there is, the source becomes
# "$pkgname::git+$url.git#tag=v$pkgver", as in B.LAIR_QT's PKGBUILD.
source=()

build() {
    cmake -S "$startdir" -B build \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr
    cmake --build build
}

check() {
    # Both halves; no network, no model, no visible window.
    QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
}

package() {
    DESTDIR="$pkgdir" cmake --install build
}
