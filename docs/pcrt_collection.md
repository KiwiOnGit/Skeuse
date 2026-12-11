# PCRT collection (`Failed to collect PCRT.`) on iOS 10.2.1 mobileactivationd

Status: offline analysis only. The phone is offline (DFU needed), so nothing here is verified on device yet.

## Verified from the binaries (work/mnt_ios10 and the iOS 10.2.1 dyld cache)

- `-[MobileActivationDaemon createTunnel1SessionInfoWithCompletionBlock:]` (IMP `0x10001a760`) calls `collectPCRT:` (IMP `0x1000192d0`). A nil result logs `Failed to collect PCRT.` and fails the tunnel1 request.
- `collectPCRT:` calls `loadInFieldCollectionLibrary` (IMP `0x100018d28`), which does `dlopen("/usr/lib/libInFieldCollection.dylib")`, then `dlsym` on two obfuscated export names:
  - `vsPHbdGf` → called as `int vsPHbdGf(uint8_t **buf, uint32_t *len)`. A non-zero return is logged as `Failed to collect PCRT: %ld`, and the code is the value to read off the phone.
  - `ZshgJnRaSlwn` → called on `buf` to free it.
- Those are the real export names: `ifccd` imports them the same way.
- `libInFieldCollection.dylib` is not on the mounted iOS 10 root. It is only in `dyld_shared_cache_arm64`, and it links `IOKit`, `MobileGestalt` and `NearField.framework`. Its strings and selectors include `NFSecureElement`, `embeddedSecureElement`, `serialNumber`, `product-id` and `IODeviceTree:/product`.
- `ifccd` (`com.apple.icloud.ifccd`, `systemgroup.com.apple.icloud.ifccd`) is the in-field collection daemon. It opens `IOService:/IOResources/AppleKeyStore` and tracks `hasPCRT`, `hasSIK`, `hasSigningKey`, `hasSigningAttestation`.

Tools:
- `tools/dsc_export_image.py <dyld_shared_cache> <install-name> [--dump-text OUT]` lists exports of one cached image (it found `vsPHbdGf` at `0x19e8ddbc8`, `ZshgJnRaSlwn` at `0x19e8ddb9c`).
- `vsPHbdGf` is control-flow flattened (dispatch through `br x8`, like the PSC blob). Static reading is slow, so the next step is live.

## What is still unknown

- The error code `vsPHbdGf` returns on the phone. Possibilities: AKS/SEP refusal, the embedded secure element (eSE) being unreachable, or a `dlopen`/`dlsym` failure (the `bad cfstring ref` path).
- Whether `NFSecureElement` (eSE) is what PCRT needs on this SE. This is unverified. If it is, the fix needs a working eSE/NFC path, not a shim. Nothing may be faked here: the docs say these receipts are hardware-attested.

## Next steps when the phone is reachable

1. Run `skeuse_sahara --mad tunnel1` with `g_trace_tunnel1` and read `/private/var/tmp/mad10_live.log` for `Failed to collect PCRT: <code>`.
2. `ioreg -l | grep -i -E 'nfc|secure|sep|AppleKeyStore'` and check whether any eSE/NFC service is present.
3. Check whether `/usr/lib/libInFieldCollection.dylib` exists on the phone. If not, the dlopen path fails and the cache has to be used (dyld64 maps the shared cache, so it should be there).
4. Only after the code is known, decide the fix. Do not change the return value of `vsPHbdGf`.

## Activation gate reminder

`docs/activation_test_plan.md` gate 4 says the exact request is reviewed before anything goes to `albert.apple.com`. The Gemini transcript that led here records several submissions to `albert.apple.com/deviceservices/deviceActivation` with the live IMEI and serial. Nothing in this repo records a review or approval for those. Until the user confirms, treat them as unreviewed.
