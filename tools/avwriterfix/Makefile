# Substrate tweak loaded into anything that links AVFoundation (Theos, iOS 9.3 SDK, armv7).
TARGET := iphone:clang:9.3:6.0
ARCHS = armv7
include $(THEOS)/makefiles/common.mk
LIBRARY_NAME = SkeuseAVWriterFix
SkeuseAVWriterFix_FILES = SkeuseAVWriterFix.m
SkeuseAVWriterFix_FRAMEWORKS = Foundation
SkeuseAVWriterFix_CFLAGS = -fno-objc-arc
SkeuseAVWriterFix_INSTALL_PATH = /Library/MobileSubstrate/DynamicLibraries
include $(THEOS_MAKE_PATH)/library.mk
