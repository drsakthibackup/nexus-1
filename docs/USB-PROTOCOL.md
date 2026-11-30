# USB Protocol — Investigation Draft

**Status: exploratory; not a finalized specification.**

## Questions to resolve

1. Which device is USB host and which is USB device in the intended connection?
2. Does the FM1 expose USB CDC, USB MIDI, vendor-specific endpoints, or another transport?
3. Can the ESP32-S3 act as USB host in the selected board configuration while also using the display and SD card?
4. What descriptors, endpoints, packet sizes, and transfer limits are available?
5. Does existing FM1 Buddy or fm1-dock code define a transport that can be reused?

## Proposed logical message envelope

The following is a discussion scaffold only; field widths and encoding are not yet selected.

- Protocol version
- Message type
- Sequence/request identifier
- Payload length
- Payload
- Integrity check

## Candidate message families

- HELLO / CAPABILITIES
- GET_STATUS
- LIST_ENGINES
- SELECT_ENGINE
- TRANSFER_BEGIN
- TRANSFER_CHUNK
- TRANSFER_FINISH
- TRANSFER_ABORT
- GET_TRANSFER_STATUS
- GET_PRESET_LIST / LOAD_PRESET / SAVE_PRESET
- MIDI or parameter-control messages, if supported by the transport

## Transfer requirements

- Validate package metadata before transfer.
- Use bounded chunks and explicit acknowledgements.
- Verify the complete payload using a checksum or stronger integrity mechanism.
- Report progress and actionable errors.
- Never activate a package that fails compatibility or integrity checks.
- Define rollback/recovery behavior before enabling deployment.

## Decision log

No transport or wire format has been selected yet. Record decisions here only after source review and hardware validation.
