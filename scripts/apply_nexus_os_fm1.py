#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Apply the NEXUS OS FM1 presentation overlay to the pinned resident host."""
from pathlib import Path
from itertools import groupby
import sys
from PIL import Image

def replace_once(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f"Upstream source anchor mismatch: {old[:80]!r}")
    return text.replace(old, new, 1)

def asset_header(path):
    with Image.open(path) as image:
        if image.mode != "P" or image.size != (224, 84):
            raise SystemExit("Expected the approved 224x84 indexed FM1 asset")
        pixels = list(image.getdata())
        palette = image.getpalette()
    if max(pixels) >= 16:
        raise SystemExit("FM1 splash requires at most sixteen palette colours")
    palette = (palette + [0] * 48)[:48]
    colors = [((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
              for r, g, b in zip(palette[0::3], palette[1::3], palette[2::3])]
    packed = []
    for index, run in groupby(pixels):
        length = sum(1 for _ in run)
        while length:
            count = min(16, length)
            packed.append(((count - 1) << 4) | index)
            length -= count
    decoded = [code & 15 for code in packed for _ in range((code >> 4) + 1)]
    if decoded != pixels:
        raise SystemExit("Splash RLE verification failed")
    if len(packed) > 5000:
        raise SystemExit("Splash exceeds resident host asset budget")
    lines = [", ".join(f"0x{v:02x}" for v in packed[i:i+20]) for i in range(0, len(packed), 20)]
    return ("/* SPDX-License-Identifier: GPL-3.0-only */\n"
            "/* Generated from the approved NEXUS OS indexed splash PNG. */\n"
            "#define NEXUS_SPLASH_W 224u\n#define NEXUS_SPLASH_H 84u\n"
            "static const uint16_t nexus_splash_palette[16] = {"
            + ", ".join(f"0x{v:04x}" for v in colors) + "};\n"
            "static const uint8_t nexus_splash_rle[] = {\n    "
            + ",\n    ".join(lines) + "\n};\n")

UI = r'''
/* NEXUS OS presentation overlay: reuse the resident canvas; no extra framebuffer.
 * The logo is the user's approved blue/violet image, with a native progress
 * bar drawn separately. A bounded, interruptible presentation hold is used only on normal boot. */
#include "nexus_splash.h"
COLD static void nexus_boot_logo(void)
{
    uint32_t i, pos = 0;
    cv_begin(NEXUS_SPLASH_W, NEXUS_SPLASH_H, C_BLACK);
    for (i = 0; i < sizeof(nexus_splash_rle); ++i) {
        uint8_t code = nexus_splash_rle[i];
        uint32_t n = (code >> 4) + 1u;
        uint16_t color = swap16(nexus_splash_palette[code & 15u]);
        while (n-- && pos < NEXUS_SPLASH_W * NEXUS_SPLASH_H)
            cv_px[pos++] = color;
    }
    cv_blit(8, 52);
    draw_text_box(0, 151, 240, &FONT_S, "INDEXED SYNTHS", RGB(120, 220, 255), 1);
    lcd_fill(24, 179, 192, 8, RGB(38, 34, 65));
    lcd_fill(24, 179, 96, 8, RGB(0, 185, 255));
    lcd_sync();
}
COLD static void nexus_boot_prepared(void)
{
    draw_text_box(0, 151, 240, &FONT_S, "STARTING SYNTH", RGB(180, 140, 255), 1);
    lcd_fill(120, 179, 96, 8, RGB(180, 60, 255));
    lcd_sync();
}
/* Finish the presentation without blocking a recovery request, a live input
 * or a pending host handshake. No module or updater command is serviced until
 * the original startup sequence completes; pending frames remain queued. */
COLD static void nexus_boot_hold(uint32_t started)
{
    while ((uint32_t)(fm1_ticks() - started) < 2000u * 1000u * FM1_TICKS_PER_US) {
        const uint8_t *frame;
        uint32_t length;
        if (fm1_in.buttons >> BTN_OCT_DOWN & 1u)
            rescue_late();
        if (fm1_in.buttons || fm1_in.notes || usb.ota_req || usb.uboot_req ||
            mi_w != mi_r || ota_frame_get(&frame, &length))
            break;
        fm1_wdt_feed();
        usb_retry(fm1_ms);
        fm1_delay_ms(5);
    }
}
'''
def main():
    root = Path(sys.argv[1])
    path = root / "firmware/src/dock.c"
    src = path.read_text()
    src = replace_once(src, '#define APP_NAME "FM1-DOCK"', '#define APP_NAME "NEXUS OS"')
    src = replace_once(src, 'case 0: put_s(p, "fm1-dock " AB_VER);', 'case 0: put_s(p, "NEXUS OS 0.2 (NX02-P4)");')
    src = replace_once(src, 'hb_log_u32("fm1-dock " APP_VER " boot, reset",', 'hb_log_u32("NEXUS OS 0.2 boot, reset",')
    src = replace_once(src, 'draw_text_box(0, 30, 240, &FONT_S, "MODULES", C_OFF, 1);',
                       'draw_text_box(0, 30, 240, &FONT_S, "NEXUS SYNTHS", RGB(60, 205, 255), 1);')
    src = replace_once(src, 'cv_begin(240, 28, i == sel ? RGB(40, 30, 60) : C_BLACK);',
                       'cv_begin(240, 28, i == sel ? RGB(23, 32, 75) : C_BLACK);')
    # Keep the upstream ABI and hardware/package ID; distinguish our host in INFO.
    src = replace_once(src, 'put_s((char *)b + IN_VER, APP_VER);',
                       'put_s((char *)b + IN_VER, "NEXUS OS 0.2");')
    # The USB updater product stays FM-1_921 across releases. Give INFO a
    # separate NEXUS build ID so the companion can verify a real update.
    src = replace_once(src, 'put_s((char *)b + IN_BUILD, APP_BUILD);',
                       'put_s((char *)b + IN_BUILD, "NX02-P4");')
    # Slot zero is special: find_key returns zero both for built-in SINE and
    # a missing name. Match its displayed name explicitly before effect lookup.
    src = replace_once(src, 'if (cmd == D_SELECT && !k) {',
                       'if (cmd == D_SELECT && !k && name_key(name) != name_key(mods[0].name)) {')
    src = replace_once(src, 'static void app_main(void)\n{', UI + '\nstatic void app_main(void)\n{')
    # Track when the actual logo has appeared, separately from the start of boot.
    src = replace_once(src, '    uint32_t prev = 0, k, full = 1, picker = 0, sel = 0, t_top = 0, held_any = 0, safe = 0;',
                       '    uint32_t prev = 0, k, full = 1, picker = 0, sel = 0, t_top = 0, held_any = 0, safe = 0;\n'
                       '    uint32_t nexus_logo_at = 0, nexus_logo_shown = 0;')
    # Run only on normal boot and check the rescue key around the presentation.
    src = replace_once(src, '    safe = (fm1_in.buttons >> BTN_OCT_UP) & 1u;\n    ble_boot(safe);',
                       '    safe = (fm1_in.buttons >> BTN_OCT_UP) & 1u;\n'
                       '    if (fm1_in.buttons >> BTN_OCT_DOWN & 1u) rescue_late();\n'
                       '    if (!safe && !bootguard.failed) {\n'
                       '        nexus_boot_logo(); nexus_logo_at = fm1_ticks(); nexus_logo_shown = 1;\n'
                       '    }\n'
                       '    if (fm1_in.buttons >> BTN_OCT_DOWN & 1u) rescue_late();\n'
                       '    ble_boot(safe);')
    src = replace_once(src, '    fx_start();\n    lcd_fill(0, 0, 240, 240, C_BLACK);',
                       '    fx_start();\n'
                       '    if (fm1_in.buttons >> BTN_OCT_DOWN & 1u) rescue_late();\n'
                       '    if (!safe && !bootguard.failed && nexus_logo_shown) {\n'
                       '        nexus_boot_prepared(); nexus_boot_hold(nexus_logo_at);\n'
                       '    }\n'
                       '    if (fm1_in.buttons >> BTN_OCT_DOWN & 1u) rescue_late();\n'
                       '    lcd_fill(0, 0, 240, 240, C_BLACK);')
    header = asset_header(Path(sys.argv[2]))
    path.with_name("nexus_splash.h").write_text(header)
    path.write_text(src)
    print("NEXUS OS FM1 presentation overlay applied; RGB565 RLE round-trip checked.")

if __name__ == "__main__":
    main()
