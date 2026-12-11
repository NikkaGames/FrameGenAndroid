LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := interp
LOCAL_SRC_FILES := gpu.cpp hints.cpp player.cpp hud.cpp meter.cpp
LOCAL_CPPFLAGS := -std=c++14 -Wall -Wextra -Werror
LOCAL_CPP_FEATURES := exceptions
LOCAL_LDFLAGS := -Wl,-z,max-page-size=16384
LOCAL_LDLIBS := -landroid -lEGL -lGLESv3 -ldl -llog
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := motion
LOCAL_SRC_FILES := infer.cpp
LOCAL_CPPFLAGS := -std=c++14 -Wall -Wextra -Werror
LOCAL_CPP_FEATURES := exceptions
LOCAL_LDFLAGS := -Wl,-z,max-page-size=16384
LOCAL_LDLIBS := -lneuralnetworks -ldl -llog
include $(BUILD_EXECUTABLE)

ifneq ($(MOTION_LIBS),)
motion_lib := $(MOTION_LIBS)/$(TARGET_ARCH_ABI)/libmotion.so
$(motion_lib): $(TARGET_OUT)/motion
	@mkdir -p $(dir $@)
	$(TARGET_STRIP) --strip-unneeded -o $@ $<
interp: $(motion_lib)
all: $(motion_lib)
endif
