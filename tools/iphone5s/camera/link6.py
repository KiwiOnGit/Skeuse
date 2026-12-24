import re,subprocess,os
B=os.path.expanduser('~/skeuse5s/tc/linux/iphone/bin')
base=[B+'/ld','-arch','armv7s','-dylib','-bind_at_load','-platform_version','ios','6.0','6.0','-install_name','/usr/lib/skeuse_camfix6.dylib','-o','skeuse_camfix6.dylib','camfix6.o']
e=subprocess.run(base,capture_output=True,text=True).stderr
syms=sorted(set(re.findall(r'^  "(_[^"]+)"',e,re.M)))
g={'IOSurface':('/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface',[]),'CoreFoundation':('/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation',[]),'System':('/usr/lib/libSystem.B.dylib',[])}
for s in syms+['dyld_stub_binder']:
    g['IOSurface' if s.startswith('_IOSurface') else 'CoreFoundation' if s.startswith('_CF') else 'System'][1].append(s)
for n,(path,l) in g.items():
    open('z_%s.tbd'%n,'w').write('--- !tapi-tbd\ntbd-version: 4\ntargets: [ armv7s-ios ]\ninstall-name: %s\nexports:\n  - targets: [ armv7s-ios ]\n    symbols: [ %s ]\n...\n'%(path,', '.join(l)))
r=subprocess.run(base+['z_IOSurface.tbd','z_CoreFoundation.tbd','z_System.tbd'],capture_output=True,text=True)
print(syms); print(r.returncode,r.stderr[-800:])
subprocess.run([B+'/ldid','-S','skeuse_camfix6.dylib'])
