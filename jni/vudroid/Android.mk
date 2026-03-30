LOCAL_PATH := $(call my-dir)
MUPDF_PATH := $(LOCAL_PATH)/../../mupdf-1.11-source

include $(CLEAR_VARS)

LOCAL_MODULE    := vudroid

LOCAL_SRC_FILES := \
	pdfdroidbridge.c \
	DjvuDroidBridge.cpp

# mupdf 1.11 exposes its public API under include/mupdf/
LOCAL_C_INCLUDES := \
	$(MUPDF_PATH)/include \
	$(LOCAL_PATH)/../djvudroid

LOCAL_CXX_INCLUDES := \
	$(LOCAL_PATH)/../djvudroid

# Link against the two mupdf static libs defined in jni/mupdf/Android.mk
LOCAL_STATIC_LIBRARIES := mupdf_core mupdf_thirdparty djvudroid

# Android log, z (zlib provided by mupdf_thirdparty now, but -lz is harmless)
LOCAL_LDLIBS := -llog -lz -lm

include $(BUILD_SHARED_LIBRARY)
