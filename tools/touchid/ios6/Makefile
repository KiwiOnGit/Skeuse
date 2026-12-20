# iOS 6 side of Touch ID (armv7, Theos with an iOS 9.3 SDK; tools/touchid/build_touchid.sh runs it).
#   SkeuseTouchIDSB       SpringBoard: Touch ID unlock on the Lock screen + the Skeuse software passcode
#   SkeuseTouchIDPasscode Settings: Touch ID section in General > Touch ID & Passcode, enrollment UI,
#                         passcode sheets backed by the Skeuse passcode store
TARGET := iphone:clang:9.3:6.0
ARCHS = armv7

include $(THEOS)/makefiles/common.mk

LIBRARY_NAME = SkeuseTouchIDSB SkeuseTouchIDPasscode

SkeuseTouchIDSB_FILES = springboard/SkeuseTouchIDSB.m common/SKTouchIDClient.m common/SKPasscodeStore.m
SkeuseTouchIDSB_FRAMEWORKS = UIKit AudioToolbox CoreFoundation Security
SkeuseTouchIDSB_INSTALL_PATH = /Library/MobileSubstrate/DynamicLibraries
SkeuseTouchIDSB_CFLAGS = -fno-objc-arc -Wno-deprecated-declarations
SkeuseTouchIDSB_LDFLAGS = -Wl,-U,_memchr -Wl,-U,_memcpy -Wl,-U,_memset

SkeuseTouchIDPasscode_FILES = common/SKPasscodeStore.m prefs/SKPasscodeHook.m prefs/SKTouchIDListController.m prefs/SKEnrollController.m prefs/SKFingerprintView.m common/SKTouchIDClient.m
SkeuseTouchIDPasscode_FRAMEWORKS = UIKit CoreGraphics AudioToolbox Security
SkeuseTouchIDPasscode_PRIVATE_FRAMEWORKS = Preferences
SkeuseTouchIDPasscode_LDFLAGS = -Wl,-U,_strcmp -Wl,-U,_memchr -Wl,-U,_memcpy -Wl,-U,_memset
SkeuseTouchIDPasscode_INSTALL_PATH = /Library/MobileSubstrate/DynamicLibraries
SkeuseTouchIDPasscode_CFLAGS = -fno-objc-arc -Wno-deprecated-declarations

include $(THEOS_MAKE_PATH)/library.mk
