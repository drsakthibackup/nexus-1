# NEXUS-1: Dock-first development contract

Primary objective: instant selection of compatible deployed synthesizer modules on resident NEXUS OS, controlled by FM1 Home or NEXUS-1. ESP32 SD is the package store, not FM1 executable memory. Use FM1 Dock as primary architecture reference. FM1 Buddy-style full firmware replacement is a separate recovery/maintenance feature, not the SWAP acceptance test.

## Next hardware milestone
1. Identify a genuine compatible Dock module and its ABI against resident NEXUS OS.
2. Deploy from SD through Dock BEGIN/DATA/COMMIT, verify CRC and resident module list.
3. Select the deployed module, verify sound and controls, switch back without full firmware flash or reboot.
4. Repeat with a second genuine module; measure selection latency separately from initial deployment time.
5. Keep stock .fwsc packages separate; do not imply arbitrary standalone images are loadable modules. Port or rebuild where source and license permit.

Build 598 stock updater failed at loader discovery. Do not make another stock updater retry a prerequisite for Dock work. Preserve OTA, existing library and recovery paths. CI success is not hardware acceptance. Do not request a hardware flash for documentation-only changes.
