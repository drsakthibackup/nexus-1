import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import { PACKAGE, isSupportedIdentity, singleDeviceAccess, identify, validateFirmware, verifiedResident } from "../site/fm1-installer.js";
const path = process.env.NEXUS_PACKAGE_PATH || "preview-site/firmware/nexus-os-fm1-preview.fwsc";
const raw = new Uint8Array(readFileSync(path));

test("verified built FM1 preview has expected identity, loader and CRCs", async () => {
  const pkg = await validateFirmware(raw);
  assert.equal(pkg.product, PACKAGE.product);
  assert.equal(pkg.image.length, raw.length - 20);
});
test("wrong size or a changed byte blocks package", async () => {
  await assert.rejects(validateFirmware(raw.subarray(1)));
  const corrupt = raw.slice();
  corrupt[5000] ^= 1;
  await assert.rejects(validateFirmware(corrupt), /SHA-256/);
});
test("reject wrong keyboard and unrelated recovery loader", () => {
  assert(isSupportedIdentity({model:"FM-1",text:"FM-1_015"}));
  assert(isSupportedIdentity({model:"ota-FM-1",text:"ota-FM-1_921"}));
  assert(!isSupportedIdentity({model:"SMK-37 Pro",text:"SMK-37 Pro_921"}));
  assert(!isSupportedIdentity({model:"ota-FM-1",text:"ota-FM-1_947"}));
});
test("multiple physical devices block update, virtual ports ignored", async () => {
  const one = {name:"FM-1",state:"connected"}, virtual = {name:"Microsoft GS Wavetable",state:"connected"};
  const ins = new Map([["a",one],["v",virtual]]), outs = new Map([["a",one]]);
  const a = singleDeviceAccess({inputs:ins,outputs:outs});
  assert.equal(a.inputs.size,1);
  ins.set("b",{name:"SMK-37",state:"connected"});
  assert.equal(a.inputs.size,0);
  await assert.rejects(identify(a), /Connect only one FM1/);
  ins.delete("b"); assert.equal(a.inputs.size,1);
});
test("shared firmware ID is not sufficient proof of successful install", () => {
  const resident = {info:{board:"fm1",version:"NEXUS OS 0.1"},hello:{abi:2},modules:[{name:"SINE",state:"ok"},{name:"KEYS",state:"ok"}]};
  assert(verifiedResident(resident));
  assert(!verifiedResident({...resident,info:{...resident.info,version:"fm1-dock"}}));
  assert(!verifiedResident({...resident,modules:resident.modules.slice(0,1)}));
  assert(!verifiedResident({...resident,hello:{abi:99}}));
});
