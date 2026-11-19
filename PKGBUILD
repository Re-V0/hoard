# Maintainer: re-v0
pkgname=hoard
pkgver=0.6.2
pkgrel=1
pkgdesc="A board of pictures that learns your taste from your B.LAIR_QT library"
arch=('x86_64')
url="https://gitlab.com/re-v0/hoard"
license=('MPL-2.0' 'MIT')
# python-pytorch is also provided by its CUDA and ROCm builds.
depends=('qt6-base' 'qt6-svg' 'hicolor-icon-theme' 'python' 'python-numpy' 'python-pillow')
# The CLIP add-on (likeness of pictures, search by description): HOARD
# works on tags without it. python-pytorch is also provided by its CUDA
# and ROCm builds.
optdepends=('python-pytorch: the CLIP add-on'
            'python-regex: the CLIP add-on, search by description'
            'blairqt: the library HOARD learns from and saves into')
makedepends=('cmake' 'ninja' 'qt6-tools')
# The tests run the add-on's code too.
checkdepends=('python-pytorch' 'python-regex')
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
