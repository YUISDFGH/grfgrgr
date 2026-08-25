#!/system/bin/sh
# Zygisk module installer

SKIPUNZIP=1
MODPATH=${0%/*}

mkdir -p $MODPATH/zygisk
cp -f $MODPATH/libs/arm64-v8a/libchams.so $MODPATH/zygisk/arm64-v8a.so

set_perm_recursive $MODPATH 0 0 0755 0644
