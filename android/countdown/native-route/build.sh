#!/usr/bin/env bash
# POSIX equivalent of build.ps1: cross-compiles the native route reader for
# Android arm64 with Zig.
# Usage: build.sh <zig-executable> <java-home> [jni-home]
#   java-home : JDK used by Gradle (needs a valid JAVA_HOME layout)
#   jni-home  : JDK that provides include/jni.h; defaults to java-home.
#               Pass a full JDK here when java-home points at a JRE (e.g. the
#               Android Studio JBR, which ships without C headers).
set -euo pipefail

ZIG="${1:?usage: build.sh <zig> <java-home> [jni-home]}"
JAVA_HOME_ARG="${2:?usage: build.sh <zig> <java-home> [jni-home]}"
JNI_HOME="${3:-$JAVA_HOME_ARG}"

TASK_ROOT="$(cd "$(dirname "$0")" && pwd)"
TASK_ZIG_DIR="$(cd "$(dirname "$ZIG")" && pwd)"
TASK_OUTPUT="$TASK_ROOT/../app/src/main/jniLibs/arm64-v8a"
mkdir -p "$TASK_OUTPUT"

export ZIG_GLOBAL_CACHE_DIR="$TASK_ROOT/.cache"
TASK_STUBS="$TASK_ROOT/link-stubs"
mkdir -p "$TASK_STUBS"

for task_lib in dl c; do
  flags=(c++ -target aarch64-linux-android -shared -nostdlib -fPIC -fno-builtin "-Wl,-soname,lib${task_lib}.so")
  if [ "$task_lib" = "dl" ]; then flags+=(-DSTUB_DL); fi
  "$ZIG" "${flags[@]}" "$TASK_ROOT/link-stub.cpp" -o "$TASK_STUBS/lib${task_lib}.so"
done

jni_inc=(-I "$JNI_HOME/include")
for sub in darwin linux win32; do
  [ -d "$JNI_HOME/include/$sub" ] && jni_inc+=(-I "$JNI_HOME/include/$sub")
done

"$ZIG" c++ -target aarch64-linux-android -std=c++17 -O2 -fPIC -shared \
  -nostdlib -nostdinc -nostdinc++ -fno-exceptions -fno-rtti -fno-stack-protector \
  -Wl,-soname,libmotonav_route.so -Wl,--no-as-needed \
  "$TASK_STUBS/libdl.so" "$TASK_STUBS/libc.so" \
  -I "$TASK_ROOT/include" "${jni_inc[@]}" -isystem "$TASK_ZIG_DIR/lib/include" \
  "$TASK_ROOT/route_bridge.cpp" -o "$TASK_OUTPUT/libmotonav_route.so"
