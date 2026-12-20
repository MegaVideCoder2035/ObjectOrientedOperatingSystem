#!/usr/bin/env bash

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

LLVM_SOURCE="$ROOT/third_party/llvm-project/llvm"
BUILD_DIR="$ROOT/build/llvm"
INSTALL_DIR="$ROOT/toolchain/install"

echo "Configuring LLVM/Clang..."

cmake \
    -S "$LLVM_SOURCE" \
    -B "$BUILD_DIR" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" \
    -DLLVM_ENABLE_PROJECTS="clang;lld" \
    -DLLVM_TARGETS_TO_BUILD="X86" \
    -DLLVM_DEFAULT_TARGET_TRIPLE="x86_64-unknown-none-elf" \
    -DLLVM_ENABLE_ASSERTIONS=ON

echo "Building LLVM/Clang..."

cmake --build "$BUILD_DIR"

echo "Installing compiler..."

cmake --install "$BUILD_DIR"

echo "Toolchain successfully built!"

"$INSTALL_DIR/bin/clang" --version
