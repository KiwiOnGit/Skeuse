import plistlib,sys
plistlib.dump({"Label":"com.skeuse.glcd","ProgramArguments":["/usr/libexec/skeuse_glcd"],"UserName":"mobile","RunAtLoad":True,"KeepAlive":True,"ThrottleInterval":15,"StandardErrorPath":"/private/var/mobile/Library/Logs/skeuse_glcd.log"},open("com.skeuse.glcd.plist","wb"),fmt=plistlib.FMT_BINARY)
d=plistlib.load(open("bb.soft.plist","rb")); e=d["EnvironmentVariables"]; print("now",e)
e.update({"CA_NO_ACCEL":"0","CA_ENABLE_OGL":"1","CA_ENABLE_TILING":"0"}); print("gpu",e)
plistlib.dump(d,open("bb.gpu.plist","wb"),fmt=plistlib.FMT_BINARY)
