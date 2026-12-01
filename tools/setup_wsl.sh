#!/bin/bash
# One-time, no-sudo setup of the WSL build environment.
#  - ~/vw/libarchive : host build of libarchive 3.8.11 (same version VitaSDK ships) for the harness
#  - ~/vitasdk       : VitaSDK toolchain + packages for building the VitaShell VPK
set -e
mkdir -p ~/vw && cd ~/vw
if [ ! -f ~/vw/libarchive/lib/libarchive.a ]; then
  curl -sSL -o la.tgz https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.gz
  echo "900fe9fc7237c2b04f090f3c3648de8fe597525771f5035016537ce2d667d12b  la.tgz" | sha256sum -c -
  tar xzf la.tgz && cd libarchive-3.8.11 && mkdir -p _b && cd _b
  cmake .. -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$HOME/vw/libarchive -DBUILD_SHARED_LIBS=OFF \
    -DENABLE_ACL=OFF -DENABLE_CAT=OFF -DENABLE_CPIO=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_TAR=OFF \
    -DENABLE_TEST=OFF -DENABLE_UNZIP=OFF -DENABLE_OPENSSL=OFF -DENABLE_LZMA=OFF -DENABLE_BZip2=OFF -DENABLE_ZSTD=OFF \
    -DENABLE_LZ4=OFF -DENABLE_LIBB2=OFF -DENABLE_XATTR=OFF -DENABLE_ICONV=OFF > /tmp/la_cmake.log
  make -j$(nproc) install > /tmp/la_make.log
fi
echo LIBARCHIVE_OK
export VITASDK=$HOME/vitasdk
export PATH=$VITASDK/bin:$PATH
if [ ! -x $VITASDK/bin/arm-vita-eabi-gcc ]; then
  cd ~/vw && rm -rf vdpm && git clone -q https://github.com/vitasdk/vdpm && cd vdpm
  ./bootstrap-vitasdk.sh > /tmp/vdpm.log 2>&1
  ./install-all.sh >> /tmp/vdpm.log 2>&1
fi
arm-vita-eabi-gcc --version | head -1
ls $VITASDK/arm-vita-eabi/lib/libarchive.a
