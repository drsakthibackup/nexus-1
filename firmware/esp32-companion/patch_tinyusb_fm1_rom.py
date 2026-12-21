#!/usr/bin/env python3
"""Patch TinyUSB 0.21 MSC enumeration for the JieLi WL82 FM1 ROM.

The ROM exposes USB Mass Storage Bulk-Only Transport but is not a normal disk.
TinyUSB's stock host waits for TEST UNIT READY and READ CAPACITY before it calls
the application mount callback. The WL82 ROM is instead ready for proprietary
16-byte CDB commands as soon as its bulk endpoints are configured.
"""

from pathlib import Path
import sys

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(".pio/libdeps/es3c28p")
candidates = list(root.glob("**/src/class/msc/msc_host.c"))
if len(candidates) != 1:
    raise SystemExit(f"expected one TinyUSB msc_host.c under {root}, found {len(candidates)}")

path = candidates[0]
source = path.read_text()
marker = "NEXUS_FM1_ROM_EARLY_MOUNT"
if marker in source:
    print(f"{path}: FM1 ROM patch already present")
    raise SystemExit(0)

needle = """  p_msc->configured = true;

  //------------- Get Max Lun -------------//
"""
replacement = """  p_msc->configured = true;

  // NEXUS_FM1_ROM_EARLY_MOUNT
  // JieLi WL82 UBOOT is USB MSC/BOT, but it is a command transport rather
  // than a normal disk. Do not wait forever for TUR/READ CAPACITY.
  uint16_t vid = 0, pid = 0;
  if (tuh_vid_pid_get(daddr, &vid, &pid) &&
      vid == 0x4C4A && pid == 0x8057) {
    p_msc->max_lun = 1;
    p_msc->mounted = true;
    tuh_msc_mount_cb(daddr);
    usbh_driver_set_config_complete(daddr, p_msc->itf_num);
    return true;
  }

  //------------- Get Max Lun -------------//
"""
if source.count(needle) != 1:
    raise SystemExit("TinyUSB 0.21 MSC configuration anchor not found exactly once")

path.write_text(source.replace(needle, replacement))
print(f"{path}: enabled early mount for FM1 ROM 4C4A:8057")
