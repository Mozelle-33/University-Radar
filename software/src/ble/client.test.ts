import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
const fake = vi.hoisted(() => ({
  initialize: vi.fn(),
  platform: vi.fn(),
  isBonded: vi.fn(),
  getDevices: vi.fn(),
  requestLEScan: vi.fn(),
  stopLEScan: vi.fn(),
  requestDevice: vi.fn(),
  connect: vi.fn(),
  disconnect: vi.fn(),
  startNotifications: vi.fn(),
  write: vi.fn(),
}));
vi.mock("@capacitor-community/bluetooth-le", () => ({ BleClient: fake }));
vi.mock("@capacitor/core", () => ({
  Capacitor: { isNativePlatform: () => true, getPlatform: fake.platform },
}));
vi.mock("@capacitor/preferences", () => ({ Preferences: {} }));
import { RadarBleClient } from "./client";
import type { CardLink } from "./pairedCard";
import { frameMessage } from "./protocol";
import { demoState } from "../domain";

let notify: (data: DataView) => void;
let onDisconnect: () => void;
let fragments: Uint8Array[];
let requests: Record<string, unknown>[];
let reply: (request: Record<string, unknown>) => unknown;
beforeEach(() => {
  vi.clearAllMocks();
  fragments = [];
  requests = [];
  fake.initialize.mockResolvedValue(undefined);
  fake.platform.mockReturnValue("ios");
  fake.isBonded.mockResolvedValue(true);
  fake.getDevices.mockResolvedValue([]);
  fake.requestLEScan.mockResolvedValue(undefined);
  fake.stopLEScan.mockResolvedValue(undefined);
  fake.requestDevice.mockResolvedValue({
    deviceId: "test-device",
    name: "UR-Radar",
  });
  fake.connect.mockImplementation(async (_id, callback) => {
    onDisconnect = callback;
  });
  fake.disconnect.mockImplementation(async () => {
    onDisconnect?.();
  });
  fake.startNotifications.mockImplementation(
    async (_id, _service, _characteristic, callback) => {
      notify = callback;
    },
  );
  reply = (request) =>
    request.cmd === "status"
      ? {
          ok: true,
          protocolVersion: 1,
          dictionaryVersion: 1,
          firmware: "test",
          battery: 72,
        }
      : request.cmd === "configure"
        ? { ok: true, appliedRevision: request.revision }
        : { ok: true, records: [], nextCursor: "", hasMore: false };
  fake.write.mockImplementation(
    async (_id, _service, _characteristic, frame: DataView) => {
      if (frame.getUint8(4) === 0) fragments = [];
      fragments.push(
        new Uint8Array(
          frame.buffer,
          frame.byteOffset + 6,
          frame.byteLength - 6,
        ),
      );
      if (frame.getUint8(4) + 1 === frame.getUint8(5)) {
        const bytes = new Uint8Array(
          fragments.reduce((n, f) => n + f.length, 0),
        );
        let offset = 0;
        for (const f of fragments) {
          bytes.set(f, offset);
          offset += f.length;
        }
        const request = JSON.parse(new TextDecoder().decode(bytes));
        requests.push(request);
        const response = reply(request);
        if (response !== undefined)
          for (const part of frameMessage(
            frame.getUint16(2, true),
            response,
            2,
          ))
            notify(part);
      }
    },
  );
});
afterEach(() => vi.useRealTimers());

describe("one remembered card per phone", () => {
  const selected = { deviceId: "phone-card-a", suffix: "ABCDEF" };
  const first = { deviceId: selected.deviceId, serialNumber: "UR-0123456789ABCDEF" };
  const other = { deviceId: "phone-card-b", serialNumber: "UR-9876543210ABCDEF" };
  const status = (serialNumber: string | undefined) => ({
    ok: true, protocolVersion: 1, dictionaryVersion: 1, firmware: "test", battery: 80, serialNumber,
  });
  function registry(initial: CardLink | null) {
    let current = initial;
    return {
      read: vi.fn(async () => current),
      save: vi.fn(async (card: CardLink) => { current = card; }),
      clear: vi.fn(async () => { current = null; }),
    };
  }
  it("uses the advertised setup number, hides generic aliases and remembers only after live status", async () => {
    vi.useFakeTimers();
    const links = registry(null);
    const client = new RadarBleClient(undefined, links);
    fake.requestLEScan.mockImplementationOnce(async (_, scan) => {
      scan({ device: { deviceId: other.deviceId, name: "URABCDEF" }, localName: "UR-Radar" });
      for (let i = 0; i < 2; i++) {
        scan({ device: { deviceId: first.deviceId, name: "UR-Radar" }, localName: "URABCDEF" });
      }
    });
    const result = client.findSetupCards(new AbortController().signal);
    await vi.advanceTimersByTimeAsync(4000);
    expect(await result).toEqual([selected]);
    expect(fake.stopLEScan).toHaveBeenCalledOnce();
    expect(links.save).not.toHaveBeenCalled();
    reply = () => status(first.serialNumber);
    await client.connect(selected);
    expect(links.save).toHaveBeenCalledWith(first);
    expect(fake.initialize).toHaveBeenCalledOnce();
    expect(requests.map((r) => r.cmd)).toEqual(["status"]);
    await client.disconnect();
    expect(await links.read()).toEqual(first);
  });
  it("reopens only the saved system ID after restart even when two cards have the same name", async () => {
    const links = registry(first);
    const client = new RadarBleClient(undefined, links);
    fake.getDevices.mockResolvedValue([other, first].map(({ deviceId }) => ({ deviceId, name: "UR-Radar" })));
    reply = () => status(first.serialNumber);
    await expect(client.connect()).resolves.toMatchObject({ id: first.deviceId });
    expect(fake.getDevices).toHaveBeenCalledWith([first.deviceId]);
    expect(fake.connect).toHaveBeenCalledWith(first.deviceId, expect.any(Function));
    expect(fake.requestDevice).not.toHaveBeenCalled();
    expect(fake.requestLEScan).not.toHaveBeenCalled();
    expect(links.save).not.toHaveBeenCalled();
    await client.disconnect();
    await expect(client.findSetupCards(new AbortController().signal)).rejects.toThrow("只能连接该卡");
    await expect(client.connect({ ...selected, deviceId: other.deviceId })).rejects.toThrow("只能连接该卡");
    expect(fake.connect).toHaveBeenCalledOnce();
  });
  it("never scans or opens a fallback picker when only another device is present", async () => {
    const client = new RadarBleClient(undefined, registry(first));
    fake.getDevices.mockResolvedValue([{ deviceId: other.deviceId, name: "UR-Radar" }]);
    await expect(client.connect()).rejects.toThrow("未找到本机已配对的卡");
    expect(fake.connect).not.toHaveBeenCalled();
    expect(fake.requestDevice).not.toHaveBeenCalled();
    expect(fake.requestLEScan).not.toHaveBeenCalled();
  });
  it("keeps the original selection if the remembered peripheral is offline", async () => {
    const links = registry(first);
    fake.getDevices.mockResolvedValue([first]);
    fake.connect.mockRejectedValueOnce(new Error("timeout"));
    await expect(new RadarBleClient(undefined, links).connect()).rejects.toThrow("未找到本机已配对的卡");
    expect(await links.read()).toEqual(first);
    expect(fake.requestDevice).not.toHaveBeenCalled();
    expect(fake.requestLEScan).not.toHaveBeenCalled();
    expect(requests).toHaveLength(0);
  });
  it.each([undefined, other.serialNumber])("checks the complete serial on reconnect, including when the short number matches (%s)", async (serial) => {
    const links = registry(first);
    const client = new RadarBleClient(undefined, links);
    fake.getDevices.mockResolvedValue([first]);
    reply = () => status(serial);
    await expect(client.connect()).rejects.toThrow("编号不符");
    expect(fake.disconnect).toHaveBeenCalledWith(first.deviceId);
    expect(requests.map((r) => r.cmd)).toEqual(["status"]);
    expect(client.device).toBeNull();
    expect(await links.read()).toEqual(first);
  });
  it("does not replace a lost Android bond or attempt a new one automatically", async () => {
    fake.platform.mockReturnValue("android");
    fake.getDevices.mockResolvedValue([first]);
    fake.isBonded.mockResolvedValue(false);
    await expect(new RadarBleClient(undefined, registry(first)).connect()).rejects.toThrow("未找到原配对");
    expect(fake.connect).not.toHaveBeenCalled();
    expect(fake.requestDevice).not.toHaveBeenCalled();
  });
  it("rejects two setup advertisements with the same suffix before making a connection", async () => {
    vi.useFakeTimers();
    const client = new RadarBleClient(undefined, registry(null));
    fake.requestLEScan.mockImplementationOnce(async (_, scan) => {
      for (const card of [first, other]) scan({ device: card, localName: "URABCDEF" });
    });
    const check = expect(client.findSetupCards(new AbortController().signal)).rejects.toThrow("短编号相同");
    await vi.advanceTimersByTimeAsync(4000);
    await check;
    expect(fake.stopLEScan).toHaveBeenCalledOnce();
    expect(fake.connect).not.toHaveBeenCalled();
  });
  it("refuses a changed setup number before persisting a selection", async () => {
    const links = registry(null);
    reply = () => status(first.serialNumber);
    const client = new RadarBleClient(undefined, links);
    await expect(client.connect({ ...selected, suffix: "000000" })).rejects.toThrow("编号不符");
    expect(links.save).not.toHaveBeenCalled();
    expect(client.device).toBeNull();
  });
  it("does not use a generic picker or write a profile on a preferences failure", async () => {
    const links = registry(null);
    const client = new RadarBleClient(undefined, links);
    links.read.mockRejectedValueOnce(new Error("unreadable"));
    await expect(client.connect()).rejects.toThrow("unreadable");
    expect(fake.requestDevice).not.toHaveBeenCalled();
    expect(fake.connect).not.toHaveBeenCalled();
    links.save.mockRejectedValueOnce(new Error("storage"));
    reply = () => status(first.serialNumber);
    await expect(client.connect(selected)).rejects.toThrow("storage");
    expect(fake.disconnect).toHaveBeenCalledWith(first.deviceId);
    expect(requests.map(r => r.cmd)).toEqual(["status"]);
  });
  it("stops when a local selection changes before sync", async () => {
    const links = registry(first);
    fake.getDevices.mockResolvedValue([first]);
    reply = () => status(first.serialNumber);
    const client = new RadarBleClient(undefined, links);
    await client.connect();
    await links.save(other);
    await expect(client.configure(demoState().profile, 1)).rejects.toThrow("编号不符");
    await expect(client.encounters("")).rejects.toThrow("编号不符");
    expect(requests.map((r) => r.cmd)).toEqual(["status"]);
    expect(client.device).toBeNull();
  });
  it("discards queued callbacks from a previous connection", async () => {
    const links = registry(first);
    const client = new RadarBleClient(undefined, links);
    fake.getDevices.mockResolvedValue([first]);
    reply = () => status(first.serialNumber);
    await client.connect();
    const late = onDisconnect;
    await client.disconnect();
    await client.connect();
    late();
    expect(client.device?.deviceId).toBe(first.deviceId);
    await client.disconnect();
  });
  it("rejects a generic-only scan and releases the scanner on cancellation", async () => {
    vi.useFakeTimers();
    const client = new RadarBleClient(undefined, registry(null));
    fake.requestLEScan.mockImplementationOnce(async (_, scan) => {
      scan({ device: { deviceId: first.deviceId, name: "UR-Radar" }, localName: "UR-Radar" });
      scan({ device: { deviceId: other.deviceId, name: "UR-Radar" } });
    });
    const result = expect(client.findSetupCards(new AbortController().signal)).rejects.toThrow("未找到带编号");
    await vi.advanceTimersByTimeAsync(4000);
    await result;
    const controller = new AbortController();
    const cancelled = client.findSetupCards(controller.signal);
    await vi.advanceTimersByTimeAsync(1);
    controller.abort();
    expect(await cancelled).toEqual([]);
    expect(fake.stopLEScan).toHaveBeenCalledTimes(2);
    expect(fake.connect).not.toHaveBeenCalled();
  });
});

describe("real BLE adapter contract", () => {
  it("explains missing native BLE without opening a device chooser", async () => {
    fake.initialize.mockRejectedValueOnce(new Error("BLE is not supported."));
    await expect(new RadarBleClient().connect()).rejects.toThrow("当前设备不支持低功耗蓝牙");
    expect(fake.requestDevice).not.toHaveBeenCalled();
  });
  it("preserves unrelated native initialization errors", async () => {
    fake.initialize.mockRejectedValueOnce(new Error("Permission denied"));
    await expect(new RadarBleClient().connect()).rejects.toThrow("Permission denied");
    expect(fake.requestDevice).not.toHaveBeenCalled();
  });
  it("uses the live serial to distinguish devices despite a cached OS name", async () => {
    reply = () => ({
      ok: true, protocolVersion: 1, dictionaryVersion: 1,
      firmware: "0.1.2-zephyr", battery: 72,
      serialNumber: "UR-0123456789ABCDEF",
    });
    const first = new RadarBleClient();
    expect(await first.connect()).toMatchObject({
      name: "URABCDEF", status: { serialNumber: "UR-0123456789ABCDEF" },
    });
    await first.disconnect();
    // A different transport ID after a new browser grant does not change the serial.
    fake.requestDevice.mockResolvedValue({ deviceId: "new-grant", name: "UR-Radar" });
    const second = new RadarBleClient();
    expect((await second.connect()).status.serialNumber).toBe("UR-0123456789ABCDEF");
    await second.disconnect();
  });
  it("keeps legacy firmware usable without inventing a hardware serial", async () => {
    const client = new RadarBleClient();
    expect(await client.connect()).toMatchObject({
      name: "UR-Radar", status: { serialNumber: null },
    });
    await client.disconnect();
  });
  it.each([null, 12, "", "UR-012345", "UR-0123456789abcdef", "UR-0123456789ABCDEFX"])(
    "rejects a malformed advertised status serial: %s", async (serialNumber) => {
      reply = () => ({
        ok: true, protocolVersion: 1, dictionaryVersion: 1,
        firmware: "test", battery: 72, serialNumber,
      });
      await expect(new RadarBleClient().connect()).rejects.toThrow("状态格式无效");
      expect(fake.disconnect).toHaveBeenCalled();
    },
  );
  it("surfaces firmware storage, radio and clock conditions", async () => {
    const client = new RadarBleClient();
    reply = () => ({
      ok: true,
      protocolVersion: 1,
      dictionaryVersion: 1,
      firmware: "test",
      battery: 72,
      clockReady: false,
    });
    expect((await client.connect()).status.warning).toContain("校时");
    reply = () => ({
      ok: true,
      protocolVersion: 1,
      dictionaryVersion: 1,
      firmware: "test",
      battery: 72,
      radioFault: true,
    });
    expect((await client.status()).warning).toContain("广播或扫描");
    reply = () => ({
      ok: true,
      protocolVersion: 1,
      dictionaryVersion: 1,
      firmware: "test",
      battery: 72,
      flashFault: true,
    });
    expect((await client.status()).warning).toContain("Flash");
  });
  it("uses encrypted-capable service operations and only sends authorized matching data", async () => {
    const client = new RadarBleClient();
    const device = await client.connect();
    expect(device.status.battery).toBe(72);
    const profile = demoState().profile;
    await expect(client.configure(profile, 5)).resolves.toBe(true);
    const request = requests.at(-1)!;
    expect(request.config).toMatchObject({
      discovery: true,
      tags: profile.tags,
    });
    expect(JSON.stringify(request)).not.toContain(profile.contact);
    expect(JSON.stringify(request)).not.toContain(profile.name);
    expect(
      fake.write.mock.calls.every(
        (call) => (call[3] as DataView).byteLength <= 20,
      ),
    ).toBe(true);
    await client.disconnect();
  });
  it("never confirms a revision without the matching firmware acknowledgement", async () => {
    const client = new RadarBleClient();
    await client.connect();
    reply = () => ({ ok: true, appliedRevision: 4 });
    await expect(client.configure(demoState().profile, 5)).rejects.toThrow(
      "未确认配置版本",
    );
    reply = () => ({ ok: false, error: "flash_write_failed" });
    await expect(client.configure(demoState().profile, 5)).rejects.toThrow(
      "flash_write_failed",
    );
  });
  it("distinguishes a paused acknowledgement from an active one with the same saved tag", async () => {
    const client = new RadarBleClient();
    await client.connect();
    const profile = { ...demoState().profile, mode: "student" as const, tags: [5], minSharedTags: 1 };
    for (const flag of ["discovery", "broadcastConsent"] as const) {
      expect(await client.configure({ ...profile, [flag]: false }, 9)).toBe(false);
      expect(requests.at(-1)?.config).toMatchObject({ discovery: false, tags: [] });
    }
    expect(await client.configure(profile, 10)).toBe(true);
    expect(requests.at(-1)?.config).toMatchObject({ discovery: true, tags: [5], minSharedTags: 1 });
    await client.disconnect();
  });
  it("sends disabled discovery and no tags when the intent has expired", async () => {
    const client = new RadarBleClient();
    await client.connect();
    await expect(client.configure(demoState(1000).profile, 1)).resolves.toBe(false);
    expect(requests.at(-1)?.config).toMatchObject({
      discovery: false,
      tags: [],
    });
  });
  it("rejects an incompatible dictionary and cleans up the connection", async () => {
    const client = new RadarBleClient();
    reply = () => ({
      ok: true,
      protocolVersion: 1,
      dictionaryVersion: 99,
      firmware: "bad",
      battery: 72,
    });
    await expect(client.connect()).rejects.toThrow("不兼容");
    expect(client.device).toBeNull();
    expect(fake.disconnect).toHaveBeenCalled();
  });
  it("ignores remote identity/consent claims and only admits valid anonymous records", async () => {
    const client = new RadarBleClient();
    await client.connect();
    const record = {
      id: "1",
      peerId: "ABCDEF12",
      mode: "student",
      schoolId: 1,
      tags: [1, 2],
      day: "2026-10-22",
      period: "下午",
      context: "离线相遇",
      name: "do not retain",
      contact: "private@example.com",
      source: "demo",
      connection: "connected",
    };
    reply = () => ({
      ok: true,
      records: [record],
      nextCursor: "1",
      hasMore: false,
    });
    const page = await client.encounters("");
    expect(page.records[0]).toMatchObject({
      id: "test-device:1",
      source: "device",
      connection: "none",
      sharedFields: [],
    });
    expect(page.records[0]).not.toHaveProperty("name");
    expect(page.records[0]).not.toHaveProperty("contact");
    record.tags = [999];
    await expect(client.encounters("")).rejects.toThrow("不符合");
  });
  it("times out without advancing anything and allows a later retry", async () => {
    vi.useFakeTimers();
    const client = new RadarBleClient();
    await client.connect();
    reply = () => undefined;
    const pending = client.encounters("");
    const assertion = expect(pending).rejects.toThrow("响应超时");
    await vi.advanceTimersByTimeAsync(12001);
    await assertion;
    reply = () => ({ ok: true, records: [], nextCursor: "", hasMore: false });
    await expect(client.encounters("")).resolves.toMatchObject({ records: [] });
  });
  it("rejects a pending command immediately on disconnect", async () => {
    const client = new RadarBleClient();
    await client.connect();
    reply = () => undefined;
    const pending = client.encounters("");
    const assertion = expect(pending).rejects.toThrow("连接已断开");
    onDisconnect();
    await assertion;
    expect(client.device).toBeNull();
  });
});
