LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := libchams
LOCAL_SRC_FILES := zygisk_module.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)
LOCAL_CPP_FEATURES := exceptions
LOCAL_LDLIBS := -llog -lGLESv2 -lEGL
include $(BUILD_SHARED_LIBRARY)