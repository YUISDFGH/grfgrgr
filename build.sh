#!/bin/bash
export NDK_HOME=/path/to/android-ndk
$NDK_HOME/ndk-build
cp libs/arm64-v8a/libchams.so PUBG_Chams_Distance/libs/arm64-v8a/
zip -r PUBG_Chams_Distance.zip PUBG_Chams_Distance