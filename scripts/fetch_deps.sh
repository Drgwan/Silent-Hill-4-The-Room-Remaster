#!/usr/bin/env bash
# Fetch third-party build dependencies into tools/ (gitignored).
set -e
cd "$(dirname "$0")/.."
mkdir -p tools/deps
clone() { [ -d "$2/.git" ] || git clone -q --depth 1 ${3:+--branch $3} "$1" "$2"; echo "ok $2"; }
clone https://github.com/libsdl-org/SDL.git tools/deps/SDL release-3.4.20
clone https://github.com/ocornut/imgui.git tools/deps/imgui
clone https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator.git tools/deps/D3D12MA v3.3.0
clone https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK.git tools/deps/FidelityFX-SDK v2.4.0
clone https://github.com/jmacd/xdelta.git tools/deps/xdelta3
clone https://github.com/cutarev/sh3-nx.git tools/sh3-nx
if [ ! -d tools/deps/streamline/include ]; then
  curl -sL -o tools/streamline.zip https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.16/streamline-sdk-v2.14.16.zip
  mkdir -p tools/deps/streamline && (cd tools/deps/streamline && unzip -q ../../streamline.zip)
  rm -f tools/streamline.zip
fi
echo "ok streamline"
mkdir -p tools/deps/miniz
[ -f tools/deps/miniz/miniz.h ] || curl -sL -o tools/deps/miniz/miniz.h https://raw.githubusercontent.com/richgel999/miniz/v114/miniz.c
echo "ok miniz"
# ncnn prebuilt (Vulkan) for hdbuild/ (SH4R_HDBuild.exe)
if [ ! -f tools/deps/ncnn-20261020-windows-vs2022/x64/lib/ncnn.lib ]; then
  curl -sL -o tools/ncnn.zip https://github.com/Tencent/ncnn/releases/download/20261020/ncnn-20261020-windows-vs2022.zip
  (cd tools/deps && unzip -q ../ncnn.zip)
  rm -f tools/ncnn.zip
fi
echo "ok ncnn"
# Local fixes to xboxrecomp (idempotent).
for p in scripts/patches/xboxrecomp-*.patch; do
  git -C tools/sh3-nx apply --check "../../$p" 2>/dev/null && git -C tools/sh3-nx apply "../../$p" && echo "applied $p" || echo "skip $p (already applied?)"
done
echo DONE
