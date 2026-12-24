cd ~/skeuse5s/glc; B=~/skeuse5s/tc/linux/iphone/bin; O=~/skeuse5s/port/tools/ondevice
sed 's/int main(void) {/int main(void) { setvbuf(stdout, 0, _IONBF, 0);/' $O/skeuse_glestest.c > glt.c
$B/clang -target armv7s-apple-ios6.0 -isysroot ~/skeuse5s/tc/sdks/iPhoneOS9.3.sdk -Os -fno-stack-protector -w -c glt.c -o t.o && $B/ld -arch armv7s -platform_version ios 6.0 6.0 -bind_at_load -undefined dynamic_lookup -e _main t.o $O/tbd/libSystem.tbd -o glestest 2>&1 | grep -v warning
$B/ldid -S glestest; ls -l glestest || exit 1
R=/tmp/glpay; rm -rf $R; mkdir -p $R/usr/lib $R/usr/libexec $R/private/var/root; cp -r ~/skeuse5s/work/gpu_A7gl/deploy/se_hardware/System $R/
rmdir $R/System/Library/PrivateFrameworks/{IOAccelerat10,GPUCompiler}.framework 2>/dev/null
rm -rf $R/System/Library/Frameworks $R/System/Library/PrivateFrameworks/IOAccelerat10.framework
cp libSkeuSEGLC.dylib $R/usr/lib/; cp skeuse_glcd $R/usr/libexec/; cp glestest $R/private/var/root/; find $R -type f -exec chmod 755 {} \;
(cd $R; find . -type f | sort; tar --owner=0 --group=0 -cf /tmp/glpay.tar $(find . -type f))
timeout 25 ~/ip.sh "cat > /private/var/root/glpay.tar; cd /; tar tf /private/var/root/glpay.tar | while read f; do true && echo EXISTS \$f; done; tar --no-same-owner -xf /private/var/root/glpay.tar && sync && rm /private/var/root/glpay.tar; ls -l /usr/libexec/skeuse_glcd /usr/lib/libSkeuSEGLC.dylib /System/Library/Extensions/AGXGLDriver.bundle" < /tmp/glpay.tar
timeout 45 ~/ip.sh "cd /private/var/root; ./glprobe 2>&1 | cut -c1-300 | head -5; (/usr/libexec/skeuse_glcd > glcd.log 2>&1 &); sleep 3; echo == glcd; cat glcd.log; (./glestest > gl.log 2>&1; echo exit \$? >> gl.log) & sleep 9; echo == test; cat gl.log; echo == glcd; cat glcd.log; dmesg | grep -iE 'agx|gpu|accel|glcd|glestest' | tail -12; ls -t /Library/Logs/CrashReporter /var/mobile/Library/Logs/CrashReporter | grep -iE 'gles|glcd' | head; uptime"
