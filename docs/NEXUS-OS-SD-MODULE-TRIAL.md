# First SD resident module deployment

Build 526 was hardware-confirmed by the owner: the FM1 resident selector works
locally, NEXUS-1 discovers two synths, selection from NEXUS-1 changes the FM1
immediately, and local FM1 selection is reflected on the companion. The
source baseline is `baseline/nexus-os-two-way-build526` pinned to
`c7fa289ba460c5e9363a6d4801f0ceb2f9e1b1db`. Before a newer OTA is published,
CI preserves the exact Build 526 flash artifact and manifest in a recovery release.
The FM1 preview #2 package remains unchanged and is separately recoverable.
The separate two-second-logo FM1 preview #3 remains unpublished.

## Physical test sequence

1. Update the ESP32-S3 companion from the OTA screen. Keep the original FM1
   resident firmware and powered USB hub.
2. Go to SWAP > NEXUS OS > SD MODULES. PREPARE SD MODULE copies the embedded,
   pinned ENSEMBLE package to `/nexus/modules/ensemble.dock`. This creates a
   separate directory, never overwrites an existing file, and compares the
   reread file byte-for-byte with the approved fixture. The 36 FM1 and 6 SMK-37
   standalone firmware packages are not touched.
3. Check SD MODULE VERIFIED, and the reported free / contiguous flash block.
   The trial is restricted to the FM1 NEXUS OS 0.1 SINE+KEYS baseline, ABI 2,
   at least 11,532 bytes receive RAM and 12,288 contiguous free flash bytes.
4. Tap RAM TRANSFER TEST. The resident host temporarily stops the original
   synth, receives 256-byte chunks, then ABORT restores the previous synth.
   The companion performs HELLO/INFO/LIST readback before marking RAM TEST
   PASSED. It does not request a module flash write during this test.
5. Stop and report the result. After confirming the physical rehearsal, the
   distinct INSTALL ENSEMBLE action asks for a second tap within 10 seconds.
   It checks the SD file and fresh preflight again, resends all bytes, and
   issues a single COMMIT. Keep power and USB connected. No automatic COMMIT
   retry occurs if the reply is missing. If uncertain, inspect the FM1's
   actual HOME selector before any further action.
6. Confirm ENSEMBLE ACTIVE and three actual synths on both devices, play notes,
   switch both ways, and later verify the added module survives a reboot.

The module area is written once on installation; switching resident modules
afterward does not reflash the resident OS. Flash capacity and ABI are actual
constraints. The trial does not claim instantaneous use of an arbitrary
standalone .fwsc package or access to the full SD library from FM1 HOME. More
engines need compatible resident builds, source/licensing verification and
physical tests. The module is unmodified open-source ENSEMBLE; its exact
corresponding source and attribution are in assets/nexus-os/modules/NOTICE.md.

The simulated tests exercise the exact package, chunk acknowledgements,
wrong-offset abort, missing acknowledgement, capacity refusal, no commit
during rehearsal, disconnect invalidation, explicit single commit, uncertain
commit timeouts, and three-module readback. CI compiles the companion;
physical SD transfer, module installation and audio remain untested.

## On-device SD recovery

If PREPARE SD MODULE previously left `ensemble.part`, the companion now checks the exact bytes on every read. An explicit PREPARE tap reuses a valid stage or replaces only the app-owned incomplete staging file; other SD files and any pre-existing final `.dock` are preserved. If FAT rename fails, a fully verified `.part` file can serve as the SD source for the trial, and is rechecked before transfer. Partial writes and reads are handled in bounded chunks. No computer or SD reader is needed. The RAM rehearsal and separate install confirmation remain unchanged.
