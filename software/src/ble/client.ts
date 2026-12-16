import { BleClient, type BleDevice } from "@capacitor-community/bluetooth-le";
import { Capacitor } from "@capacitor/core";
import { scanSetupCards, type CardLink, type LinkStore, type SetupCard } from "./pairedCard";
import {
  canDiscover,
  isEncounter,
  validTags,
  type Encounter,
  type Profile,
} from "../domain";
import {
  DICTIONARY_VERSION,
  frameMessage,
  NOTIFY,
  Reassembler,
  SERVICE,
  WRITE,
} from "./protocol";

export function bluetoothAvailability(): { available: boolean; note: string } {
  if (Capacitor.isNativePlatform())
    return {
      available: true,
      note: "通过原生蓝牙连接 nRF52832。手机仅负责配置与同步。",
    };
  if (!window.isSecureContext)
    return { available: false, note: "网页蓝牙需要 HTTPS 或本机 localhost。" };
  if (!("bluetooth" in navigator))
    return {
      available: false,
      note: "当前浏览器不支持网页蓝牙。可使用支持 Web Bluetooth 的桌面 Chrome / Edge，或 Android、iOS 原生 App。",
    };
  return {
    available: true,
    note: "将打开浏览器的设备选择器。请让 nRF52832 进入配对模式。",
  };
}
function record(value: unknown): value is Record<string, unknown> {
  return !!value && typeof value === "object" && !Array.isArray(value);
}
export interface DeviceStatus {
  firmware: string;
  serialNumber: string | null;
  battery: number;
  dictionaryVersion: number;
  warning: string | null;
}
export interface EncounterPage {
  records: Encounter[];
  nextCursor: string;
  hasMore: boolean;
}

export class RadarBleClient {
  device: BleDevice | null = null;
  private sequence = 0;
  private assembler = new Reassembler();
  private waiting = new Map<
    number,
    {
      resolve: (value: unknown) => void;
      reject: (reason: Error) => void;
      timer: ReturnType<typeof setTimeout>;
    }
  >();
  private busy = false;
  private initialized = false;
  private session = 0;
  private verified: CardLink | null = null;
  private closed = () => {
    this.session++;
    this.device = null;
    this.verified = null;
    this.assembler.reset();
    for (const pending of this.waiting.values()) {
      clearTimeout(pending.timer);
      pending.reject(new Error("设备连接已断开，请重新连接后同步。"));
    }
    this.waiting.clear();
    this.onDisconnect?.();
  };
  constructor(private onDisconnect?: () => void, private links?: LinkStore) {}
  private async initialize() {
    // Reinitializing the iOS plugin replaces its central manager and loses the
    // peripherals just found during setup.
    if (this.initialized) return;
    if (!bluetoothAvailability().available)
      throw new Error(bluetoothAvailability().note);
    try {
      await BleClient.initialize({ androidNeverForLocation: true });
      this.initialized = true;
    } catch (error) {
      if (
        error instanceof Error &&
        /BLE is not supported\.?/i.test(error.message)
      )
        throw new Error(
          "当前设备不支持低功耗蓝牙（BLE），无法连接雷达。请使用支持 BLE 的手机。",
        );
      throw error;
    }
  }
  async findSetupCards(signal: AbortSignal): Promise<SetupCard[]> {
    if (!this.links || await this.links.read()) throw new Error("本机已记住一张卡，只能连接该卡。");
    await this.initialize();
    return scanSetupCards(signal);
  }
  private async selectDevice(saved: CardLink | null, choice?: SetupCard): Promise<BleDevice> {
    if (!this.links) return BleClient.requestDevice({ services: [SERVICE] });
    if (saved) {
      if (choice) throw new Error("本机已记住一张卡，只能连接该卡。");
      const devices = await BleClient.getDevices([saved.deviceId]);
      const match = devices.find((item) => item.deviceId === saved.deviceId);
      if (!match) throw new Error("未找到本机已配对的卡。请检查供电和蓝牙后重试。");
      if (Capacitor.getPlatform() === "android" && !(await BleClient.isBonded(saved.deviceId))) {
        throw new Error("系统中未找到原配对。请在设备页重新识别卡片。");
      }
      return match;
    }
    if (!choice?.deviceId || !/^[0-9A-F]{6}$/.test(choice.suffix)) {
      throw new Error("请先识别目标卡的编号。");
    }
    return { deviceId: choice.deviceId };
  }
  async connect(choice?: SetupCard): Promise<{ name: string; id: string; status: DeviceStatus }> {
    if (this.device) throw new Error("请先断开当前连接。");
    const saved = await this.links?.read() ?? null;
    await this.initialize();
    const device = await this.selectDevice(saved, choice);
    const session = ++this.session;
    const ensureCurrent = () => {
      if (this.session !== session) throw new Error("设备连接已断开，请重新连接。");
    };
    try {
      try {
        await BleClient.connect(device.deviceId, () => {
          if (session === this.session) this.closed();
        });
      } catch (error) {
        if (saved) throw new Error("未找到本机已配对的卡。请检查供电和蓝牙后重试。");
        throw error;
      }
      ensureCurrent();
      this.device = device;
      await BleClient.startNotifications(
        device.deviceId,
        SERVICE,
        NOTIFY,
        (frame) => {
          if (session !== this.session) return;
          try {
            const result = this.assembler.accept(frame);
            if (!result) return;
            const pending = this.waiting.get(result.id);
            if (pending) {
              clearTimeout(pending.timer);
              this.waiting.delete(result.id);
              pending.resolve(result.value);
            }
          } catch (error) {
            for (const pending of this.waiting.values()) {
              clearTimeout(pending.timer);
              pending.reject(
                error instanceof Error ? error : new Error("协议解析失败。"),
              );
            }
            this.waiting.clear();
            this.assembler.reset();
          }
        },
      );
      const status = await this.status();
      ensureCurrent();
      if (this.links) {
        const serial = status.serialNumber;
        if (!serial || (saved ? serial !== saved.serialNumber : serial.slice(-6) !== choice?.suffix)) {
          throw new Error("卡片编号不符，已断开，未同步任何配置或记录。");
        }
        const link = { deviceId: device.deviceId, serialNumber: serial };
        if (!saved) {
          if (Capacitor.getPlatform() === "android" && !(await BleClient.isBonded(device.deviceId))) {
            throw new Error("系统尚未完成配对，请确认配对后重试。");
          }
          await this.links.save(link);
          ensureCurrent();
        }
        this.verified = link;
      }
      return {
        id: device.deviceId,
        // OS names can be cached from an older firmware. Use the live status.
        name: status.serialNumber
          ? `UR${status.serialNumber.slice(-6)}`
          : (device.name ?? "University Radar"),
        status,
      };
    } catch (error) {
      await BleClient.disconnect(device.deviceId).catch(() => {});
      if (this.session === session) this.closed();
      throw error;
    }
  }
  async disconnect() {
    const id = this.device?.deviceId;
    const session = this.session;
    try {
      if (id) await BleClient.disconnect(id);
    } finally {
      if (this.session === session) this.closed();
    }
  }
  private async verifySelection() {
    if (!this.links) return;
    const saved = await this.links.read();
    if (!saved || !this.verified || this.device?.deviceId !== saved.deviceId ||
        this.verified.deviceId !== saved.deviceId || this.verified.serialNumber !== saved.serialNumber) {
      await this.disconnect().catch(() => {});
      throw new Error("卡片编号不符，已断开，未同步任何配置或记录。");
    }
  }
  private async command(body: unknown): Promise<Record<string, unknown>> {
    if (!this.device) throw new Error("请先连接雷达设备。");
    if (this.busy) throw new Error("设备正在处理上一条指令，请稍候。");
    this.busy = true;
    const id = (this.sequence = (this.sequence % 65535) + 1);
    const deviceId = this.device.deviceId;
    let response: Promise<unknown> | undefined;
    try {
      const frames = frameMessage(id, body);
      response = new Promise((resolve, reject) => {
        const timer = setTimeout(() => {
          this.waiting.delete(id);
          reject(
            new Error(
              "设备响应超时。请确认固件实现了 University Radar v1 协议。",
            ),
          );
        }, 12000);
        this.waiting.set(id, { resolve, reject, timer });
      });
      // Register a rejection handler before asynchronous writes to avoid unhandled rejection on disconnect.
      void response.catch(() => {});
      for (const frame of frames)
        await BleClient.write(deviceId, SERVICE, WRITE, frame);
      const result = await response;
      if (!record(result) || result.ok !== true)
        throw new Error(
          record(result) && typeof result.error === "string"
            ? result.error
            : "设备拒绝了指令。",
        );
      return result;
    } finally {
      const pending = this.waiting.get(id);
      if (pending) {
        clearTimeout(pending.timer);
        this.waiting.delete(id);
      }
      this.busy = false;
    }
  }
  async status(): Promise<DeviceStatus> {
    const data = await this.command({ cmd: "status", protocolVersion: 1 });
    if (
      data.protocolVersion !== 1 ||
      data.dictionaryVersion !== DICTIONARY_VERSION
    )
      throw new Error("设备协议或标签字典版本不兼容，请更新固件。");
    if (
      typeof data.firmware !== "string" ||
      data.firmware.length > 40 ||
      !Number.isInteger(data.battery) ||
      Number(data.battery) < 0 ||
      Number(data.battery) > 100 ||
      (data.serialNumber !== undefined &&
        (typeof data.serialNumber !== "string" ||
          !/^UR-[0-9A-F]{16}$/.test(data.serialNumber)))
    )
      throw new Error("设备状态格式无效。");
    return {
      firmware: data.firmware,
      serialNumber:
        typeof data.serialNumber === "string" ? data.serialNumber : null,
      battery: Number(data.battery),
      dictionaryVersion: DICTIONARY_VERSION,
      warning:
        data.flashFault === true
          ? "设备报告 Flash 存储异常，请复查设备后重新同步。"
          : data.radioFault === true
            ? "设备广播或扫描未能启动，请检查设备并重试。"
            : data.clockReady === false
              ? "设备重启后需要校时，请同步设置以恢复有效期内的发现。"
              : null,
    };
  }
  async configure(profile: Profile, revision: number): Promise<boolean> {
    if (this.links) await this.verifySelection();
    if (!validTags(profile.tags, "device"))
      throw new Error("设备不支持所选标签，请在设备空间重新选择。");
    const active = canDiscover(profile);
    const data = await this.command({
      cmd: "configure",
      protocolVersion: 1,
      dictionaryVersion: DICTIONARY_VERSION,
      revision,
      config: {
        discovery: active,
        mode: profile.mode,
        schoolId: profile.schoolId,
        tags: active ? profile.tags : [],
        minSharedTags: profile.minSharedTags,
        requireSameSchool: profile.requireSameSchool,
        intentExpiresAt: Math.floor(profile.intentExpiresAt / 1000),
        time: Math.floor(Date.now() / 1000),
      },
    });
    if (data.appliedRevision !== revision)
      throw new Error("设备未确认配置版本；请重新同步。");
    return active;
  }
  async encounters(cursor: string): Promise<EncounterPage> {
    if (this.links) await this.verifySelection();
    const data = await this.command({ cmd: "encounters", cursor, limit: 8 });
    if (
      !Array.isArray(data.records) ||
      data.records.length > 8 ||
      typeof data.nextCursor !== "string" ||
      data.nextCursor.length > 80 ||
      typeof data.hasMore !== "boolean"
    )
      throw new Error("设备相遇记录格式无效。");
    const deviceId = this.device?.deviceId;
    if (!deviceId) throw new Error("设备已断开。");
    const records = data.records.map((item) => {
      if (!record(item) || typeof item.id !== "string" || item.id.length > 30)
        throw new Error("设备记录编号无效。");
      const encounter = {
        id: `${deviceId}:${item.id}`,
        peerId: item.peerId,
        mode: item.mode,
        schoolId: item.schoolId,
        tags: item.tags,
        day: item.day,
        period: item.period,
        context: item.context,
        source: "device",
        hidden: false,
        blocked: false,
        reported: false,
        connection: "none",
        sharedFields: [],
      };
      if (!isEncounter(encounter))
        throw new Error("设备相遇记录不符合 v1 协议。");
      return encounter;
    });
    return { records, nextCursor: data.nextCursor, hasMore: data.hasMore };
  }
}
