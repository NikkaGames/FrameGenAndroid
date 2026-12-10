LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := interp
LOCAL_SRC_FILES := gpu.cpp player.cpp hud.cpp meter.cpp
LOCAL_CPPFLAGS := -std=c++14 -Wall -Wextra -Werror
LOCAL_CPP_FEATURES := exceptions
LOCAL_LDFLAGS := -Wl,-z,max-page-size=16384
LOCAL_LDLIBS := -landroid -lEGL -lGLESv2 -ldl -llog
include $(BUILD_SHARED_LIBRARY)
