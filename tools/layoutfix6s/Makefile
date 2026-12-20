TARGET := iphone:clang:9.3:6.0
ARCHS = armv7s

include $(THEOS)/makefiles/common.mk

TWEAK_NAME = Skeuse6sLayoutFix
Skeuse6sLayoutFix_FILES = ../Skeuse6sLayoutFix.m
Skeuse6sLayoutFix_FRAMEWORKS = UIKit QuartzCore
Skeuse6sLayoutFix_CFLAGS = -fno-objc-arc -Wno-deprecated-declarations
Skeuse6sLayoutFix_LDFLAGS = -Wl,-U,_memset -Wl,-U,_strcmp
Skeuse6sLayoutFix_PLIST = ../Skeuse6sLayoutFix.plist

include $(THEOS_MAKE_PATH)/tweak.mk
