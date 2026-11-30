# Shared Protocol

Place versioned message definitions, constants, and protocol documentation here.

The transport and wire format are not finalized. See [USB Protocol Investigation](../../docs/USB-PROTOCOL.md).


## fm1-dock SysEx framing

A portable outer-frame codec is provided in `fm1dock_sysex.h`, with a round-trip/CRC test in `tests/fm1dock_sysex_test.cpp`.

Host-side test command:

    c++ -std=c++17 -Wall -Wextra -Werror -Ishared/protocol shared/protocol/tests/fm1dock_sysex_test.cpp -o /tmp/nexus1-protocol-test
    /tmp/nexus1-protocol-test

The codec implements only the SysEx envelope, 7-bit packing, and CRC-32. USB host enumeration, USB-MIDI packet transport, command payload schemas, retries, and device state management are not implemented yet.

The initial codec uses bounded static scratch buffers sized for the upstream documented receive limit. Before embedded integration, review memory placement and make scratch storage instance-owned or caller-provided if concurrent encode/decode is needed. Do not call encode and decode concurrently with the current static scratch buffers.
