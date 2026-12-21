# ENSEMBLE resident module — first NEXUS SD deployment fixture

This exact 11,532-byte `ensemble.dock` file is taken unchanged from
[fm1-dock, commit 2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e](https://github.com/joakimeriksson/fm1-dock/tree/2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e).
Its SHA-256 is `42f8fcab6c0a5cbba45707c5186b0efcf42419985ec99dc98ddd623247d5b7e5`.
The generated C++ array is an exact byte-for-byte representation, not a new synth implementation.
The module is licensed GPL-3.0-only; its original authors and dependencies are credited in
[upstream LICENSING.md](https://github.com/joakimeriksson/fm1-dock/blob/2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e/LICENSING.md).
The complete corresponding source, including the module build recipe, required headers,
dependencies, licenses and host tools, is in the pinned upstream tree above, and in the
[NEXUS OS Preview #2 GPL source archive](https://github.com/drsakthibackup/nexus-1/releases/download/nexus-os-fm1-preview-2/nexus-os-fm1-source.tar.gz).
See upstream `modules/ensemble/`, `modules/lib/`, `firmware/dock/`, `tools/hbmod.py`,
`build.sh`, and `LICENSE` for source, build instructions and notices. No proprietary firmware
image is extracted or converted by this test.

The module is a small new resident synth, not any of the user's standalone .fwsc files.
