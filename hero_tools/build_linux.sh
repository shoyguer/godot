#!/bin/bash
# Builds the Linux x86_64 export templates inside WSL (Ubuntu 22.04). Run it through build_linux.ps1.
#
# Works on a clone of the branch in the WSL disk (~/godot_hero), since /mnt/c is too slow for SCons.
# Only committed changes are built. Options match the Windows build: production, clang, ThinLTO.
#
# Usage: build_linux.sh <repo on /mnt/c> <accesskit folder on /mnt/c> <jobs> <target...>
set -euo pipefail

repo="$1"; accesskit="$2"; jobs="$3"; shift 3
llvm=15
src="$HOME/godot_hero"

if ! command -v "clang-$llvm" wayland-scanner pkg-config scons > /dev/null || ! python3 -c "import zstandard" 2> /dev/null; then
	export DEBIAN_FRONTEND=noninteractive
	apt-get update -qq
	apt-get install -y -qq "clang-$llvm" "lld-$llvm" "llvm-$llvm" g++ git pkg-config libwayland-bin python3-pip > /dev/null
	pip3 install -q scons zstandard
fi
export PATH="/usr/lib/llvm-$llvm/bin:$PATH"

git config --global --replace-all safe.directory '*'
branch="$(git -C "$repo" rev-parse --abbrev-ref HEAD)"
if [ ! -d "$src/.git" ]; then
	git clone -q --depth 1 --branch "$branch" "file://$repo" "$src"
else
	git -C "$src" fetch -q --depth 1 origin "$branch"
	git -C "$src" reset -q --hard FETCH_HEAD
fi
rm -rf "$HOME/accesskit"
cp -r "$accesskit" "$HOME/accesskit"
cd "$src"
echo "source: $branch $(git rev-parse --short HEAD), $(clang --version | head -1)"

for target in "$@"; do
	start=$SECONDS
	nice -n 19 scons -j "$jobs" platform=linuxbsd arch=x86_64 target="$target" \
		production=yes use_llvm=yes linker=lld lto=thin \
		debug_symbols=yes separate_debug_symbols=yes debug_paths_relative=yes \
		accesskit_sdk_path="$HOME/accesskit" progress=no warnings=no
	cp "bin/godot.linuxbsd.$target.x86_64.llvm" "$repo/bin/"
	echo "$target done in $(((SECONDS - start) / 60)) min"
done
